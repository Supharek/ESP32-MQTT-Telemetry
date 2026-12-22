#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <time.h>
#include <sys/time.h>
#include <string.h>
#include <esp_system.h>

// =====================================================
// 1) WIFI: KMITL-Wifi (OPEN NETWORK)
// =====================================================
const char* WIFI_SSID = "KMITL-WiFi";

// =====================================================
// 2) TIME SETTINGS
// =====================================================
const char* TIME_ZONE = "ICT-7"; // Thailand UTC+7

const char* NTP_SERVER_1 = "time.google.com";
const char* NTP_SERVER_2 = "time.cloudflare.com";
const char* NTP_SERVER_3 = "pool.ntp.org";

const char* TIME_API_URL =
  "https://utctime.app/api/now/Asia/Bangkok";

const time_t VALID_EPOCH = 1700000000;

// =====================================================
// 3) MQTT
// =====================================================
IPAddress MQTT_SERVER(192, 168, 1, 100); // Replace with your broker IP
const uint16_t MQTT_PORT = 1883;
const char* MQTT_TOPIC = "team01/sensor/result";

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

// =====================================================
// 4) SENSOR / GPIO
// =====================================================
#define TOUCH_PIN 32
#define LED_PIN   2

int baselineTouch = 0;
int currentTouch = 0;
int deltaTouch = 0;

const int DELTA_DRY = 0;
const int DELTA_WET = 50;

// =====================================================
// 5) INTERVALS
// =====================================================
const unsigned long PUBLISH_INTERVAL = 200;
const unsigned long WIFI_RETRY_INTERVAL = 10000;
const unsigned long MQTT_RETRY_INTERVAL = 5000;
const unsigned long NTP_RETRY_INTERVAL = 30000;
const unsigned long HTTP_TIME_RETRY_MS = 60000;
const unsigned long NTP_FALLBACK_WAIT_MS = 12000;
const unsigned long SERIAL_STATUS_INTERVAL = 5000;

unsigned long lastPublish = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;
unsigned long lastNtpAttempt = 0;
unsigned long lastHttpTimeAttempt = 0;
unsigned long ntpStartedAt = 0;
unsigned long lastSerialStatus = 0;

// =====================================================
// 6) SYSTEM FLAGS / COUNTERS
// =====================================================
bool wasWifiConnected = false;
bool ntpConfigured = false;
bool timeSyncAnnounced = false;

volatile bool httpTimeTaskRunning = false;

uint32_t publishSuccess = 0;
uint32_t publishFailed = 0;
uint32_t publishSkipped = 0;

// =====================================================
// 7) TIME HELPERS
// =====================================================
bool isTimeSynced() {
  return time(nullptr) >= VALID_EPOCH;
}

void printCurrentTime(const char* source) {
  time_t now = time(nullptr);
  struct tm timeInfo;
  char dateTime[40];

  if (localtime_r(&now, &timeInfo) == nullptr) {
    Serial.println("[TIME] Could not convert time.");
    return;
  }

  strftime(
    dateTime,
    sizeof(dateTime),
    "%Y-%m-%d %H:%M:%S",
    &timeInfo
  );

  Serial.println();
  Serial.printf("[TIME] SYNC SUCCESS via %s\n", source);
  Serial.printf("[TIME] Thailand: %s (UTC+7)\n", dateTime);
  Serial.printf("[TIME] Unix timestamp: %lld\n", (long long)now);
}

bool getDateTime(char* buffer, size_t length) {
  if (!isTimeSynced()) {
    snprintf(buffer, length, "NOT_SYNCED");
    return false;
  }

  time_t now = time(nullptr);
  struct tm timeInfo;

  if (localtime_r(&now, &timeInfo) == nullptr) {
    snprintf(buffer, length, "TIME_ERROR");
    return false;
  }

  strftime(
    buffer,
    length,
    "%Y-%m-%dT%H:%M:%S+07:00",
    &timeInfo
  );

  return true;
}

bool getEpochMilliseconds(int64_t* result) {
  if (!isTimeSynced()) return false;

  struct timeval tv;

  if (gettimeofday(&tv, nullptr) != 0) {
    return false;
  }

  *result =
    ((int64_t)tv.tv_sec * 1000LL) +
    ((int64_t)tv.tv_usec / 1000LL);

  return true;
}

// =====================================================
// 8) NTP
// =====================================================
void startNTP() {
  if (WiFi.status() != WL_CONNECTED) return;

  configTzTime(
    TIME_ZONE,
    NTP_SERVER_1,
    NTP_SERVER_2,
    NTP_SERVER_3
  );

  ntpConfigured = true;
  ntpStartedAt = millis();
  lastNtpAttempt = millis();

  Serial.println("[NTP] Requesting internet time...");
}

