
#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ESP32Servo.h>
#include "HX711.h"
#include <math.h>

// ========================================
// WIFI SETTINGS
// ========================================

const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";

// ========================================
// MQTT SETTINGS
// ========================================

const char* MQTT_SERVER = "broker.hivemq.com";
const int MQTT_PORT = 1883;

const char* CONTROL_TOPIC =
    "automaticfeeder/demo123/control";

const char* STATUS_TOPIC =
    "automaticfeeder/demo123/status";

// ========================================
// ESP32-S3 PIN SETTINGS
// ========================================

#define SERVO_PIN 13
#define HX711_DT 4
#define HX711_SCK 5

// ========================================
// HX711 CALIBRATION
// ========================================

// Wokwi 5kg HX711 starting calibration.
// Recalibrate for physical hardware.

const float CALIBRATION_FACTOR = 0.42f;

// ========================================
// FEEDING SETTINGS
// ========================================

const float MIN_FEED_GRAMS = 10.0f;
const float MAX_FEED_GRAMS = 200.0f;

const int CLOSED_POSITION = 0;
const int OPEN_POSITION = 90;

const float FEED_TOLERANCE = 1.0f;

const unsigned long FEED_TIMEOUT = 15000;
const unsigned long WEIGHT_INTERVAL = 500;
const unsigned long SENSOR_TIMEOUT = 1500;
const unsigned long HX711_RETRY_INTERVAL = 3000;

const int MAX_SENSOR_FAILURES = 3;

// ========================================
// OBJECTS
// ========================================

WiFiClient espClient;
PubSubClient mqtt(espClient);

Servo feederServo;
HX711 scale;

// ========================================
// VARIABLES
// ========================================

bool feeding = false;
bool hx711Ready = false;

float targetGrams = 50.0f;
float currentGrams = 0.0f;

unsigned long feedStartTime = 0;
unsigned long lastWeightUpdate = 0;
unsigned long lastHX711Retry = 0;

int sensorFailures = 0;

// ========================================
// MQTT STATUS
// ========================================

void publishStatus(const char* status) {

    Serial.println(status);

    if (mqtt.connected()) {
        mqtt.publish(STATUS_TOPIC, status);
    }
}

// ========================================
// WIFI CONNECTION
// ========================================

void connectWiFi() {

    Serial.println("Connecting to WiFi...");

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    while (WiFi.status() != WL_CONNECTED) {

        delay(500);
        Serial.print(".");
    }

    Serial.println();
    Serial.println("WiFi connected!");

    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
}

// ========================================
// HX711 INITIALIZATION
// ========================================

bool initializeHX711() {

    Serial.println("Checking HX711...");

    if (!scale.wait_ready_timeout(3000)) {

        Serial.println("HX711 NOT DETECTED!");

        hx711Ready = false;

        return false;
    }

    scale.set_scale(CALIBRATION_FACTOR);

    Serial.println("HX711 connected!");

    Serial.println("Taring scale...");

    scale.tare(10);

    currentGrams = 0.0f;
    sensorFailures = 0;

    hx711Ready = true;

    Serial.println("HX711 READY!");

    return true;
}

// ========================================
// READ FOOD WEIGHT
// ========================================

bool readFoodWeight() {

    if (!hx711Ready) {
        return false;
    }

    // Wait for sensor data.

    if (!scale.wait_ready_timeout(SENSOR_TIMEOUT)) {

        Serial.println("HX711 timeout!");

        return false;
    }

    // Read average measurement.

    float measured = scale.get_units(3);

    if (!isfinite(measured)) {

        Serial.println("Invalid weight reading!");

        return false;
    }

    if (measured < 0.0f) {
        measured = 0.0f;
    }

    currentGrams = measured;

    return true;
}

// ========================================
// SEND WEIGHT TO WEBSITE
// ========================================

void sendWeight() {

    char message[40];

    snprintf(
        message,
        sizeof(message),
        "WEIGHT_G:%.1f",
        currentGrams
    );

    if (mqtt.connected()) {

        mqtt.publish(
            STATUS_TOPIC,
            message
        );
    }
}

// ========================================
// START FEEDING
// ========================================

void startFeeding(float amount) {

    if (feeding) {

        Serial.println("Feeding already in progress!");

        return;
    }

    if (amount < MIN_FEED_GRAMS ||
        amount > MAX_FEED_GRAMS) {

        publishStatus("ERROR:Invalid feeding amount");

        return;
    }

    if (!hx711Ready ||
        !scale.wait_ready_timeout(SENSOR_TIMEOUT)) {

        publishStatus("ERROR:HX711 not ready");

        return;
    }

    Serial.println("----------------------------");

    targetGrams = amount;

    Serial.print("Target grams: ");
    Serial.println(targetGrams);

    // The food tray must be empty here.

    scale.tare(10);

    currentGrams = 0.0f;
    sensorFailures = 0;

    feedStartTime = millis();
    lastWeightUpdate = millis();

    feeding = true;

    // Open the feeder.

    feederServo.write(OPEN_POSITION);

    publishStatus("FEEDING");

    sendWeight();

    Serial.println("Feeding started!");
}

// ========================================
// STOP FEEDING
// ========================================

