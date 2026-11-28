
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <time.h>
#include <stdlib.h>

const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

constexpr int SERVO_PIN = 18;
constexpr int LED_PIN = 2;

constexpr int CLOSED_ANGLE = 0;
constexpr int OPEN_ANGLE = 90;

constexpr unsigned long FEED_DURATION = 5000;

const long GMT_OFFSET_SEC = 8 * 3600;
const int DAYLIGHT_OFFSET_SEC = 0;

WebServer server(80);
Servo feederServo;
Preferences preferences;

bool filesystemReady = false;
bool feeding = false;
bool scheduleEnabled = false;
bool wifiWasConnected = false;

int servoAngle = CLOSED_ANGLE;
int feedTimes[3] = {-1, -1, -1};

unsigned long feedingStartTime = 0;
int lastFedDay[3] = {0, 0, 0};

void addCorsHeaders() {
  String origin = server.header("Origin");

  if (
    origin == "http://localhost:5500" ||
    origin == "http://127.0.0.1:5500" ||
    origin.startsWith("http://localhost:") ||
    origin.startsWith("http://127.0.0.1:")
  ) {
    server.sendHeader("Access-Control-Allow-Origin", origin);
    server.sendHeader("Vary", "Origin");
  }

  server.sendHeader(
    "Access-Control-Allow-Methods",
    "GET, POST, OPTIONS"
  );

  server.sendHeader(
    "Access-Control-Allow-Headers",
    "Content-Type, Accept"
  );

  server.sendHeader("Cache-Control", "no-store");
}

void sendJson(int code, String body) {
  addCorsHeaders();
  server.send(code, "application/json", body);
}

void handleOptions() {
  addCorsHeaders();
  server.send(204, "text/plain", "");
}

bool startFeeding() {
  if (feeding) return false;

  feeding = true;
  feedingStartTime = millis();
  servoAngle = OPEN_ANGLE;

  feederServo.write(OPEN_ANGLE);
  digitalWrite(LED_PIN, HIGH);

  Serial.println("FEEDING STARTED");
  return true;
}

void finishFeeding() {
  feederServo.write(CLOSED_ANGLE);

  servoAngle = CLOSED_ANGLE;
  digitalWrite(LED_PIN, LOW);
  feeding = false;

  Serial.println("FEEDING COMPLETED");
}

int getTodayKey(struct tm &timeInfo) {
  return (timeInfo.tm_year + 1900) * 10000
       + (timeInfo.tm_mon + 1) * 100
       + timeInfo.tm_mday;
}

bool getLocalTimeInfo(struct tm &timeInfo) {
  return getLocalTime(&timeInfo, 50);
}

void saveSchedule() {
  preferences.putBool("enabled", scheduleEnabled);

  for (int i = 0; i < 3; i++) {
    String timeKey = "time" + String(i);
    String dayKey = "day" + String(i);

    preferences.putInt(timeKey.c_str(), feedTimes[i]);
    preferences.putInt(dayKey.c_str(), lastFedDay[i]);
  }
}

void loadSchedule() {
  scheduleEnabled = preferences.getBool("enabled", false);

  for (int i = 0; i < 3; i++) {
    String timeKey = "time" + String(i);
    String dayKey = "day" + String(i);

    feedTimes[i] = preferences.getInt(timeKey.c_str(), -1);
    lastFedDay[i] = preferences.getInt(dayKey.c_str(), 0);
  }
}

void handleStatus() {
  bool online = WiFi.status() == WL_CONNECTED;

  String json = "{\"online\":";
  json += online ? "true" : "false";

  json += ",\"ip\":\"";
  json += online ? WiFi.localIP().toString() : "";
  json += "\",\"angle\":";
  json += String(servoAngle);

  json += ",\"feeding\":";
  json += feeding ? "true" : "false";

  json += ",\"autoMode\":";
  json += scheduleEnabled ? "true" : "false";

  json += "}";

  sendJson(200, json);
}

