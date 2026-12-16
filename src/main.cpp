#include <Arduino.h>
#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <LiquidCrystalArabic_I2C.h>
#include <ThreeWire.h>
#include <RtcDS1302.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include "web_ui.h"

// --- Pin Definitions ---

// Indicators
#define LED_GREEN_PIN 13
#define LED_RED_PIN 27
#define BUZZER_PIN 14

// RTC (DS1302)
#define DS1302_DAT 33
#define DS1302_CLK 25
#define DS1302_RST 26

// RFID
#define RST_PIN 17
#define SS_PIN 5

// SoftAP fallback only if home WiFi connection fails.
static const char *AP_SSID = "NFC-Access";
static const char *AP_PASS = "nfc12345";

// Home WiFi (2.4GHz hotspot from iPad)
static const char *HOME_WIFI_SSID = "iPad";
static const char *HOME_WIFI_PASS = "12312311";

// Cloud dashboard on Render
static const char *CLOUD_BASE_URL = "https://sa-avyc.onrender.com";
static const char *DEVICE_API_KEY = "nfc-device-secret-change-me";
static const uint32_t CLOUD_SYNC_MS = 20000;

LiquidCrystalArabic lcdAdmin(0x27, 16, 2); // Admin Screen
LiquidCrystalArabic lcdMain(0x23, 16, 2);  // Main Greeting Screen

MFRC522 mfrc522(SS_PIN, RST_PIN);
ThreeWire myWire(DS1302_DAT, DS1302_CLK, DS1302_RST);
RtcDS1302<ThreeWire> Rtc(myWire);

Preferences prefsUsers;
Preferences prefsWifi;
WebServer server(80);

String lastScannedUID = "";
bool isIdleScreenDrawn = false;
bool wifiStaConnected = false;
String wifiModeLabel = "ap"; // "sta" or "ap"
uint32_t lastCloudSyncMs = 0;

static const char *USERS_FILE = "/users.json";
static const char *LOGS_FILE = "/logs.txt";

bool saveUsersDoc(JsonDocument &doc);
bool loadUsersDoc(JsonDocument &doc);

bool cloudConfigured()
{
  String url = String(CLOUD_BASE_URL);
  return url.length() > 8 && url.indexOf("YOUR-APP") < 0;
}

bool cloudGet(const String &path, String &responseBody)
{
  if (!wifiStaConnected || !cloudConfigured())
    return false;

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  String url = String(CLOUD_BASE_URL) + path;
  if (!http.begin(client, url))
    return false;
  http.setTimeout(15000);
  http.addHeader("X-Device-Key", DEVICE_API_KEY);
  int code = http.GET();
  responseBody = http.getString();
  http.end();
  return code >= 200 && code < 300;
}

bool cloudPost(const String &path, const String &jsonBody, String &responseBody)
{
  if (!wifiStaConnected || !cloudConfigured())
    return false;

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  String url = String(CLOUD_BASE_URL) + path;
  if (!http.begin(client, url))
    return false;
  http.setTimeout(15000);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", DEVICE_API_KEY);
  int code = http.POST(jsonBody);
  responseBody = http.getString();
  http.end();
  return code >= 200 && code < 300;
}

bool syncUsersFromCloud()
{
  String body;
  if (!cloudGet("/api/device/users", body))
    return false;

  JsonDocument doc;
  if (deserializeJson(doc, body))
    return false;

  JsonArray users = doc["users"].as<JsonArray>();
  if (users.isNull())
    return false;

  JsonDocument local;
  JsonObject root = local.to<JsonObject>();
  for (JsonObject u : users)
  {
    String uid = u["uid"] | "";
    String name = u["name"] | "";
    int active = u["active"] | 0;
    uid.trim();
    uid.toUpperCase();
    if (uid.length() == 0 || name.length() == 0)
      continue;
    JsonObject row = root[uid].to<JsonObject>();
    row["name"] = name;
    row["active"] = active ? 1 : 0;
    prefsUsers.putString(uid.c_str(), name + "," + String(active ? 1 : 0));
  }
  saveUsersDoc(local);
  Serial.println("{\"event\":\"cloud_users_synced\",\"count\":" + String(users.size()) + "}");
  return true;
}