void stopFeeding(const char* reason) {

    // Always close the feeder.

    feederServo.write(CLOSED_POSITION);

    feeding = false;

    Serial.println("----------------------------");

    Serial.println(reason);

    Serial.println("----------------------------");

    publishStatus(reason);

    sendWeight();
}

// ========================================
// FEEDING PROCESS
// ========================================

void processFeeding() {

    if (!feeding) {
        return;
    }

    unsigned long now = millis();

    // SAFETY TIMEOUT

    if (now - feedStartTime >= FEED_TIMEOUT) {

        stopFeeding("ERROR:Feeding timeout");

        return;
    }

    // READ SENSOR PERIODICALLY

    if (now - lastWeightUpdate >= WEIGHT_INTERVAL) {

        lastWeightUpdate = now;

        if (!readFoodWeight()) {

            sensorFailures++;

            Serial.print("Sensor failure: ");

            Serial.println(sensorFailures);

            if (sensorFailures >= MAX_SENSOR_FAILURES) {

                stopFeeding(
                    "ERROR:HX711 reading failed"
                );
            }

            return;
        }

        // Sensor is working.

        sensorFailures = 0;

        Serial.print("Food weight: ");

        Serial.print(currentGrams, 1);

        Serial.println(" g");

        // Update website.

        sendWeight();

        // CHECK TARGET WEIGHT

        if (currentGrams >=
            (targetGrams - FEED_TOLERANCE)) {

            Serial.println("Target amount reached!");

            stopFeeding("READY");

            return;
        }
    }
}

// ========================================
// MQTT CALLBACK
// ========================================

void mqttCallback(
    char* topic,
    byte* payload,
    unsigned int length
) {

    String message = "";

    for (unsigned int i = 0; i < length; i++) {

        message += (char)payload[i];
    }

    Serial.print("Received command: ");

    Serial.println(message);

    if (String(topic) != CONTROL_TOPIC) {
        return;
    }

    if (!message.startsWith("FEED:")) {
        return;
    }

    if (feeding) {

        Serial.println("Feeding already active!");

        return;
    }

    String amountText = message.substring(5);

    if (amountText.length() == 0) {

        publishStatus("ERROR:Invalid amount format");

        return;
    }

    // Validate the requested amount.

    for (unsigned int i = 0;
         i < amountText.length();
         i++) {

        if (!isDigit(amountText[i])) {

            publishStatus(
                "ERROR:Invalid amount format"
            );

            return;
        }
    }

    float amount = amountText.toFloat();

    startFeeding(amount);
}

// ========================================
// MQTT CONNECTION
// ========================================

void reconnectMQTT() {

    while (!mqtt.connected()) {

        Serial.println("Connecting to MQTT...");

        String clientId = "ESP32Feeder-";

        clientId += String(
            (uint32_t)ESP.getEfuseMac(),
            HEX
        );

        if (mqtt.connect(clientId.c_str())) {

            Serial.println("MQTT connected!");

            mqtt.subscribe(CONTROL_TOPIC);

            publishStatus("READY");

        } else {

            Serial.print("MQTT failed, state: ");

            Serial.println(mqtt.state());

            delay(2000);
        }
    }
}

// ========================================
// SETUP
// ========================================

void setup() {

    Serial.begin(115200);

    delay(1000);

    Serial.println();
    Serial.println("============================");
    Serial.println("SMART AUTOMATIC PET FEEDER");
    Serial.println("============================");

    // SERVO SETUP

    feederServo.setPeriodHertz(50);

    feederServo.attach(
        SERVO_PIN,
        500,
        2400
    );

    feederServo.write(CLOSED_POSITION);

    // HX711 SETUP

    scale.begin(
        HX711_DT,
        HX711_SCK
    );

    initializeHX711();

    // WIFI SETUP

    connectWiFi();

    // MQTT SETUP

    mqtt.setServer(
        MQTT_SERVER,
        MQTT_PORT
    );

    mqtt.setCallback(mqttCallback);

    mqtt.setBufferSize(512);

    reconnectMQTT();

    Serial.println("============================");
    Serial.println("SMART PET FEEDER READY!");
    Serial.println("============================");
}

// ========================================
// MAIN LOOP
// ========================================

void loop() {

    // WIFI RECONNECTION

    if (WiFi.status() != WL_CONNECTED) {

        connectWiFi();
    }

    // MQTT RECONNECTION

    if (!mqtt.connected()) {

        reconnectMQTT();
    }

    // HANDLE MQTT MESSAGES

    mqtt.loop();

    // RETRY HX711 IF NOT READY

    if (!hx711Ready &&
        !feeding &&
        millis() - lastHX711Retry >= HX711_RETRY_INTERVAL) {

        lastHX711Retry = millis();

        initializeHX711();
    }

    // NORMAL WEIGHT MONITORING

    if (!feeding &&
        hx711Ready &&
        millis() - lastWeightUpdate >= 2000) {

        lastWeightUpdate = millis();

        if (readFoodWeight()) {

            sendWeight();

            Serial.print("Current weight: ");

            Serial.print(currentGrams, 1);

            Serial.println(" g");
        }
    }

    // AUTOMATIC FEEDING

    processFeeding();
}
