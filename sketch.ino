
#include <Arduino.h>
#include <ESP32Servo.h>
#include <LittleFS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>
#include <stdlib.h>

// ==========================================
// WIFI CONFIGURATION
// ==========================================

const char* ssid = "HUAWEI-9KXt";
const char* password = "YOUR_WIFI_PASSWORD";

// ==========================================
// HARDWARE
// ==========================================

constexpr int SERVO_PIN = 18;
constexpr int LED_PIN = 2;

constexpr int CLOSED_ANGLE = 0;
constexpr int OPEN_ANGLE = 90;

constexpr unsigned long FEED_DURATION = 5000;

// ==========================================
// PHILIPPINE TIME
// ==========================================

const char* ntpServer = "pool.ntp.org";

const long gmtOffset_sec = 8 * 3600;
const int daylightOffset_sec = 0;

// ==========================================
// OBJECTS
// ==========================================

WebServer server(80);
Servo feederServo;

// ==========================================
// VARIABLES
// ==========================================

bool isFeeding = false;
bool scheduleEnabled = false;
bool filesystemReady = false;
bool timeSynced = false;
bool wifiWasConnected = false;

int servoAngle = CLOSED_ANGLE;

int scheduleTimes[3] = {-1, -1, -1};
int lastTriggeredMinute[3] = {-1, -1, -1};

unsigned long feedingStartTime = 0;

String feedingSource = "";
String serialCommand = "";

// ==========================================
// SAVE SCHEDULE TO LITTLEFS
// ==========================================

void saveSchedule() {

    File file = LittleFS.open("/schedule.txt", "w");

    if (!file) {
        Serial.println("Schedule save failed.");
        return;
    }

    file.println(scheduleEnabled ? 1 : 0);

    for (int i = 0; i < 3; i++) {
        file.println(scheduleTimes[i]);
    }

    file.close();

    Serial.println("Schedule saved successfully.");
}

// ==========================================
// LOAD SCHEDULE
// ==========================================

void loadSchedule() {

    if (!LittleFS.exists("/schedule.txt")) {
        Serial.println("No saved schedule.");
        return;
    }

    File file = LittleFS.open("/schedule.txt", "r");

    if (!file) return;

    scheduleEnabled = file.readStringUntil('\n').toInt() == 1;

    for (int i = 0; i < 3; i++) {

        if (file.available()) {
            scheduleTimes[i] =
                file.readStringUntil('\n').toInt();
        }
    }

    file.close();

    Serial.println("Saved schedule loaded.");
}

// ==========================================
// FEEDING
// ==========================================

bool startFeeding(const String& source) {

    if (isFeeding) {
        Serial.println("Feeding already in progress.");
        return false;
    }

    isFeeding = true;

    feedingStartTime = millis();

    feedingSource = source;

    servoAngle = OPEN_ANGLE;

    feederServo.write(OPEN_ANGLE);

    digitalWrite(LED_PIN, HIGH);

    Serial.println("FEEDING STARTED");
    Serial.print("Source: ");
    Serial.println(source);

    return true;
}

void finishFeeding() {

    feederServo.write(CLOSED_ANGLE);

    servoAngle = CLOSED_ANGLE;

    digitalWrite(LED_PIN, LOW);

    isFeeding = false;

    Serial.println("FEEDING COMPLETED");
}

// ==========================================
// TIME SYNCHRONIZATION
// ==========================================

void setupTime() {

    configTime(
        gmtOffset_sec,
        daylightOffset_sec,
        ntpServer
    );

    Serial.println("NTP synchronization started.");
}

bool getCurrentTime(struct tm* timeInfo) {

    if (!getLocalTime(timeInfo, 100)) {
        timeSynced = false;
        return false;
    }

    timeSynced = true;

    return true;
}

// ==========================================
// SCHEDULE CHECKER
// ==========================================

void checkSchedule() {

    if (!scheduleEnabled || isFeeding) return;

    struct tm timeInfo;

    if (!getCurrentTime(&timeInfo)) return;

    int currentMinute =
        timeInfo.tm_hour * 60 + timeInfo.tm_min;

    int currentDayMinute =
        timeInfo.tm_hour * 60 + timeInfo.tm_min;

    for (int i = 0; i < 3; i++) {

        if (scheduleTimes[i] < 0) continue;

        if (currentMinute == scheduleTimes[i]) {

            if (lastTriggeredMinute[i] != currentDayMinute) {

                lastTriggeredMinute[i] = currentDayMinute;

                String source =
                    "DAILY SCHEDULE " + String(i + 1);

                startFeeding(source);
            }
        }
    }
}

// ==========================================
// CORS
// ==========================================