void handleFeed() {
  if (!startFeeding()) {
    sendJson(409,
      "{\"success\":false,\"message\":\"Feeding already in progress.\"}");
    return;
  }

  sendJson(200,
    "{\"success\":true,\"message\":\"Manual feeding started.\"}");
}

void handleGetSchedule() {
  String json = "{\"enabled\":";
  json += scheduleEnabled ? "true" : "false";

  json += ",\"times\":[";

  for (int i = 0; i < 3; i++) {
    if (i > 0) json += ",";
    json += String(feedTimes[i]);
  }

  json += "]}";

  sendJson(200, json);
}

void handleSaveSchedule() {
  if (!server.hasArg("t1") ||
      !server.hasArg("t2") ||
      !server.hasArg("t3") ||
      !server.hasArg("enabled")) {
    sendJson(400,
      "{\"success\":false,\"message\":\"Missing schedule settings.\"}");
    return;
  }

  int newTimes[3];

  for (int i = 0; i < 3; i++) {
    String key = "t" + String(i + 1);
    String value = server.arg(key);

    if (value == "") {
      newTimes[i] = -1;
      continue;
    }

    int colon = value.indexOf(':');

    if (colon < 1 || colon != 2 || value.length() != 5) {
      sendJson(400,
        "{\"success\":false,\"message\":\"Invalid time format.\"}");
      return;
    }

    String hourText = value.substring(0, 2);
    String minuteText = value.substring(3, 5);

    for (int j = 0; j < 2; j++) {
      if (!isDigit(hourText[j]) || !isDigit(minuteText[j])) {
        sendJson(400,
          "{\"success\":false,\"message\":\"Invalid time digits.\"}");
        return;
      }
    }

    int hour = hourText.toInt();
    int minute = minuteText.toInt();

    if (hour > 23 || minute > 59) {
      sendJson(400,
        "{\"success\":false,\"message\":\"Invalid time value.\"}");
      return;
    }

    newTimes[i] = hour * 60 + minute;
  }

  bool enabled = server.arg("enabled") == "1";

  if (enabled &&
      newTimes[0] < 0 &&
      newTimes[1] < 0 &&
      newTimes[2] < 0) {
    sendJson(400,
      "{\"success\":false,\"message\":\"Set at least one feeding time.\"}");
    return;
  }

  for (int i = 0; i < 3; i++) {
    feedTimes[i] = newTimes[i];
  }

  scheduleEnabled = enabled;
  saveSchedule();

  sendJson(200,
    "{\"success\":true,\"message\":\"Schedule saved successfully.\"}");

  Serial.println("Schedule settings saved.");
}

void handleStopSchedule() {
  scheduleEnabled = false;
  saveSchedule();

  sendJson(200,
    "{\"success\":true,\"message\":\"Daily schedule stopped.\"}");

  Serial.println("DAILY SCHEDULE DISABLED");
}

void handleServo() {
  if (feeding) {
    sendJson(409,
      "{\"success\":false,\"message\":\"Servo unavailable during feeding.\"}");
    return;
  }

  if (!server.hasArg("angle")) {
    sendJson(400,
      "{\"success\":false,\"message\":\"Missing angle.\"}");
    return;
  }

  String value = server.arg("angle");
  char* end = nullptr;
  long angle = strtol(value.c_str(), &end, 10);

  if (value.isEmpty() || end == value.c_str() ||
      *end != '\0' || angle < 0 || angle > 180) {
    sendJson(400,
      "{\"success\":false,\"message\":\"Angle must be 0-180.\"}");
    return;
  }

  servoAngle = (int)angle;
  feederServo.write(servoAngle);

  String json = "{\"success\":true,\"angle\":";
  json += String(servoAngle);
  json += ",\"message\":\"Servo position updated.\"}";

  sendJson(200, json);
}

String contentTypeFor(String path) {
  if (path.endsWith(".html")) return "text/html";
  if (path.endsWith(".css")) return "text/css";
  if (path.endsWith(".js")) return "application/javascript";
  if (path.endsWith(".json")) return "application/json";
  if (path.endsWith(".ico")) return "image/x-icon";
  return "text/plain";
}

