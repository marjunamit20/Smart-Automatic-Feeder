"use strict";

// ==========================================
// 1. ESP32 CONFIGURATION
// ==========================================

const ESP32_BASE_URL = "http://192.168.18.46";
const API_BASE_URL = ESP32_BASE_URL.replace(/\/+$/, "");

const REQUEST_TIMEOUT_MS = 5000;
const STATUS_REFRESH_INTERVAL = 2000;

// ==========================================
// 2. SYSTEM VARIABLES
// ==========================================

let connected = false;
let feeding = false;
let scheduleEnabled = false;
let commandPending = false;
let statusRequestPending = false;

// ==========================================
// 3. HTML ELEMENTS
// ==========================================

const connectionElement = document.getElementById("connection");
const deviceStatusElement = document.getElementById("deviceStatus");
const feederStatusElement = document.getElementById("feederStatus");
const servoStatusElement = document.getElementById("servoStatus");
const deviceClock = document.getElementById("deviceClock");
const timeStatus = document.getElementById("timeStatus");
const feedButton = document.getElementById("feedButton");
const saveButton = document.getElementById("saveButton");
const stopScheduleButton = document.getElementById("stopScheduleButton");
const commandMessage = document.getElementById("commandMessage");
const scheduleMessage = document.getElementById("scheduleMessage");
const scheduleStatus = document.getElementById("scheduleStatus");
const feedAngleInput = document.getElementById("feedAngleInput");

const timeInputs = [
    document.getElementById("time1"),
    document.getElementById("time2"),
    document.getElementById("time3")
];

// ==========================================
// 4. ACTIVITY LOG
// ==========================================

function logActivity(message) {
    const activity = document.getElementById("activity");
    const entry = document.createElement("p");
    entry.textContent = "● " + new Date().toLocaleTimeString("en-PH") + " - " + message;
    activity.prepend(entry);

    while (activity.children.length > 15) {
        activity.lastElementChild.remove();
    }
}

// ==========================================
// 5. MESSAGE DISPLAY
// ==========================================

function showMessage(message, element = commandMessage) {
    element.textContent = message;
    logActivity(message);
}

// ==========================================
// 6. BUTTON CONTROLS
// ==========================================

function updateControls() {
    feedButton.disabled = !connected || feeding || commandPending;
    saveButton.disabled = !connected || commandPending;
    stopScheduleButton.disabled = !connected || !scheduleEnabled || commandPending;
    feedAngleInput.disabled = !connected || feeding || commandPending;
}

// ==========================================
// 7. API REQUEST
// ==========================================

async function apiRequest(path, method = "GET", body = null) {
    const controller = new AbortController();
    const timeout = setTimeout(() => controller.abort(), REQUEST_TIMEOUT_MS);

    try {
        const options = {
            method,
            signal: controller.signal,
            cache: "no-store"
        };

        if (body) {
            options.headers = { "Content-Type": "application/x-www-form-urlencoded" };
            options.body = body.toString();
        }

        const response = await fetch(API_BASE_URL + path, options);
        let data;

        try {
            data = await response.json();
        } catch {
            throw new Error("Invalid ESP32 response.");
        }

        if (!response.ok || data.success === false) {
            throw new Error(data.message || "ESP32 rejected the request.");
        }

        return data;
    } catch (error) {
        if (error.name === "AbortError") throw new Error("ESP32 request timed out.");
        if (error instanceof TypeError) throw new Error("Cannot reach ESP32. Check Wi-Fi and IP address.");
        throw error;
    } finally {
        clearTimeout(timeout);
    }
}

// ==========================================
// 8. CONNECTION STATUS
// ==========================================

function updateConnectionStatus(online, ip = "") {
    connected = online;
    connectionElement.textContent = online ? "● ONLINE" : "● OFFLINE";
    connectionElement.classList.toggle("online", online);
    connectionElement.classList.toggle("offline", !online);

    deviceStatusElement.textContent = online
        ? "ESP32 connected at " + ip
        : "ESP32 disconnected.";
}

// ==========================================
// 9. REFRESH ESP32 STATUS
// ==========================================

async function refreshStatus() {
    if (statusRequestPending) return;
    statusRequestPending = true;

    try {
        const data = await apiRequest("/api/status");

        updateConnectionStatus(data.online === true, data.ip || "");

        feeding = data.feeding === true;
        feederStatusElement.textContent = feeding ? "FEEDING" : "READY";

        if (Number.isFinite(Number(data.angle))) {
            servoStatusElement.textContent = data.angle + "°";
        }

        // Schedule
        if (typeof data.autoMode === "boolean") {
            scheduleEnabled = data.autoMode;
        } else if (typeof data.scheduleEnabled === "boolean") {
            scheduleEnabled = data.scheduleEnabled;
        }
        scheduleStatus.textContent = scheduleEnabled ? "ACTIVE" : "STOPPED";

        // Clock
        if (data.clock) {
            deviceClock.textContent = data.clock;
        } else {
            deviceClock.textContent = new Date().toLocaleTimeString("en-PH", {
                timeZone: "Asia/Manila",
                hour12: true
            });
        }

        if (data.timeSynced === true) {
            timeStatus.textContent = "✓ Philippine time synchronized.";
            timeStatus.style.color = "#087f5b";
        } else {
            timeStatus.textContent = "Using local Philippine time.";
            timeStatus.style.color = "#e67700";
        }

    } catch (error) {
        updateConnectionStatus(false);
        deviceClock.textContent = "--:--:--";
        timeStatus.textContent = "ESP32 time unavailable.";
        feederStatusElement.textContent = "UNKNOWN";
    } finally {
        statusRequestPending = false;
        updateControls();
    }
}