bool postScanToCloud(const String &jsonOutput)
{
  String resp;
  bool ok = cloudPost("/api/device/scan", jsonOutput, resp);
  if (ok)
    Serial.println("{\"event\":\"cloud_scan_sent\"}");
  else
    Serial.println("{\"event\":\"cloud_scan_failed\"}");
  return ok;
}

bool applyPendingTimeFromCloud(JsonVariantConst pending)
{
  if (pending.isNull() || !pending.is<JsonObjectConst>())
    return false;

  int year = pending["year"] | 0;
  int month = pending["month"] | 0;
  int day = pending["day"] | 0;
  int hour = pending["hour"] | 0;
  int minute = pending["minute"] | 0;
  int second = pending["second"] | 0;
  if (year < 2020 || month < 1 || month > 12 || day < 1 || day > 31)
    return false;

  Rtc.SetDateTime(RtcDateTime(year, month, day, hour, minute, second));
  isIdleScreenDrawn = false;
  Serial.println("{\"event\":\"time_set_from_dashboard\"}");
  return true;
}

bool cloudHeartbeat()
{
  RtcDateTime now = Rtc.GetDateTime();
  char localBuf[32];
  snprintf(localBuf, sizeof(localBuf), "%04u-%02u-%02u %02u:%02u:%02u",
           now.Year(), now.Month(), now.Day(), now.Hour(), now.Minute(), now.Second());

  JsonDocument doc;
  doc["ip"] = WiFi.localIP().toString();
  doc["ssid"] = WiFi.SSID();
  doc["local_time"] = localBuf;
  if (lastScannedUID.length())
    doc["last_uid"] = lastScannedUID;
  String body;
  serializeJson(doc, body);
  String resp;
  if (!cloudPost("/api/device/heartbeat", body, resp))
    return false;

  JsonDocument reply;
  if (!deserializeJson(reply, resp))
  {
    if (applyPendingTimeFromCloud(reply["pending_time"]))
    {
      RtcDateTime synced = Rtc.GetDateTime();
      char syncedBuf[32];
      snprintf(syncedBuf, sizeof(syncedBuf), "%04u-%02u-%02u %02u:%02u:%02u",
               synced.Year(), synced.Month(), synced.Day(),
               synced.Hour(), synced.Minute(), synced.Second());

      JsonDocument ack;
      ack["ip"] = WiFi.localIP().toString();
      ack["ssid"] = WiFi.SSID();
      ack["local_time"] = syncedBuf;
      ack["time_ack"] = true;
      String ackBody;
      serializeJson(ack, ackBody);
      String ackResp;
      cloudPost("/api/device/heartbeat", ackBody, ackResp);
    }
  }
  return true;
}

void maybeSyncCloud(bool force = false)
{
  if (!wifiStaConnected || !cloudConfigured())
    return;
  uint32_t nowMs = millis();
  if (!force && (nowMs - lastCloudSyncMs) < CLOUD_SYNC_MS)
    return;
  lastCloudSyncMs = nowMs;
  syncUsersFromCloud();
  cloudHeartbeat();
}

String currentWebIp()
{
  if (wifiStaConnected)
    return WiFi.localIP().toString();
  return WiFi.softAPIP().toString();
}

void printWifiHelp()
{
  Serial.println("{\"event\":\"usb_help\",\"hint\":\"Send JSON lines over USB Serial at 115200\"}");
  Serial.println("{\"example\":\"{\\\"cmd\\\":\\\"wifi_set\\\",\\\"ssid\\\":\\\"MyWiFi\\\",\\\"pass\\\":\\\"MyPass\\\"}\"}");
  Serial.println("{\"example\":\"{\\\"cmd\\\":\\\"wifi_status\\\"}\"}");
  Serial.println("{\"example\":\"{\\\"cmd\\\":\\\"wifi_clear\\\"}\"}");
  Serial.println("{\"example\":\"{\\\"cmd\\\":\\\"add_user\\\",\\\"uid\\\":\\\"AABBCCDD\\\",\\\"name\\\":\\\"Ali\\\",\\\"active\\\":1}\"}");
}

