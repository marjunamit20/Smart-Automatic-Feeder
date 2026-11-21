
// ========================================
// SMART PET FEEDER - WEBSITE SCRIPT
// ========================================

const BROKER = "ws://broker.hivemq.com:8000/mqtt";

const CONTROL_TOPIC =
    "automaticfeeder/demo123/control";

const STATUS_TOPIC =
    "automaticfeeder/demo123/status";

// ========================================
// MQTT CLIENT
// ========================================

const client = mqtt.connect(BROKER, {
    reconnectPeriod: 3000,
    connectTimeout: 10000,
    clean: true
});

let connected = false;
let feedRequestPending = false;
let feedTimeout = null;

let feedingGrams = 50;

// ========================================
// HTML ELEMENTS
// ========================================

const connectionElement =
    document.getElementById("connectionStatus");

const mqttStatusElement =
    document.getElementById("mqttStatus");

const feederStatusElement =
    document.getElementById("feederStatus");

const feedButton =
    document.getElementById("feedButton");

const weightElement =
    document.getElementById("weightValue");

// ========================================
// GRAM SETTINGS
// ========================================

function setGrams(amount) {

    document.getElementById("feedingGrams").value = amount;

    updateGramsPreview();
}

function updateGramsPreview() {

    const amount = Number(
        document.getElementById("feedingGrams").value
    );

    document.getElementById("gramsPreview").textContent =
        Number.isFinite(amount) ? amount + " g" : "-- g";
}

document.getElementById("feedingGrams")
    .addEventListener("input", updateGramsPreview);

function saveGrams() {

    const amount = Number(
        document.getElementById("feedingGrams").value
    );

    if (
        !Number.isInteger(amount) ||
        amount < 10 ||
        amount > 200
    ) {
        alert("Enter a whole number between 10g and 200g.");
        return;
    }

    feedingGrams = amount;

    localStorage.setItem(
        "petFeederGrams",
        String(feedingGrams)
    );

    document.getElementById("selectedGrams").textContent =
        feedingGrams + " g";

    document.getElementById("targetWeight").textContent =
        feedingGrams + " g";

    alert("Feeding amount saved: " + feedingGrams + " grams!");
}

function loadGrams() {

    const saved = Number(
        localStorage.getItem("petFeederGrams")
    );

    if (
        Number.isInteger(saved) &&
        saved >= 10 &&
        saved <= 200
    ) {
        feedingGrams = saved;
    }

    document.getElementById("feedingGrams").value =
        feedingGrams;

    document.getElementById("selectedGrams").textContent =
        feedingGrams + " g";

    document.getElementById("targetWeight").textContent =
        feedingGrams + " g";

    updateGramsPreview();
}

loadGrams();

// ========================================
// CONNECTION DISPLAY
// ========================================

function updateConnection(status) {

    connected = status;

    if (status) {

        connectionElement.textContent =
            "● FEEDER CONNECTED";

        connectionElement.classList.add("connected");

        mqttStatusElement.textContent = "Connected";

    } else {

        connectionElement.textContent =
            "● FEEDER DISCONNECTED";

        connectionElement.classList.remove("connected");

        mqttStatusElement.textContent = "Disconnected";
    }

    updateFeedButton();
}

function updateFeedButton() {

    if (!connected) {

        feedButton.disabled = true;
        feedButton.textContent = "FEEDER OFFLINE";

    } else if (feedRequestPending) {

        feedButton.disabled = true;
        feedButton.textContent = "🥩 FEEDING...";

    } else {

        feedButton.disabled = false;
        feedButton.textContent = "🥩 FEED NOW";
    }
}

// ========================================
// RESET FEED REQUEST
// ========================================

function resetFeedRequest() {

    feedRequestPending = false;

    if (feedTimeout) {
        clearTimeout(feedTimeout);
        feedTimeout = null;
    }

    updateFeedButton();
}

// ========================================
// MQTT EVENTS
// ========================================

client.on("connect", () => {

    console.log("MQTT Connected!");

    updateConnection(true);

    client.subscribe(STATUS_TOPIC, (error) => {

        if (error) {
            console.error("Subscribe error:", error);
        } else {
            console.log("Subscribed to status topic.");
        }

    });

});

client.on("offline", () => updateConnection(false));
client.on("close", () => updateConnection(false));

client.on("error", (error) => {

    console.error("MQTT Error:", error);
    updateConnection(false);
});

// ========================================
// RECEIVE ESP32 MESSAGES
// ========================================

client.on("message", (topic, message) => {

    const received = message.toString();

    if (topic !== STATUS_TOPIC) return;

    console.log("ESP32:", received);

    if (received.startsWith("WEIGHT_G:")) {

        const weight = Number(
            received.replace("WEIGHT_G:", "")
        );

        if (Number.isFinite(weight)) {
            weightElement.textContent =
                Math.max(0, weight).toFixed(1) + " g";
        }

        return;
    }

    if (received.startsWith("WEIGHT_RAW:")) {
        return;
    }

    if (received === "FEEDING") {

        feederStatusElement.textContent = "Feeding...";
        feedRequestPending = true;
        updateFeedButton();

        return;
    }

    if (received === "READY") {

        feederStatusElement.textContent = "Ready";
        resetFeedRequest();

        return;
    }

    if (received.startsWith("ERROR:")) {

        feederStatusElement.textContent = received;
        resetFeedRequest();

        alert(received);

        return;
    }

    feederStatusElement.textContent = received;
});