// ==========================================
// 10. MANUAL FEEDING
// ==========================================

async function feedNow() {
    if (!connected || feeding || commandPending) return;

    let angle = Number(feedAngleInput.value);

    if (isNaN(angle) || angle < 0 || angle > 180) {
        showMessage("Please enter a valid angle (0 - 180)");
        return;
    }

    commandPending = true;
    updateControls();
    showMessage(`Feeding at ${angle}°...`);

    try {
        const body = new URLSearchParams();
        body.append("angle", angle);

        const data = await apiRequest("/api/feed", "POST", body);
        showMessage(data.message || "Feeding started.");
    } catch (error) {
        showMessage("Feeding failed: " + error.message);
    } finally {
        commandPending = false;
        await refreshStatus();
    }
}

// ==========================================
// 11. LOAD SCHEDULE
// ==========================================

async function loadSchedule() {
    try {
        const data = await apiRequest("/api/schedule");

        if (!Array.isArray(data.times)) {
            throw new Error("Invalid schedule data from ESP32.");
        }

        scheduleEnabled = data.enabled === true;

        timeInputs.forEach((input, index) => {
            const minutes = data.times[index];
            if (Number.isInteger(minutes) && minutes >= 0 && minutes < 1440) {
                const hours = Math.floor(minutes / 60);
                const mins = minutes % 60;
                input.value = String(hours).padStart(2, "0") + ":" + String(mins).padStart(2, "0");
            } else {
                input.value = "";
            }
        });

        if (Number.isFinite(Number(data.feedAngle))) {
            feedAngleInput.value = data.feedAngle;
        }

        scheduleStatus.textContent = scheduleEnabled ? "ACTIVE" : "STOPPED";
        showMessage("Saved daily schedule loaded.", scheduleMessage);
    } catch (error) {
        showMessage("Could not load schedule: " + error.message, scheduleMessage);
    }
    updateControls();
}

// ==========================================
// 12. SAVE SCHEDULE
// ==========================================

async function saveSchedule() {
    if (!connected || commandPending) return;

    const times = timeInputs.map(input => input.value);
    const selectedTimes = times.filter(time => time !== "");

    if (selectedTimes.length === 0) {
        showMessage("Please select at least one feeding time.", scheduleMessage);
        return;
    }

    if (new Set(selectedTimes).size !== selectedTimes.length) {
        showMessage("Duplicate feeding times are not allowed.", scheduleMessage);
        return;
    }

    commandPending = true;
    updateControls();
    showMessage("Saving daily feeding schedule...", scheduleMessage);

    const body = new URLSearchParams();
    body.append("t1", times[0]);
    body.append("t2", times[1]);
    body.append("t3", times[2]);

    try {
        const data = await apiRequest("/api/schedule", "POST", body);
        scheduleEnabled = true;
        scheduleStatus.textContent = "ACTIVE";
        showMessage(data.message || "Daily schedule saved successfully.", scheduleMessage);
    } catch (error) {
        showMessage("Schedule saving failed: " + error.message, scheduleMessage);
    } finally {
        commandPending = false;
        await refreshStatus();
    }
}

// ==========================================
// 13. STOP SCHEDULE
// ==========================================

async function stopSchedule() {
    if (!connected || commandPending || !scheduleEnabled) return;

    commandPending = true;
    updateControls();
    showMessage("Stopping daily feeding schedule...", scheduleMessage);

    try {
        const data = await apiRequest("/api/schedule/stop", "POST");
        scheduleEnabled = false;
        scheduleStatus.textContent = "STOPPED";
        showMessage(data.message || "Daily schedule stopped.", scheduleMessage);
    } catch (error) {
        showMessage("Could not stop schedule: " + error.message, scheduleMessage);
    } finally {
        commandPending = false;
        await refreshStatus();
    }
}

// ==========================================
// 14. CLOCK
// ==========================================

function updateLocalClock() {
    if (!connected) {
        deviceClock.textContent = new Date().toLocaleTimeString("en-PH", {
            timeZone: "Asia/Manila",
            hour12: true
        });
    }
}

// ==========================================
// 15. INITIALIZE
// ==========================================

async function initializeDashboard() {
    logActivity("SmartFeeder dashboard initialized.");
    updateLocalClock();

    await refreshStatus();
    await loadFeedAngleOnce();   // ← load angle once only

    if (connected) {
        await loadSchedule();
    }

    updateControls();
}

initializeDashboard();
setInterval(refreshStatus, STATUS_REFRESH_INTERVAL);
setInterval(updateLocalClock, 1000);

// Load the saved angle ONLY ONCE when page starts
async function loadFeedAngleOnce() {
    try {
        const data = await apiRequest("/api/status");
        if (Number.isFinite(Number(data.feedAngle))) {
            feedAngleInput.value = data.feedAngle;
        }
    } catch (e) {
        // ignore
    }
}