// =====================================================
// 9) HTTPS TIME FALLBACK
// Runs in a separate FreeRTOS task
// =====================================================
bool syncTimeFromHttpAPI() {
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  Serial.println("[TIME API] Requesting time over HTTPS...");

  WiFiClientSecure secureClient;

  // Fallback only. This does not validate the server certificate.
  secureClient.setInsecure();
  secureClient.setTimeout(7000);

  HTTPClient http;

  http.setConnectTimeout(7000);
  http.setTimeout(7000);

  if (!http.begin(secureClient, TIME_API_URL)) {
    Serial.println("[TIME API] HTTP begin failed.");
    return false;
  }

  int httpCode = http.GET();

  if (httpCode != HTTP_CODE_OK) {
    Serial.printf("[TIME API] HTTP error: %d\n", httpCode);
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  int keyPos = body.indexOf("\"unix\"");

  if (keyPos < 0) {
    Serial.println("[TIME API] Unix field not found.");
    return false;
  }

  int colonPos = body.indexOf(':', keyPos);

  if (colonPos < 0) return false;

  int valueStart = colonPos + 1;

  while (
    valueStart < (int)body.length() &&
    (body[valueStart] == ' ' || body[valueStart] == '\t')
  ) {
    valueStart++;
  }

  int valueEnd = valueStart;

  while (
    valueEnd < (int)body.length() &&
    body[valueEnd] >= '0' &&
    body[valueEnd] <= '9'
  ) {
    valueEnd++;
  }

  if (valueEnd == valueStart) {
    return false;
  }

  time_t epoch =
    (time_t)body.substring(valueStart, valueEnd).toInt();

  if (epoch < VALID_EPOCH) {
    return false;
  }

  struct timeval tv;

  tv.tv_sec = epoch;
  tv.tv_usec = 0;

  if (settimeofday(&tv, nullptr) != 0) {
    return false;
  }

  setenv("TZ", TIME_ZONE, 1);
  tzset();

  printCurrentTime("HTTPS API");

  timeSyncAnnounced = true;

  return true;
}

void httpTimeTask(void* parameter) {
  syncTimeFromHttpAPI();

  httpTimeTaskRunning = false;

  vTaskDelete(nullptr);
}

// =====================================================
// 10) TIME MANAGER
// =====================================================
void handleTime() {
  if (WiFi.status() != WL_CONNECTED) return;

  if (isTimeSynced()) {
    if (!timeSyncAnnounced) {
      printCurrentTime("NTP");
      timeSyncAnnounced = true;
    }

    return;
  }

  bool waitedForNtp =
    ntpConfigured &&
    (millis() - ntpStartedAt >= NTP_FALLBACK_WAIT_MS);

  bool httpRetryDue =
    lastHttpTimeAttempt == 0 ||
    (millis() - lastHttpTimeAttempt >= HTTP_TIME_RETRY_MS);

  if (
    waitedForNtp &&
    httpRetryDue &&
    !httpTimeTaskRunning
  ) {
    lastHttpTimeAttempt = millis();
    httpTimeTaskRunning = true;

    BaseType_t result = xTaskCreatePinnedToCore(
      httpTimeTask,
      "HTTP_Time",
      8192,
      nullptr,
      1,
      nullptr,
      0
    );

    if (result != pdPASS) {
      httpTimeTaskRunning = false;
      Serial.println("[TIME] Could not create HTTP task.");
    }
  }

  if (
    !ntpConfigured ||
    millis() - lastNtpAttempt >= NTP_RETRY_INTERVAL
  ) {
    startNTP();
  }
}

// =====================================================
// 11) WIFI: KMITL-Wifi OPEN NETWORK
// =====================================================
void startWiFi() {
  lastWifiAttempt = millis();

  Serial.printf(
    "[WIFI] Connecting to open network: %s\n",
    WIFI_SSID
  );

  WiFi.disconnect(false, false);
  delay(200);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  // Open Wi-Fi: no password
  WiFi.begin(WIFI_SSID);

  lastWifiAttempt = millis();
}

void handleWiFi() {
  bool connected = (WiFi.status() == WL_CONNECTED);

  if (connected) {
    if (!wasWifiConnected) {
      wasWifiConnected = true;

      Serial.println();
      Serial.printf("[WIFI] Connected to %s!\n", WIFI_SSID);

      Serial.printf(
        "[WIFI] IP: %s\n",
        WiFi.localIP().toString().c_str()
      );

      Serial.printf(
        "[WIFI] Gateway: %s\n",
        WiFi.gatewayIP().toString().c_str()
      );

      Serial.printf(
        "[WIFI] Subnet: %s\n",
        WiFi.subnetMask().toString().c_str()
      );

      Serial.printf(
        "[WIFI] RSSI: %d dBm\n",
        WiFi.RSSI()
      );

      ntpConfigured = false;
      timeSyncAnnounced = isTimeSynced();
      lastHttpTimeAttempt = 0;

      startNTP();
    }

    return;
  }

  digitalWrite(LED_PIN, LOW);

  if (wasWifiConnected) {
    Serial.println("[WIFI] Connection lost.");

    wasWifiConnected = false;
    ntpConfigured = false;
    timeSyncAnnounced = false;

    mqttClient.disconnect();
  }

  if (millis() - lastWifiAttempt >= WIFI_RETRY_INTERVAL) {
    Serial.println("[WIFI] Reconnecting...");
    startWiFi();
  }
}

// =====================================================
// 12) MQTT
// =====================================================
void handleMQTT() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (mqttClient.connected()) {
    mqttClient.loop();
    return;
  }

  digitalWrite(LED_PIN, LOW);

  if (millis() - lastMqttAttempt < MQTT_RETRY_INTERVAL) {
    return;
  }

  lastMqttAttempt = millis();

  char clientId[40];

  snprintf(
    clientId,
    sizeof(clientId),
    "ESP32_Coffee_%04X",
    (unsigned int)(uint16_t)random(0xFFFF)
  );

  Serial.printf(
    "[MQTT] Connecting to %s:%u ...\n",
    MQTT_SERVER.toString().c_str(),
    MQTT_PORT
  );

  if (mqttClient.connect(clientId)) {
    Serial.println("[MQTT] CONNECTED");

    Serial.printf(
      "[MQTT] Topic: %s\n",
      MQTT_TOPIC
    );

    digitalWrite(LED_PIN, HIGH);
  } else {
    Serial.printf(
      "[MQTT] FAILED, rc=%d\n",
      mqttClient.state()
    );
  }
}