bool connectWifiSta(const String &ssid, const String &pass, uint32_t timeoutMs = 20000)
{
  if (ssid.length() == 0)
    return false;

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);
  delay(100);
  WiFi.begin(ssid.c_str(), pass.c_str());

  lcdMain.clear();
  lcdMain.print("Connecting WiFi");
  lcdMain.setCursor(0, 1);
  lcdMain.print(ssid.substring(0, 16));

  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs)
  {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED)
  {
    wifiStaConnected = true;
    wifiModeLabel = "sta";
    return true;
  }

  wifiStaConnected = false;
  return false;
}

void startSoftApFallback()
{
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  wifiStaConnected = false;
  wifiModeLabel = "ap";
}

// Mecca / Riyadh timezone = UTC+3 (no daylight saving)
void syncTimeMecca()
{
  configTime(3 * 3600, 0, "pool.ntp.org", "time.google.com", "time.nist.gov");

  struct tm timeinfo;
  bool ok = false;
  uint32_t start = millis();
  while ((millis() - start) < 12000)
  {
    if (getLocalTime(&timeinfo, 1000))
    {
      ok = true;
      break;
    }
    delay(200);
  }

  if (!ok)
  {
    Serial.println("{\"event\":\"time_sync_failed\"}");
    return;
  }

  RtcDateTime dt(
      timeinfo.tm_year + 1900,
      timeinfo.tm_mon + 1,
      timeinfo.tm_mday,
      timeinfo.tm_hour,
      timeinfo.tm_min,
      timeinfo.tm_sec);
  Rtc.SetDateTime(dt);

  char buf[40];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
           timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
           timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  Serial.println(String("{\"event\":\"time_synced\",\"tz\":\"Asia/Riyadh\",\"local\":\"") + buf + "\"}");
}

void applyWifiFromPrefs(bool restartHttp = false)
{
  String ssid = prefsWifi.getString("ssid", "");
  String pass = prefsWifi.getString("pass", "");

  if (ssid.length() > 0)
  {
    Serial.println("{\"event\":\"wifi_connecting\",\"ssid\":\"" + ssid + "\"}");
    if (connectWifiSta(ssid, pass))
    {
      Serial.println("{\"event\":\"wifi_sta_ready\",\"ssid\":\"" + ssid +
                     "\",\"ip\":\"" + WiFi.localIP().toString() +
                     "\",\"url\":\"http://" + WiFi.localIP().toString() + "\"}");
      lcdMain.clear();
      lcdMain.print("WiFi OK");
      lcdMain.setCursor(0, 1);
      lcdMain.print(WiFi.localIP());
      delay(500);
      syncTimeMecca();
      delay(500);
      maybeSyncCloud(true);
      if (restartHttp)
        server.begin();
      return;
    }

    Serial.println("{\"event\":\"wifi_sta_failed\",\"ssid\":\"" + ssid +
                   "\",\"msg\":\"falling back to SoftAP\"}");
  }

  startSoftApFallback();
  Serial.println("{\"event\":\"wifi_ap_ready\",\"ssid\":\"" + String(AP_SSID) +
                 "\",\"ip\":\"" + WiFi.softAPIP().toString() +
                 "\",\"url\":\"http://" + WiFi.softAPIP().toString() +
                 "\",\"hint\":\"Set home WiFi over USB with wifi_set\"}");
  lcdMain.clear();
  lcdMain.print("AP: NFC-Access");
  lcdMain.setCursor(0, 1);
  lcdMain.print(WiFi.softAPIP());
  delay(2000);
  if (restartHttp)
    server.begin();
}

void playHappyMelody()
{
  digitalWrite(LED_GREEN_PIN, HIGH);
  tone(BUZZER_PIN, 1047, 100);
  delay(100);
  tone(BUZZER_PIN, 1319, 100);
  delay(100);
  tone(BUZZER_PIN, 1568, 200);
  delay(200);
  digitalWrite(LED_GREEN_PIN, LOW);
}

void playAngryMelody()
{
  digitalWrite(LED_RED_PIN, HIGH);
  tone(BUZZER_PIN, 250, 300);
  delay(350);
  tone(BUZZER_PIN, 250, 300);
  delay(300);
  digitalWrite(LED_RED_PIN, LOW);
}