void addCorsHeaders() {

    String origin = server.header("Origin");

    if (
        origin.startsWith("http://localhost:") ||
        origin.startsWith("http://127.0.0.1:") ||
        origin.startsWith("http://192.168.")
    ) {

        server.sendHeader(
            "Access-Control-Allow-Origin",
            origin
        );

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

void sendJson(int code, const String& json) {

    addCorsHeaders();

    server.send(
        code,
        "application/json",
        json
    );
}

void handleOptions() {

    addCorsHeaders();

    server.send(204, "text/plain", "");
}

// ==========================================
// STATUS API
// ==========================================

void handleStatus() {

    struct tm timeInfo;

    String clockText = "--:--:--";

    if (getCurrentTime(&timeInfo)) {

        char buffer[12];

        strftime(
            buffer,
            sizeof(buffer),
            "%H:%M:%S",
            &timeInfo
        );

        clockText = buffer;
    }

    String json = "{";

    json += "\"success\":true,";
    json += "\"online\":true,";
    json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
    json += "\"angle\":" + String(servoAngle) + ",";
    json += "\"feeding\":";
    json += isFeeding ? "true," : "false,";

    json += "\"autoMode\":";
    json += scheduleEnabled ? "true," : "false,";

    json += "\"scheduleEnabled\":";
    json += scheduleEnabled ? "true," : "false,";

    json += "\"timeSynced\":";
    json += timeSynced ? "true," : "false,";

    json += "\"clock\":\"" + clockText + "\"";

    json += "}";

    sendJson(200, json);
}

// ==========================================
// MANUAL FEED API
// ==========================================

void handleFeed() {

    if (!startFeeding("MANUAL")) {

        sendJson(
            409,
            "{\"success\":false,\"message\":\"Already feeding.\"}"
        );

        return;
    }

    sendJson(
        200,
        "{\"success\":true,\"message\":\"Manual feeding started.\"}"
    );
}

// ==========================================
// SCHEDULE GET API
// ==========================================

void handleGetSchedule() {

    String json = "{";

    json += "\"success\":true,";

    json += "\"enabled\":";
    json += scheduleEnabled ? "true," : "false,";

    json += "\"times\":[";

    for (int i = 0; i < 3; i++) {

        json += String(scheduleTimes[i]);

        if (i < 2) json += ",";
    }

    json += "]}";

    sendJson(200, json);
}

// ==========================================
// SCHEDULE POST API
// ==========================================

int timeToMinutes(String value) {

    value.trim();

    int separator = value.indexOf(':');

    if (separator < 0) return -1;

    int hour = value.substring(0, separator).toInt();

    int minute = value.substring(separator + 1).toInt();

    if (
        hour < 0 || hour > 23 ||
        minute < 0 || minute > 59
    ) {
        return -1;
    }

    return hour * 60 + minute;
}

void handleSaveSchedule() {

    int newTimes[3];

    const char* names[] = {"t1", "t2", "t3"};

    for (int i = 0; i < 3; i++) {

        if (!server.hasArg(names[i])) {
            newTimes[i] = -1;
            continue;
        }

        String value = server.arg(names[i]);

        if (value.isEmpty()) {
            newTimes[i] = -1;
        } else {

            newTimes[i] = timeToMinutes(value);

            if (newTimes[i] < 0) {

                sendJson(
                    400,
                    "{\"success\":false,\"message\":\"Invalid schedule time.\"}"
                );

                return;
            }
        }
    }

    bool hasTime = false;

    for (int i = 0; i < 3; i++) {

        if (newTimes[i] >= 0) hasTime = true;

        for (int j = i + 1; j < 3; j++) {

            if (
                newTimes[i] >= 0 &&
                newTimes[i] == newTimes[j]
            ) {

                sendJson(
                    400,
                    "{\"success\":false,\"message\":\"Duplicate times are not allowed.\"}"
                );

                return;
            }
        }
    }

    if (!hasTime) {

        sendJson(
            400,
            "{\"success\":false,\"message\":\"Select at least one feeding time.\"}"
        );

        return;
    }

    for (int i = 0; i < 3; i++) {
        scheduleTimes[i] = newTimes[i];
        lastTriggeredMinute[i] = -1;
    }

    scheduleEnabled = true;

    saveSchedule();

    Serial.println("DAILY SCHEDULE UPDATED");

    for (int i = 0; i < 3; i++) {

        Serial.print("Schedule ");
        Serial.print(i + 1);
        Serial.print(": ");
        Serial.println(scheduleTimes[i]);
    }

    sendJson(
        200,
        "{\"success\":true,\"message\":\"Daily schedule saved and activated.\"}"
    );
}

// ==========================================
// STOP SCHEDULE API
// ==========================================

void handleStopSchedule() {

    scheduleEnabled = false;

    saveSchedule();

    Serial.println("Daily schedule stopped.");

    sendJson(
        200,
        "{\"success\":true,\"message\":\"Daily schedule stopped.\"}"
    );
}

// ==========================================
// SERVO API
// ==========================================

void handleServo() {

    if (isFeeding) {

        sendJson(
            409,
            "{\"success\":false,\"message\":\"Feeding in progress.\"}"
        );

        return;
    }

    if (!server.hasArg("angle")) {

        sendJson(
            400,
            "{\"success\":false,\"message\":\"Missing angle.\"}"
        );

        return;
    }

    int angle = server.arg("angle").toInt();

    if (angle < 0 || angle > 180) {

        sendJson(
            400,
            "{\"success\":false,\"message\":\"Invalid servo angle.\"}"
        );

        return;
    }

    servoAngle = angle;

    feederServo.write(angle);

    sendJson(
        200,
        "{\"success\":true,\"message\":\"Servo position updated.\"}"
    );
}

// ==========================================
// SERIAL COMMANDS
// ==========================================

void processSerialCommand(String command) {

    command.trim();
    command.toUpperCase();

    if (command == "FEED") {

        startFeeding("SERIAL");
    }

    else if (command == "STOP") {

        scheduleEnabled = false;
        saveSchedule();

        Serial.println("Schedule stopped.");
    }

    else if (command == "STATUS") {

        Serial.println("========== STATUS ==========");

        Serial.print("Wi-Fi: ");
        Serial.println(WiFi.SSID());

        Serial.print("IP: ");
        Serial.println(WiFi.localIP());

        Serial.print("Schedule: ");
        Serial.println(scheduleEnabled ? "ACTIVE" : "STOPPED");

        Serial.print("Feeding: ");
        Serial.println(isFeeding ? "YES" : "NO");

        Serial.println("============================");
    }
}

void readSerialCommands() {

    while (Serial.available()) {

        char c = Serial.read();

        if (c == '\n') {

            processSerialCommand(serialCommand);

            serialCommand = "";
        }

        else if (c != '\r' && serialCommand.length() < 32) {

            serialCommand += c;
        }
    }
}

// ==========================================
// SETUP
// ==========================================

void setup() {

    Serial.begin(115200);

    delay(1000);

    Serial.println();
    Serial.println("SMARTFEEDER STARTING");

    pinMode(LED_PIN, OUTPUT);

    digitalWrite(LED_PIN, LOW);

    feederServo.setPeriodHertz(50);

    feederServo.attach(
        SERVO_PIN,
        500,
        2400
    );

    feederServo.write(CLOSED_ANGLE);

    // LITTLEFS

    filesystemReady = LittleFS.begin(true);

    if (filesystemReady) {

        Serial.println("LittleFS ready.");

        loadSchedule();
    }

    // WIFI

    WiFi.mode(WIFI_STA);

    WiFi.setAutoReconnect(true);

    WiFi.begin(ssid, password);

    Serial.print("Connecting to Wi-Fi");

    unsigned long start = millis();

    while (
        WiFi.status() != WL_CONNECTED &&
        millis() - start < 20000
    ) {

        delay(500);

        Serial.print(".");
    }

    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {

        wifiWasConnected = true;

        Serial.println("WIFI CONNECTED!");

        Serial.println(WiFi.SSID());

        Serial.println(WiFi.localIP());

        setupTime();

    } else {

        Serial.println("Wi-Fi connection failed.");
    }

    // API ROUTES

    server.on("/api/status", HTTP_GET, handleStatus);

    server.on("/api/feed", HTTP_POST, handleFeed);

    server.on("/api/schedule", HTTP_GET, handleGetSchedule);

    server.on("/api/schedule", HTTP_POST, handleSaveSchedule);

    server.on("/api/schedule/stop", HTTP_POST, handleStopSchedule);

    server.on("/api/servo", HTTP_POST, handleServo);

    // CORS

    server.on("/api/status", HTTP_OPTIONS, handleOptions);
    server.on("/api/feed", HTTP_OPTIONS, handleOptions);
    server.on("/api/schedule", HTTP_OPTIONS, handleOptions);
    server.on("/api/schedule/stop", HTTP_OPTIONS, handleOptions);
    server.on("/api/servo", HTTP_OPTIONS, handleOptions);

    const char* headers[] = {"Origin"};

    server.collectHeaders(headers, 1);

    server.begin();

    Serial.println("Web server started.");

    Serial.println("Schedule API ready.");
}

// ==========================================
// LOOP
// ==========================================

void loop() {

    server.handleClient();

    readSerialCommands();

    // FEEDING TIMER

    if (
        isFeeding &&
        millis() - feedingStartTime >= FEED_DURATION
    ) {

        finishFeeding();
    }

    // DAILY SCHEDULE

    checkSchedule();

    // WIFI RECONNECT

    if (WiFi.status() != WL_CONNECTED) {

        if (wifiWasConnected) {

            Serial.println("Wi-Fi disconnected.");

            wifiWasConnected = false;
        }

    } else if (!wifiWasConnected) {

        wifiWasConnected = true;

        Serial.println("Wi-Fi reconnected!");

        Serial.println(WiFi.localIP());

        setupTime();
    }

    delay(10);
}