// =====================================================
// 13) SENSOR
// =====================================================
void calibrateSensor() {
  int newBaseline = touchRead(TOUCH_PIN);

  if (newBaseline < 30) {
    Serial.println(
      "[CALIBRATION] Value too low; baseline unchanged."
    );

    return;
  }

  baselineTouch = newBaseline;

  Serial.printf(
    "[CALIBRATION] New baseline: %d\n",
    baselineTouch
  );
}

float readMoisture() {
  currentTouch = touchRead(TOUCH_PIN);

  deltaTouch = baselineTouch - currentTouch;

  if (deltaTouch < 0) {
    deltaTouch = 0;
  }

  float moisture = 0.0f;

  if (DELTA_WET > DELTA_DRY) {
    int boundedDelta = constrain(
      deltaTouch,
      DELTA_DRY,
      DELTA_WET
    );

    moisture =
      ((float)(boundedDelta - DELTA_DRY) * 100.0f) /
      (float)(DELTA_WET - DELTA_DRY);
  }

  return constrain(moisture, 0.0f, 100.0f);
}

// =====================================================
// 14) SERIAL COMMAND: C ONLY
// =====================================================
void handleSerial() {
  static String command;

  while (Serial.available() > 0) {
    char c = (char)Serial.read();

    if (c == '\n' || c == '\r') {
      command.trim();
      command.toLowerCase();

      if (command == "c") {
        calibrateSensor();
      }
      else if (command.length() > 0) {
        Serial.println(
          "[SERIAL] Unknown command. Use C to calibrate."
        );
      }

      command = "";
    }
    else if (command.length() < 32) {
      command += c;
    }
  }
}

