const express = require("express");
const cors = require("cors");
const fs = require("fs");
const path = require("path");

const app = express();
const PORT = process.env.PORT || 3000;
const DEVICE_API_KEY = process.env.DEVICE_API_KEY || "nfc-device-secret-change-me";
const DATA_DIR = process.env.DATA_DIR || path.join(__dirname, "data");
const STORE_FILE = path.join(DATA_DIR, "store.json");

app.use(cors());
app.use(express.json({ limit: "1mb" }));
app.use(express.static(path.join(__dirname, "public")));

function defaultStore() {
  return {
    users: {},
    logs: [],
    device: {
      last_seen: null,
      last_uid: null,
      online: false,
      ip: null,
      ssid: null,
    },
  };
}

function loadStore() {
  try {
    if (!fs.existsSync(DATA_DIR)) fs.mkdirSync(DATA_DIR, { recursive: true });
    if (!fs.existsSync(STORE_FILE)) {
      const empty = defaultStore();
      fs.writeFileSync(STORE_FILE, JSON.stringify(empty, null, 2));
      return empty;
    }
    return { ...defaultStore(), ...JSON.parse(fs.readFileSync(STORE_FILE, "utf8")) };
  } catch (err) {
    console.error("loadStore failed", err);
    return defaultStore();
  }
}

function saveStore(store) {
  try {
    if (!fs.existsSync(DATA_DIR)) fs.mkdirSync(DATA_DIR, { recursive: true });
    fs.writeFileSync(STORE_FILE, JSON.stringify(store, null, 2));
  } catch (err) {
    console.error("saveStore failed", err);
  }
}

let store = loadStore();

function usersArray() {
  return Object.entries(store.users).map(([uid, u]) => ({
    uid,
    name: u.name || "",
    active: Number(u.active) ? 1 : 0,
  }));
}

function requireDeviceKey(req, res, next) {
  const key = req.header("X-Device-Key") || req.query.key || "";
  if (key !== DEVICE_API_KEY) {
    return res.status(401).json({ error: "unauthorized device" });
  }
  return next();
}

app.get("/api/health", (_req, res) => {
  res.json({ ok: true, service: "nfc-access-cloud" });
});

app.get("/api/users", (_req, res) => {
  res.json({ users: usersArray() });
});

app.post("/api/users", (req, res) => {
  const uid = String(req.body.uid || "")
    .trim()
    .toUpperCase();
  const name = String(req.body.name || "").trim();
  const active = Number(req.body.active) ? 1 : 0;
  if (!uid || !name) return res.status(400).json({ error: "uid and name required" });
  store.users[uid] = { name, active };
  saveStore(store);
  res.json({ status: "ok", uid });
});

app.delete("/api/users", (req, res) => {
  const uid = String(req.query.uid || "")
    .trim()
    .toUpperCase();
  if (!uid || !store.users[uid]) return res.status(404).json({ error: "user not found" });
  delete store.users[uid];
  saveStore(store);
  res.json({ status: "deleted", uid });
});

app.get("/api/logs", (_req, res) => {
  res.json({ logs: store.logs.slice(-500) });
});

app.post("/api/logs/clear", (_req, res) => {
  store.logs = [];
  saveStore(store);
  res.json({ status: "cleared" });
});

app.get("/api/last_scan", (_req, res) => {
  res.json({ uid: store.device.last_uid || null });
});

app.get("/api/status", (_req, res) => {
  const lastSeen = store.device.last_seen ? Date.parse(store.device.last_seen) : 0;
  const ageMs = lastSeen ? Date.now() - lastSeen : null;
  const online = Boolean(lastSeen && ageMs < 120_000);
  res.json({
    mode: "cloud",
    url: process.env.RENDER_EXTERNAL_URL || "https://sa-avyc.onrender.com",
    user_count: usersArray().length,
    last_uid: store.device.last_uid || null,
    device_online: online,
    device_status_text: online ? "متصلة" : "غير متصلة",
    device_last_seen: store.device.last_seen,
    device_last_seen_sec: ageMs == null ? null : Math.floor(ageMs / 1000),
    device_ip: store.device.ip,
    device_ssid: store.device.ssid,
    uptime_sec: Math.floor(process.uptime()),
  });
});

// ---- Device endpoints (ESP32) ----
app.get("/api/device/users", requireDeviceKey, (_req, res) => {
  res.json({ users: usersArray() });
});

app.post("/api/device/scan", requireDeviceKey, (req, res) => {
  const body = req.body || {};
  const line = JSON.stringify({
    ...body,
    received_at: new Date().toISOString(),
  });
  store.logs.push(line);
  if (store.logs.length > 1000) store.logs = store.logs.slice(-1000);
  if (body.uid) store.device.last_uid = String(body.uid).toUpperCase();
  store.device.last_seen = new Date().toISOString();
  saveStore(store);
  res.json({ status: "ok" });
});

app.post("/api/device/heartbeat", requireDeviceKey, (req, res) => {
  store.device.last_seen = new Date().toISOString();
  store.device.ip = req.body.ip || store.device.ip;
  store.device.ssid = req.body.ssid || store.device.ssid;
  if (req.body.last_uid) store.device.last_uid = String(req.body.last_uid).toUpperCase();
  saveStore(store);
  res.json({ status: "ok", user_count: usersArray().length });
});

app.get("*", (_req, res) => {
  res.sendFile(path.join(__dirname, "public", "index.html"));
});

app.listen(PORT, () => {
  console.log(`NFC cloud listening on :${PORT}`);
});