String formatTimeDigit(int number)
{
  if (number < 10)
    return "0" + String(number);
  return String(number);
}

bool loadUsersDoc(JsonDocument &doc)
{
  File f = LittleFS.open(USERS_FILE, "r");
  if (!f)
  {
    doc.to<JsonObject>();
    return true;
  }
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err)
  {
    doc.clear();
    doc.to<JsonObject>();
    return false;
  }
  if (!doc.is<JsonObject>())
  {
    doc.clear();
    doc.to<JsonObject>();
  }
  return true;
}

bool saveUsersDoc(JsonDocument &doc)
{
  File f = LittleFS.open(USERS_FILE, "w");
  if (!f)
    return false;
  serializeJson(doc, f);
  f.close();
  return true;
}

bool upsertUser(const String &uid, const String &name, int active)
{
  if (uid.length() == 0 || name.length() == 0)
    return false;

  JsonDocument doc;
  loadUsersDoc(doc);
  JsonObject root = doc.as<JsonObject>();
  JsonObject user = root[uid].to<JsonObject>();
  user["name"] = name;
  user["active"] = active ? 1 : 0;
  if (!saveUsersDoc(doc))
    return false;

  // Keep Preferences in sync for older Serial tooling / fallback lookup
  String userData = name + "," + String(active ? 1 : 0);
  prefsUsers.putString(uid.c_str(), userData);
  return true;
}

bool deleteUser(const String &uid)
{
  JsonDocument doc;
  loadUsersDoc(doc);
  if (!doc[uid].is<JsonObject>())
    return false;
  doc.remove(uid);
  prefsUsers.remove(uid.c_str());
  return saveUsersDoc(doc);
}

bool lookupUser(const String &uid, String &name, int &active)
{
  JsonDocument doc;
  loadUsersDoc(doc);
  if (doc[uid].is<JsonObject>())
  {
    name = doc[uid]["name"] | "";
    active = doc[uid]["active"] | 0;
    return name.length() > 0;
  }

  // Fallback to Preferences (migrates into users.json on first successful scan)
  String userData = prefsUsers.getString(uid.c_str(), "");
  if (userData == "")
    return false;

  int commaIndex = userData.indexOf(',');
  if (commaIndex < 0)
    return false;

  name = userData.substring(0, commaIndex);
  active = userData.substring(commaIndex + 1).toInt();
  upsertUser(uid, name, active);
  return true;
}

int countUsers()
{
  JsonDocument doc;
  loadUsersDoc(doc);
  int n = 0;
  for (JsonPair kv : doc.as<JsonObject>())
  {
    (void)kv;
    n++;
  }
  return n;
}

String usersToJsonArray()
{
  JsonDocument doc;
  loadUsersDoc(doc);

  JsonDocument out;
  JsonArray arr = out["users"].to<JsonArray>();
  for (JsonPair kv : doc.as<JsonObject>())
  {
    JsonObject u = arr.add<JsonObject>();
    u["uid"] = kv.key().c_str();
    u["name"] = kv.value()["name"] | "";
    u["active"] = kv.value()["active"] | 0;
  }

  String s;
  serializeJson(out, s);
  return s;
}

void sendJson(int code, const String &body)
{
  server.send(code, "application/json", body);
}