// =====================================================
// 15) PUBLISH SENSOR DATA
// =====================================================
void publishSensorData(float moisture) {
  if (!mqttClient.connected()) {
    publishSkipped++;
    return;
  }

  char dateTime[40];

  bool timeReady = getDateTime(
    dateTime,
    sizeof(dateTime)
  );

  int64_t timestampMs = 0;

  bool epochReady = getEpochMilliseconds(
    &timestampMs
  );

  char payload[384];

  if (timeReady && epochReady) {
    int64_t timestampSec = timestampMs / 1000LL;

    snprintf(
      payload,
      sizeof(payload),

      "{\"moisture_percent\":%.2f,"
      "\"humidity\":%.2f,"
      "\"timestamp\":%lld,"
      "\"timestamp_ms\":%lld,"
      "\"datetime\":\"%s\","
      "\"device_uptime_ms\":%lu,"
      "\"time_synced\":true}",

      moisture,
      moisture,
      (long long)timestampSec,
      (long long)timestampMs,
      dateTime,
      (unsigned long)millis()
    );
  }
  else {
    snprintf(
      payload,
      sizeof(payload),

      "{\"moisture_percent\":%.2f,"
      "\"humidity\":%.2f,"
      "\"timestamp\":null,"
      "\"timestamp_ms\":null,"
      "\"datetime\":null,"
      "\"device_uptime_ms\":%lu,"
      "\"time_synced\":false}",

      moisture,
      moisture,
      (unsigned long)millis()
    );
  }

  bool sent = mqttClient.publish(
    MQTT_TOPIC,
    payload
  );

  if (sent) {
    publishSuccess++;

    Serial.printf(
      "[MQTT TX OK] %s | %s\n",
      MQTT_TOPIC,
      payload
    );
  }
  else {
    publishFailed++;

    Serial.printf(
      "[MQTT TX FAILED] %s | %s\n",
      MQTT_TOPIC,
      payload
    );
  }
}

// =====================================================
// 16) PERIODIC STATUS
// =====================================================
void printStatus() {
  if (
    millis() - lastSerialStatus <
    SERIAL_STATUS_INTERVAL
  ) {
    return;
  }

  lastSerialStatus = millis();

  Serial.println();
  Serial.println("========== SYSTEM STATUS ==========");

  Serial.printf(
    "[WIFI] %s | RSSI: %d dBm\n",

    WiFi.status() == WL_CONNECTED
      ? "CONNECTED"
      : "DISCONNECTED",

    WiFi.status() == WL_CONNECTED
      ? WiFi.RSSI()
      : 0
  );

  Serial.printf(
    "[MQTT] %s\n",
    mqttClient.connected()
      ? "CONNECTED"
      : "DISCONNECTED"
  );

  Serial.println("[MODE] AUTOMATIC");

  Serial.printf(
    "[PUBLISH] OK: %lu | FAILED: %lu | SKIPPED: %lu\n",

    (unsigned long)publishSuccess,
    (unsigned long)publishFailed,
    (unsigned long)publishSkipped
  );

  Serial.printf(
    "[SENSOR] Touch: %d | Delta: %d | Baseline: %d\n",
    currentTouch,
    deltaTouch,
    baselineTouch
  );

  Serial.printf(
    "[TIME] %s\n",
    isTimeSynced()
      ? "SYNCED"
      : "NOT SYNCED"
  );

  Serial.println("===================================");

  publishSuccess = 0;
  publishFailed = 0;
  publishSkipped = 0;
}

// =====================================================
// 17) SETUP
// =====================================================
void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  Serial.println();
  Serial.println("==========================================");
  Serial.println(" ESP32 COFFEE MOISTURE MONITOR");
  Serial.println(" KMITL-Wifi OPEN NETWORK");
  Serial.println(" MQTT + NTP + HTTPS TIME FALLBACK");
  Serial.println(" MQTT interval: 200 ms");
  Serial.println(" Automatic publishing: ENABLED");
  Serial.println("==========================================");

  setenv("TZ", TIME_ZONE, 1);
  tzset();

  baselineTouch = touchRead(TOUCH_PIN);

  if (baselineTouch < 30) {
    baselineTouch = 75;

    Serial.println(
      "[SENSOR] Warning: fallback baseline = 75"
    );
  }

  Serial.printf(
    "[SENSOR] Baseline: %d\n",
    baselineTouch
  );

  mqttClient.setServer(
    MQTT_SERVER,
    MQTT_PORT
  );

  mqttClient.setBufferSize(512);
  mqttClient.setKeepAlive(30);
  mqttClient.setSocketTimeout(1);

  randomSeed((uint32_t)esp_random());

  startWiFi();

  Serial.println("[SYSTEM] Initialization complete.");

  Serial.println(
    "[SYSTEM] Publishing starts automatically after MQTT connects."
  );

  Serial.println(
    "[SERIAL] Type C then Enter to calibrate."
  );
}

// =====================================================
// 18) LOOP
// =====================================================
void loop() {
  handleWiFi();
  handleMQTT();
  handleTime();
  handleSerial();

  unsigned long now = millis();

  // Automatic publish every 200 ms.
  // No start/stop commands.
  if (now - lastPublish >= PUBLISH_INTERVAL) {
    lastPublish = now;

    float moisture = readMoisture();

    publishSensorData(moisture);
  }

  printStatus();

  delay(1);
}