// ========================================
// FEED NOW
// ONE CLICK = ONE COMMAND
// ========================================

function feedNow(source = "manual") {

    if (!connected) {
        alert("Feeder is not connected!");
        return false;
    }

    if (feedRequestPending) {
        console.log("Feeding already in progress.");
        return false;
    }

    const amount = feedingGrams;

    if (
        !Number.isInteger(amount) ||
        amount < 10 ||
        amount > 200
    ) {
        alert("Invalid feeding amount!");
        return false;
    }

    feedRequestPending = true;

    updateFeedButton();

    feederStatusElement.textContent =
        "Sending feeding command...";

    document.getElementById("targetWeight").textContent =
        amount + " g";

    console.log("Sending feeding amount:", amount);

    // ESP32 receives FEED:50, for example.
    client.publish(
        CONTROL_TOPIC,
        "FEED:" + amount,
        { qos: 0, retain: false },
        (error) => {

            if (error) {

                console.error(error);

                feederStatusElement.textContent =
                    "Command failed";

                resetFeedRequest();

            } else {

                console.log(
                    "Feeding command sent:",
                    amount,
                    "grams"
                );

            }
        }
    );

    // Timeout: do not automatically send another command.
    feedTimeout = setTimeout(() => {

        if (feedRequestPending) {

            feederStatusElement.textContent =
                "No ESP32 response - check feeder";

            resetFeedRequest();

            alert(
                "Feeder response timeout. Check the ESP32 before trying again."
            );
        }

    }, 20000);

    return true;
}

// ========================================
// CLOCK
// ========================================

function updateClock() {

    const now = new Date();

    document.getElementById("currentTime").textContent =
        now.toLocaleTimeString("en-US");

    document.getElementById("currentDate").textContent =
        now.toDateString();
}

setInterval(updateClock, 1000);
updateClock();

// ========================================
// FEEDING SCHEDULE
// ========================================

const alarms = [
    { id: 1, time: "07:00", enabled: true },
    { id: 2, time: "18:00", enabled: true }
];

let lastTriggered = {
    1: "",
    2: ""
};

// ========================================
// LOAD SCHEDULE
// ========================================

function loadSchedule() {

    const saved = localStorage.getItem(
        "petFeederSchedule"
    );

    if (saved) {

        try {

            const data = JSON.parse(saved);

            alarms.forEach(alarm => {

                const savedAlarm = data.find(
                    item => item.id === alarm.id
                );

                if (savedAlarm) {
                    alarm.time = savedAlarm.time;
                    alarm.enabled = savedAlarm.enabled;
                }

            });

        } catch (error) {

            console.error("Schedule error:", error);
        }
    }

    document.getElementById("alarm1Time").value =
        alarms[0].time;

    document.getElementById("alarm2Time").value =
        alarms[1].time;

    document.getElementById("alarm1Enabled").checked =
        alarms[0].enabled;

    document.getElementById("alarm2Enabled").checked =
        alarms[1].enabled;
}

loadSchedule();

// ========================================
// SAVE SCHEDULE
// ========================================

function saveSchedule() {

    alarms[0].time =
        document.getElementById("alarm1Time").value;

    alarms[1].time =
        document.getElementById("alarm2Time").value;

    alarms[0].enabled =
        document.getElementById("alarm1Enabled").checked;

    alarms[1].enabled =
        document.getElementById("alarm2Enabled").checked;

    if (
        (alarms[0].enabled && !alarms[0].time) ||
        (alarms[1].enabled && !alarms[1].time)
    ) {
        alert("Please select a time for each enabled alarm.");
        return;
    }

    localStorage.setItem(
        "petFeederSchedule",
        JSON.stringify(alarms)
    );

    lastTriggered = {
        1: "",
        2: ""
    };

    alert("Feeding schedule saved!");
}

// ========================================
// AUTOMATIC FEEDING
// ========================================

function checkSchedule() {

    const now = new Date();

    const currentTime =
        String(now.getHours()).padStart(2, "0") +
        ":" +
        String(now.getMinutes()).padStart(2, "0");

    const today = now.toDateString();

    alarms.forEach(alarm => {

        if (!alarm.enabled) return;

        if (alarm.time !== currentTime) return;

        if (lastTriggered[alarm.id] === today) return;

        // Mark as triggered to avoid repeated attempts.
        lastTriggered[alarm.id] = today;

        console.log("Alarm activated:", alarm.id);

        if (connected && !feedRequestPending) {

            feedNow("schedule");

        } else {

            console.log(
                "Scheduled feeding skipped: feeder offline or busy."
            );

        }

    });
}

setInterval(checkSchedule, 1000);

console.log("SMART PET FEEDER DASHBOARD READY!");