void handleRoot()
{
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleApiUsersGet()
{
  sendJson(200, usersToJsonArray());
}

void handleApiUsersPost()
{
  if (!server.hasArg("plain"))
  {
    sendJson(400, "{\"error\":\"missing body\"}");
    return;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, server.arg("plain"));
  if (err)
  {
    sendJson(400, "{\"error\":\"invalid json\"}");
    return;
  }

  String uid = doc["uid"] | "";
  String name = doc["name"] | "";
  int active = doc["active"] | 1;
  uid.trim();
  uid.toUpperCase();
  name.trim();

  if (!upsertUser(uid, name, active))
  {
    sendJson(400, "{\"error\":\"uid and name required\"}");
    return;
  }

  sendJson(200, "{\"status\":\"ok\",\"uid\":\"" + uid + "\"}");
}

void handleApiUsersDelete()
{
  if (!server.hasArg("uid"))
  {
    sendJson(400, "{\"error\":\"uid required\"}");
    return;
  }
  String uid = server.arg("uid");
  uid.trim();
  uid.toUpperCase();
  if (!deleteUser(uid))
  {
    sendJson(404, "{\"error\":\"user not found\"}");
    return;
  }
  sendJson(200, "{\"status\":\"deleted\",\"uid\":\"" + uid + "\"}");
}

void handleApiLogsGet()
{
  JsonDocument out;
  JsonArray logs = out["logs"].to<JsonArray>();

  File logFile = LittleFS.open(LOGS_FILE, "r");
  if (logFile)
  {
    while (logFile.available())
    {
      String line = logFile.readStringUntil('\n');
      line.trim();
      if (line.length() > 5)
        logs.add(line);
    }
    logFile.close();
  }

  String s;
  serializeJson(out, s);
  sendJson(200, s);
}

void handleApiLogsClear()
{
  LittleFS.remove(LOGS_FILE);
  sendJson(200, "{\"status\":\"cleared\"}");
}

void handleApiLastScan()
{
  JsonDocument out;
  if (lastScannedUID.length())
    out["uid"] = lastScannedUID;
  else
    out["uid"] = nullptr;
  String s;
  serializeJson(out, s);
  sendJson(200, s);
}

void handleApiStatus()
{
  JsonDocument out;
  out["mode"] = wifiModeLabel;
  out["ip"] = currentWebIp();
  out["url"] = "http://" + currentWebIp();
  out["user_count"] = countUsers();
  out["uptime_sec"] = (uint32_t)(millis() / 1000);
  if (lastScannedUID.length())
    out["last_uid"] = lastScannedUID;
  else
    out["last_uid"] = nullptr;

  if (wifiStaConnected)
  {
    out["ssid"] = WiFi.SSID();
    out["password"] = "(hidden)";
    out["rssi"] = WiFi.RSSI();
  }
  else
  {
    out["ssid"] = AP_SSID;
    out["password"] = AP_PASS;
  }

  String s;
  serializeJson(out, s);
  sendJson(200, s);
}

void setupWebServer()
{
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/users", HTTP_GET, handleApiUsersGet);
  server.on("/api/users", HTTP_POST, handleApiUsersPost);
  server.on("/api/users", HTTP_DELETE, handleApiUsersDelete);
  server.on("/api/logs", HTTP_GET, handleApiLogsGet);
  server.on("/api/logs/clear", HTTP_POST, handleApiLogsClear);
  server.on("/api/last_scan", HTTP_GET, handleApiLastScan);
  server.on("/api/status", HTTP_GET, handleApiStatus);
  server.onNotFound([]()
                    { sendJson(404, "{\"error\":\"not found\"}"); });
  server.begin();
}

void setup()
{
  Serial.begin(115200);

  randomSeed(analogRead(0));

  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_RED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  Wire.begin();
  lcdAdmin.init();
  lcdAdmin.backlight();
  lcdMain.init();
  lcdMain.backlight();

  SPI.begin();
  mfrc522.PCD_Init();

  Rtc.Begin();
  if (Rtc.GetIsWriteProtected())
    Rtc.SetIsWriteProtected(false);
  if (!Rtc.GetIsRunning())
    Rtc.SetIsRunning(true);

  prefsUsers.begin("users", false);
  prefsWifi.begin("wifi", false);

  // Seed home WiFi credentials into flash (override anytime with USB wifi_set)
  prefsWifi.putString("ssid", HOME_WIFI_SSID);
  prefsWifi.putString("pass", HOME_WIFI_PASS);

  if (!LittleFS.begin(true))
  {
    Serial.println("{\"status\":\"error\", \"msg\":\"LittleFS Mount Failed\"}");
  }

  if (!LittleFS.exists(USERS_FILE))
  {
    JsonDocument empty;
    empty.to<JsonObject>();
    saveUsersDoc(empty);
  }

  lcdMain.clear();
  lcdMain.printArabic("تشغيل...");
  delay(500);

  applyWifiFromPrefs();
  setupWebServer();
  printWifiHelp();
  lcdMain.clear();
}

void loop()
{
  server.handleClient();
  maybeSyncCloud(false);

  RtcDateTime now = Rtc.GetDateTime();

  if (!isIdleScreenDrawn)
  {
    lcdMain.clear();
    lcdMain.setCursorArabic(0, 0);
    lcdMain.printArabic("أهـلا وسـهـلا!");
    lcdMain.setCursor(0, 1);
    lcdMain.print("Scan the card");
    lcdAdmin.setCursorArabic(0, 0);
    lcdAdmin.printArabic("الوقت الان:");

    isIdleScreenDrawn = true;
  }
  lcdAdmin.setCursor(0, 1);
  lcdAdmin.print(formatTimeDigit(now.Month()) + "/" + formatTimeDigit(now.Day()) + " " +
                 formatTimeDigit(now.Hour()) + ":" + formatTimeDigit(now.Minute()) + ":" +
                 formatTimeDigit(now.Second()));

  if (Serial.available())
  {
    String incoming = Serial.readStringUntil('\n');
    incoming.trim();
    if (incoming.length() > 0)
    {
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, incoming);

    if (!error)
    {
      String cmd = doc["cmd"];

      if (cmd == "wifi_set")
      {
        String ssid = doc["ssid"] | "";
        String pass = doc["pass"] | "";
        ssid.trim();
        if (ssid.length() == 0)
        {
          Serial.println("{\"status\":\"error\",\"msg\":\"ssid required\"}");
        }
        else
        {
          prefsWifi.putString("ssid", ssid);
          prefsWifi.putString("pass", pass);
          Serial.println("{\"status\":\"wifi_saved\",\"ssid\":\"" + ssid + "\"}");
          applyWifiFromPrefs(true);
          Serial.println("{\"event\":\"web_url\",\"url\":\"http://" + currentWebIp() + "\"}");
        }
      }
      else if (cmd == "wifi_clear")
      {
        prefsWifi.remove("ssid");
        prefsWifi.remove("pass");
        startSoftApFallback();
        server.begin();
        Serial.println("{\"status\":\"wifi_cleared\",\"mode\":\"ap\",\"url\":\"http://" +
                       currentWebIp() + "\"}");
      }
      else if (cmd == "wifi_status" || cmd == "help")
      {
        JsonDocument st;
        st["mode"] = wifiModeLabel;
        st["ip"] = currentWebIp();
        st["url"] = "http://" + currentWebIp();
        st["configured_ssid"] = prefsWifi.getString("ssid", "");
        if (wifiStaConnected)
        {
          st["ssid"] = WiFi.SSID();
          st["rssi"] = WiFi.RSSI();
        }
        else
        {
          st["ap_ssid"] = AP_SSID;
          st["ap_pass"] = AP_PASS;
        }
        String out;
        serializeJson(st, out);
        Serial.println(out);
        if (cmd == "help")
          printWifiHelp();
      }
      else if (cmd == "add_user")
      {
        String uid = doc["uid"];
        String name = doc["name"];
        int active = doc["active"];
        uid.trim();
        uid.toUpperCase();
        if (upsertUser(uid, name, active))
          Serial.println("{\"status\":\"user_added\",\"uid\":\"" + uid + "\"}");
        else
          Serial.println("{\"status\":\"error\",\"msg\":\"add_user failed\"}");
      }
      else if (cmd == "list_users")
      {
        Serial.println(usersToJsonArray());
      }
      else if (cmd == "delete_user")
      {
        String uid = doc["uid"] | "";
        uid.trim();
        uid.toUpperCase();
        if (deleteUser(uid))
          Serial.println("{\"status\":\"user_deleted\",\"uid\":\"" + uid + "\"}");
        else
          Serial.println("{\"status\":\"error\",\"msg\":\"user not found\"}");
      }
      else if (cmd == "sync_logs")
      {
        Serial.println("{\"event\":\"sync_start\"}");
        File logFile = LittleFS.open(LOGS_FILE, FILE_READ);
        if (logFile)
        {
          while (logFile.available())
          {
            String line = logFile.readStringUntil('\n');
            if (line.length() > 5)
            {
              Serial.println(line);
            }
          }
          logFile.close();
        }
        Serial.println("{\"event\":\"sync_complete\"}");
      }
      else if (cmd == "clear_logs")
      {
        LittleFS.remove(LOGS_FILE);
        Serial.println("{\"event\":\"logs_cleared\"}");
      }
      else
      {
        Serial.println("{\"status\":\"error\",\"msg\":\"unknown cmd\"}");
        printWifiHelp();
      }
    }
    else
    {
      Serial.println("{\"status\":\"error\",\"msg\":\"invalid json\"}");
      printWifiHelp();
    }
    } // incoming.length() > 0
  }

  if (!mfrc522.PICC_IsNewCardPresent())
    return;
  if (!mfrc522.PICC_ReadCardSerial())
    return;

  String scannedUID = "";
  for (byte i = 0; i < mfrc522.uid.size; i++)
  {
    scannedUID.concat(String(mfrc522.uid.uidByte[i] < 0x10 ? " 0" : ""));
    scannedUID.concat(String(mfrc522.uid.uidByte[i], HEX));
  }
  scannedUID.toUpperCase();
  lastScannedUID = scannedUID;

  String userName = "null";
  String accessStatus = "unauthorized";
  bool isGranted = false;
  String foundName;
  int foundActive = 0;

  if (lookupUser(scannedUID, foundName, foundActive))
  {
    userName = foundName;
    if (foundActive == 1)
    {
      accessStatus = "authorized";
      isGranted = true;
    }
    else
    {
      accessStatus = "inactive";
    }
  }

  String txId = String(now.Unix32Time()) + "-" + String(random(1000, 9999));

  JsonDocument outDoc;
  outDoc["tx_id"] = txId;
  outDoc["event"] = "nfc_scan";
  outDoc["timestamp"] = String(now.Unix32Time());
  outDoc["uid"] = scannedUID;
  outDoc["status"] = accessStatus;

  if (userName == "null")
  {
    outDoc["user_name"] = nullptr;
  }
  else
  {
    outDoc["user_name"] = userName;
  }

  String jsonOutput;
  serializeJson(outDoc, jsonOutput);

  Serial.println(jsonOutput);
  postScanToCloud(jsonOutput);

  File logFile = LittleFS.open(LOGS_FILE, FILE_APPEND);
  if (logFile)
  {
    logFile.println(jsonOutput);
    logFile.close();
  }
  else
  {
    Serial.println("{\"status\":\"error\", \"msg\":\"Failed to open log file\"}");
  }

  lcdMain.clear();
  lcdAdmin.clear();
  isIdleScreenDrawn = false;

  if (isGranted)
  {
    lcdMain.setCursorArabic(0, 0);
    lcdMain.printArabic("نورتنا!");
    lcdMain.setCursor(0, 1);
    lcdMain.print("Access Granted");

    lcdAdmin.setCursorArabic(0, 0);
    lcdAdmin.printArabic("مسموح");
    lcdAdmin.setCursor(0, 1);
    lcdAdmin.print("Access Granted");

    playHappyMelody();
  }
  else
  {
    lcdMain.setCursorArabic(0, 0);
    lcdMain.printArabic("عذرا! ");
    lcdMain.setCursor(0, 0);
    lcdMain.print("Denied");

    lcdAdmin.setCursorArabic(0, 0);
    lcdAdmin.printArabic("ممنوع,");
    lcdAdmin.setCursor(0, 0);
    lcdAdmin.print("Denied");

    lcdAdmin.setCursor(0, 1);
    lcdMain.setCursor(0, 1);

    if (accessStatus == "inactive")
    {
      lcdMain.print("Account Inactive");
      lcdAdmin.print("Account Inactive");
    }
    else
    {
      lcdMain.print("Card Not Found");
      lcdAdmin.print("UID: " + scannedUID);
    }

    playAngryMelody();
  }

  // Keep answering web clients while the feedback delay runs
  unsigned long waitUntil = millis() + 2000;
  while (millis() < waitUntil)
  {
    server.handleClient();
    delay(10);
  }

  mfrc522.PICC_HaltA();

  lcdMain.clear();
  lcdAdmin.clear();
}