void handleNotFound() {
  if (server.uri().startsWith("/api/")) {
    sendJson(404,
      "{\"success\":false,\"message\":\"API endpoint not found.\"}");
    return;
  }

  if (!filesystemReady) {
    sendJson(503,
      "{\"success\":false,\"message\":\"LittleFS is unavailable.\"}");
    return;
  }

  String path = server.uri();

  if (path == "/") path = "/index.html";

  if (!LittleFS.exists(path)) {
    addCorsHeaders();
    server.send(404, "text/plain", "File not found");
    return;
  }

  File file = LittleFS.open(path, "r");

  if (!file || file.isDirectory()) {
    if (file) file.close();

    addCorsHeaders();
    server.send(404, "text/plain", "File not found");
    return;
  }

  addCorsHeaders();
  server.streamFile(file, contentTypeFor(path));
  file.close();
}

void checkDailySchedule() {
  if (!scheduleEnabled || feeding) return;

  struct tm timeInfo;

  if (!getLocalTimeInfo(timeInfo)) return;

  int today = getTodayKey(timeInfo);
  int currentMinute = timeInfo.tm_hour * 60 + timeInfo.tm_min;

  for (int i = 0; i < 3; i++) {
    if (feedTimes[i] < 0) continue;

    if (currentMinute == feedTimes[i] &&
        lastFedDay[i] != today) {

      if (startFeeding()) {
        lastFedDay[i] = today;

        String key = "day" + String(i);
        preferences.putInt(key.c_str(), today);

        Serial.printf(
          "DAILY SCHEDULE %d TRIGGERED\n", i + 1
        );
      }

      break;
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  feederServo.setPeriodHertz(50);
  feederServo.attach(SERVO_PIN, 500, 2400);
  feederServo.write(CLOSED_ANGLE);

  preferences.begin("smartfeeder", false);
  loadSchedule();

  filesystemReady = LittleFS.begin(false);

  if (!filesystemReady) {
    Serial.println("LittleFS mount failed.");
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  Serial.println("Connecting to Wi-Fi...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  configTime(
    GMT_OFFSET_SEC,
    DAYLIGHT_OFFSET_SEC,
    "pool.ntp.org",
    "time.google.com",
    "time.nist.gov"
  );

  server.collectHeaders(
    (const char*[]){"Origin"}, 1
  );

  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/feed", HTTP_POST, handleFeed);
  server.on("/api/schedule", HTTP_GET, handleGetSchedule);
  server.on("/api/schedule", HTTP_POST, handleSaveSchedule);
  server.on("/api/schedule/stop", HTTP_POST, handleStopSchedule);
  server.on("/api/servo", HTTP_POST, handleServo);

  server.on("/api/status", HTTP_OPTIONS, handleOptions);
  server.on("/api/feed", HTTP_OPTIONS, handleOptions);
  server.on("/api/schedule", HTTP_OPTIONS, handleOptions);
  server.on("/api/schedule/stop", HTTP_OPTIONS, handleOptions);
  server.on("/api/servo", HTTP_OPTIONS, handleOptions);

  server.onNotFound(handleNotFound);
  server.begin();

  Serial.println("SmartFeeder server started.");
}

void loop() {
  server.handleClient();

  bool connected = WiFi.status() == WL_CONNECTED;

  if (connected && !wifiWasConnected) {
    Serial.println("WIFI CONNECTED SUCCESSFULLY!");
    Serial.print("SSID: ");
    Serial.println(WiFi.SSID());
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    Serial.print("Dashboard: http://");
    Serial.println(WiFi.localIP());
  }

  if (!connected && wifiWasConnected) {
    Serial.println("Wi-Fi disconnected.");
  }

  wifiWasConnected = connected;

  unsigned long now = millis();

  if (feeding && now - feedingStartTime >= FEED_DURATION) {
    finishFeeding();
  }

  checkDailySchedule();
}
