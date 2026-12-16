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
    pending_time: null,
    device: {
      last_seen: null,
      last_uid: null,
      online: false,
      ip: null,
      ssid: null,
      local_time: null,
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

function parseLog(entry) {
  try {
    return typeof entry === "string" ? JSON.parse(entry) : entry;
  } catch {
    return { raw: entry };
  }
}

function parsedLogs() {
  return store.logs.map(parseLog).filter(Boolean);
}

function requireDeviceKey(req, res, next) {
  const key = req.header("X-Device-Key") || req.query.key || "";
  if (key !== DEVICE_API_KEY) {
    return res.status(401).json({ error: "unauthorized device" });
  }
  return next();
}

function buildStats() {
  const logs = parsedLogs();
  const now = Date.now();
  const dayAgo = now - 24 * 60 * 60 * 1000;

  let authorized = 0;
  let denied = 0;
  let inactive = 0;
  const hourly = Array.from({ length: 24 }, () => ({ total: 0, ok: 0, bad: 0 }));
  const byUser = {};

  for (const log of logs) {
    const status = String(log.status || "");
    const t = Date.parse(log.received_at || "") || Number(log.timestamp) * 1000 || 0;
    if (status === "authorized") authorized += 1;
    else if (status === "inactive") inactive += 1;
    else if (status) denied += 1;

    if (t >= dayAgo) {
      const hourIndex = Math.floor((t - dayAgo) / (60 * 60 * 1000));
      const idx = Math.min(23, Math.max(0, hourIndex));
      hourly[idx].total += 1;
      if (status === "authorized") hourly[idx].ok += 1;
      else hourly[idx].bad += 1;
    }

    const name = log.user_name || log.uid || "غير معروف";
    if (!byUser[name]) byUser[name] = 0;
    byUser[name] += 1;
  }

  const topUsers = Object.entries(byUser)
    .sort((a, b) => b[1] - a[1])
    .slice(0, 8)
    .map(([name, count]) => ({ name, count }));

  const hourLabels = hourly.map((_, i) => {
    const d = new Date(dayAgo + i * 3600000);
    return `${String(d.getHours()).padStart(2, "0")}:00`;
  });

  return {
    totals: {
      scans: logs.length,
      authorized,
      denied,
      inactive,
      users: usersArray().length,
      active_users: usersArray().filter((u) => u.active).length,
    },
    hourly: {
      labels: hourLabels,
      total: hourly.map((h) => h.total),
      authorized: hourly.map((h) => h.ok),
      denied: hourly.map((h) => h.bad),
    },
    top_users: topUsers,
    recent: logs.slice(-30).reverse(),
  };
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
  res.json({ logs: store.logs.slice(-500), events: parsedLogs().slice(-500).reverse() });
});

app.post("/api/logs/clear", (_req, res) => {
  store.logs = [];
  saveStore(store);
  res.json({ status: "cleared" });
});

app.get("/api/stats", (_req, res) => {
  res.json(buildStats());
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
    device_local_time: store.device.local_time || null,
    pending_time: store.pending_time || null,
    uptime_sec: Math.floor(process.uptime()),
  });
});

app.get("/api/time", (_req, res) => {
  res.json({
    pending_time: store.pending_time || null,
    device_local_time: store.device.local_time || null,
  });
});

app.post("/api/time", (req, res) => {
  const y = Number(req.body.year);
  const m = Number(req.body.month);
  const d = Number(req.body.day);
  const hh = Number(req.body.hour);
  const mm = Number(req.body.minute);
  const ss = Number(req.body.second || 0);
  if (
    !y ||
    m < 1 ||
    m > 12 ||
    d < 1 ||
    d > 31 ||
    hh < 0 ||
    hh > 23 ||
    mm < 0 ||
    mm > 59 ||
    ss < 0 ||
    ss > 59
  ) {
    return res.status(400).json({ error: "invalid datetime" });
  }
  store.pending_time = {
    year: y,
    month: m,
    day: d,
    hour: hh,
    minute: mm,
    second: ss,
    set_at: new Date().toISOString(),
  };
  saveStore(store);
  res.json({ status: "queued", pending_time: store.pending_time });
});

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

  const uid = String(body.uid || "")
    .trim()
    .toUpperCase();
  if (uid) {
    store.device.last_uid = uid;
    // Keep Users tab in sync with cards the device already knows
    const existing = store.users[uid];
    const name =
      (body.user_name && String(body.user_name).trim()) ||
      (existing && existing.name) ||
      `بطاقة ${uid.slice(-4)}`;
    let active = existing ? Number(existing.active) : 0;
    if (body.status === "authorized") active = 1;
    else if (body.status === "inactive") active = 0;
    store.users[uid] = { name, active };
  }

  store.device.last_seen = new Date().toISOString();
  saveStore(store);
  res.json({ status: "ok" });
});

app.post("/api/device/heartbeat", requireDeviceKey, (req, res) => {
  store.device.last_seen = new Date().toISOString();
  store.device.ip = req.body.ip || store.device.ip;
  store.device.ssid = req.body.ssid || store.device.ssid;
  if (req.body.last_uid) store.device.last_uid = String(req.body.last_uid).toUpperCase();
  if (req.body.local_time) store.device.local_time = String(req.body.local_time);
  if (req.body.time_ack) {
    store.pending_time = null;
  }
  saveStore(store);
  res.json({
    status: "ok",
    user_count: usersArray().length,
    pending_time: store.pending_time || null,
  });
});

app.get("*", (_req, res) => {
  res.sendFile(path.join(__dirname, "public", "index.html"));
});

app.listen(PORT, "0.0.0.0", () => {
  console.log(`NFC cloud listening on 0.0.0.0:${PORT}`);
});
