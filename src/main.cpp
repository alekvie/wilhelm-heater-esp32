#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <NimBLEDevice.h>

#if __has_include("config.h")
#include "config.h"
#endif

#ifndef DEFAULT_WIFI_SSID
#define DEFAULT_WIFI_SSID ""
#endif
#ifndef DEFAULT_WIFI_PASSWORD
#define DEFAULT_WIFI_PASSWORD ""
#endif
#ifndef DEFAULT_MQTT_HOST
#define DEFAULT_MQTT_HOST ""
#endif
#ifndef DEFAULT_MQTT_PORT
#define DEFAULT_MQTT_PORT 1883
#endif
#ifndef DEFAULT_MQTT_USERNAME
#define DEFAULT_MQTT_USERNAME ""
#endif
#ifndef DEFAULT_MQTT_PASSWORD
#define DEFAULT_MQTT_PASSWORD ""
#endif
#ifndef DEFAULT_HEATER_NAME
#define DEFAULT_HEATER_NAME "WilhelmHeater1"
#endif
#ifndef DEFAULT_HEATER_ADDRESS
#define DEFAULT_HEATER_ADDRESS ""
#endif
#ifndef DEFAULT_HEATER_PASSWORD
#define DEFAULT_HEATER_PASSWORD ""
#endif
#ifndef DEFAULT_DEVICE_ID
#define DEFAULT_DEVICE_ID "wilhelm_terrasse1"
#endif
#ifndef DEFAULT_DEVICE_NAME
#define DEFAULT_DEVICE_NAME "Wilhelm Terrasse1"
#endif
#ifndef DEFAULT_WEB_USERNAME
#define DEFAULT_WEB_USERNAME "admin"
#endif
#ifndef DEFAULT_WEB_PASSWORD
#define DEFAULT_WEB_PASSWORD "wilhelm123"
#endif
#ifndef DEFAULT_SETUP_AP_PASSWORD
#define DEFAULT_SETUP_AP_PASSWORD "wilhelm123"
#endif
#ifndef DEFAULT_KEEP_BLUETOOTH_WHEN_OFF
#define DEFAULT_KEEP_BLUETOOTH_WHEN_OFF true
#endif
#ifndef SETUP_BUTTON_PIN
#define SETUP_BUTTON_PIN 0
#endif
#ifndef SETUP_BUTTON_HOLD_MS
#define SETUP_BUTTON_HOLD_MS 3000
#endif
#ifndef RESET_CONFIG_ON_BOOT
#define RESET_CONFIG_ON_BOOT false
#endif

// SunKare / Wilhelm UUIDs
static const char *UUID_CHANNEL_VALUE = "00008e02-a37d-e411-bedb-50ed7800a5a5";
static const char *UUID_CONFIG        = "00008d11-a37d-e411-bedb-50ed7800a5a5";
static const char *UUID_ACCESS_STATUS = "00009f01-a37d-e411-bedb-50ed7800a5a5";
static const char *UUID_ADMIN_PASS    = "00009f04-a37d-e411-bedb-50ed7800a5a5";

struct AppConfig {
  bool configured = false;

  String wifiSsid = DEFAULT_WIFI_SSID;
  String wifiPass = DEFAULT_WIFI_PASSWORD;

  String mqttHost = DEFAULT_MQTT_HOST;
  uint16_t mqttPort = DEFAULT_MQTT_PORT;
  String mqttUser = DEFAULT_MQTT_USERNAME;
  String mqttPass = DEFAULT_MQTT_PASSWORD;

  String heaterName = DEFAULT_HEATER_NAME;
  String heaterAddress = DEFAULT_HEATER_ADDRESS;
  String heaterPassword = DEFAULT_HEATER_PASSWORD;

  String deviceId = DEFAULT_DEVICE_ID;
  String deviceName = DEFAULT_DEVICE_NAME;

  String webUser = DEFAULT_WEB_USERNAME;
  String webPass = DEFAULT_WEB_PASSWORD;

  bool keepBluetoothWhenOff = DEFAULT_KEEP_BLUETOOTH_WHEN_OFF;
  uint8_t lastNonZeroPercent = 25;
};

struct HeaterState {
  bool valid = false;
  bool bleConnected = false;
  bool unlocked = false;
  uint8_t percent = 0;
  bool power = false;
  bool indicatorLed = false;
  int rssi = 0;
  String lastError = "";
};

AppConfig cfg;
HeaterState heater;

Preferences prefs;
WebServer server(80);
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

NimBLEClient *bleClient = nullptr;
NimBLERemoteCharacteristic *chAccess = nullptr;
NimBLERemoteCharacteristic *chAdmin = nullptr;
NimBLERemoteCharacteristic *chValue = nullptr;
NimBLERemoteCharacteristic *chConfig = nullptr;

unsigned long lastBleAttempt = 0;
unsigned long lastMqttAttempt = 0;
unsigned long lastWifiRetry = 0;
unsigned long lastStatePublish = 0;
unsigned long lastStateRead = 0;
unsigned long lastHeaterStateMs = 0;
bool setupMode = false;

uint8_t bleFailCount = 0;
bool forceBleConnectAttempt = false;

bool pendingPercentCommand = false;
uint8_t pendingPercent = 0;

bool pendingIndicatorCommand = false;
bool pendingIndicatorValue = false;

String serialLine;
unsigned long lastSerialStatusMs = 0;


// Forward declarations
bool ensureBleConnected();
void disconnectBle();
void requestBleReconnect();
void queuePercentCommand(uint8_t percent);
void queueIndicatorCommand(bool enabled);
void processPendingCommands();
bool writePercent(uint8_t percent);
bool setIndicatorLed(bool enabled);
bool connectWifi();
bool connectMqtt();
bool setupButtonHeld(uint32_t holdMs);
void publishAvailability();
void publishState();
void publishDiscovery();

void printSerialHelp();
void printSerialStatus();
void handleSerialCommand(String line);
void serialConsoleTick();


String baseTopic() {
  return "wilhelm/" + cfg.deviceId;
}

String availabilityTopic() {
  return baseTopic() + "/availability";
}

String htmlEscape(const String &s) {
  String out;
  out.reserve(s.length());
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

String boolStr(bool v) {
  return v ? "true" : "false";
}

String urlEncode(const String &s) {
  String out;
  const char *hex = "0123456789ABCDEF";

  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = uint8_t(s[i]);

    if ((c >= 'a' && c <= 'z') ||
        (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out += char(c);
    } else if (c == ' ') {
      out += '+';
    } else {
      out += '%';
      out += hex[(c >> 4) & 0x0F];
      out += hex[c & 0x0F];
    }
  }

  return out;
}

bool hasAdminAccess(const std::string &status) {
  if (status.empty()) return false;
  return (uint8_t(status[0]) & 0x20) != 0;
}

void loadConfig() {
  prefs.begin("wilhelm", true);

  cfg.configured = prefs.getBool("configured", false);

  cfg.wifiSsid = prefs.getString("wifi_ssid", DEFAULT_WIFI_SSID);
  cfg.wifiPass = prefs.getString("wifi_pass", DEFAULT_WIFI_PASSWORD);

  cfg.mqttHost = prefs.getString("mqtt_host", DEFAULT_MQTT_HOST);
  cfg.mqttPort = prefs.getUShort("mqtt_port", DEFAULT_MQTT_PORT);
  cfg.mqttUser = prefs.getString("mqtt_user", DEFAULT_MQTT_USERNAME);
  cfg.mqttPass = prefs.getString("mqtt_pass", DEFAULT_MQTT_PASSWORD);

  cfg.heaterName = prefs.getString("heater_name", DEFAULT_HEATER_NAME);
  cfg.heaterAddress = prefs.getString("heater_addr", DEFAULT_HEATER_ADDRESS);
  cfg.heaterPassword = prefs.getString("heater_pass", DEFAULT_HEATER_PASSWORD);

  cfg.deviceId = prefs.getString("device_id", DEFAULT_DEVICE_ID);
  cfg.deviceName = prefs.getString("device_name", DEFAULT_DEVICE_NAME);

  cfg.webUser = prefs.getString("web_user", DEFAULT_WEB_USERNAME);
  cfg.webPass = prefs.getString("web_pass", DEFAULT_WEB_PASSWORD);

  cfg.keepBluetoothWhenOff = prefs.getBool("keep_ble_off", DEFAULT_KEEP_BLUETOOTH_WHEN_OFF);
  cfg.lastNonZeroPercent = prefs.getUChar("last_pct", 25);

  prefs.end();

  if (cfg.deviceId.length() == 0) cfg.deviceId = DEFAULT_DEVICE_ID;
  if (cfg.deviceName.length() == 0) cfg.deviceName = DEFAULT_DEVICE_NAME;
  if (cfg.heaterName.length() == 0 && cfg.heaterAddress.length() == 0) cfg.heaterName = DEFAULT_HEATER_NAME;
}

void saveConfig() {
  prefs.begin("wilhelm", false);

  prefs.putBool("configured", cfg.configured);

  prefs.putString("wifi_ssid", cfg.wifiSsid);
  prefs.putString("wifi_pass", cfg.wifiPass);

  prefs.putString("mqtt_host", cfg.mqttHost);
  prefs.putUShort("mqtt_port", cfg.mqttPort);
  prefs.putString("mqtt_user", cfg.mqttUser);
  prefs.putString("mqtt_pass", cfg.mqttPass);

  prefs.putString("heater_name", cfg.heaterName);
  prefs.putString("heater_addr", cfg.heaterAddress);
  prefs.putString("heater_pass", cfg.heaterPassword);

  prefs.putString("device_id", cfg.deviceId);
  prefs.putString("device_name", cfg.deviceName);

  prefs.putString("web_user", cfg.webUser);
  prefs.putString("web_pass", cfg.webPass);

  prefs.putBool("keep_ble_off", cfg.keepBluetoothWhenOff);
  prefs.putUChar("last_pct", cfg.lastNonZeroPercent);

  prefs.end();
}

void saveLastPercent(uint8_t percent) {
  if (percent == 0) return;
  cfg.lastNonZeroPercent = percent;
  prefs.begin("wilhelm", false);
  prefs.putUChar("last_pct", cfg.lastNonZeroPercent);
  prefs.end();
}

void clearConfigAndRestart() {
  prefs.begin("wilhelm", false);
  prefs.clear();
  prefs.end();
  delay(500);
  ESP.restart();
}

bool requireAuth() {
  // First-time setup portal is protected by the setup AP WPA2 password.
  // After config is saved, HTTP Basic Auth is always required, including recovery AP mode.
  if (setupMode && !cfg.configured) return true;

  if (cfg.webUser.length() == 0) return true;

  if (!server.authenticate(cfg.webUser.c_str(), cfg.webPass.c_str())) {
    server.requestAuthentication();
    return false;
  }
  return true;
}

String formValue(const String &name, const String &fallback = "") {
  if (server.hasArg(name)) return server.arg(name);
  return fallback;
}

String pageHeader(const String &title) {
  String s;
  s += F("<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>");
  s += F("<title>");
  s += htmlEscape(title);
  s += F("</title><style>");
  s += F("body{font-family:-apple-system,BlinkMacSystemFont,Segoe UI,Roboto,sans-serif;margin:24px;max-width:760px}");
  s += F("label{display:block;margin-top:12px;font-weight:600}");
  s += F("input,button,select{font-size:16px;padding:8px;margin:4px 0;box-sizing:border-box}");
  s += F("input[type=text],input[type=password],input[type=number],select{width:100%;display:block}");
  s += F("input[type=radio],input[type=checkbox]{width:auto;display:inline-block;margin-right:6px}.choice{font-weight:400;margin-top:6px}");
  s += F(".row{margin:12px 0}.field{margin:10px 0}.hint{color:#555;font-size:14px}.cards{display:flex;gap:8px;flex-wrap:wrap}.btn{display:inline-block;padding:10px 14px;background:#eee;border:1px solid #aaa;border-radius:6px;text-decoration:none;color:#000}");
  s += F(".danger{background:#fee}.ok{color:#075}.bad{color:#900}code{background:#eee;padding:2px 4px}");
  s += F("</style></head><body>");
  s += F("<h1>");
  s += htmlEscape(title);
  s += F("</h1>");
  return s;
}

String pageFooter() {
  return F("</body></html>");
}

void handleRoot() {
  if (!requireAuth()) return;

  if (cfg.configured && !setupMode && !heater.bleConnected) {
    requestBleReconnect();
  }

  bool wifiConnected = WiFi.status() == WL_CONNECTED;
  bool mqttConnected = mqtt.connected();
  long stateAge = (heater.valid && lastHeaterStateMs > 0) ? long((millis() - lastHeaterStateMs) / 1000) : -1;

  String s = pageHeader("Wilhelm Heater");

  s += F("<h2>Status</h2>");
  s += F("<table border='1' cellpadding='6' cellspacing='0'>");

  s += F("<tr><td>Wi-Fi</td><td>");
  if (wifiConnected) {
    s += F("<span class='ok'>connected</span> ");
    s += htmlEscape(WiFi.localIP().toString());
    s += F(" RSSI ");
    s += String(WiFi.RSSI());
    s += F(" dBm");
  } else {
    s += F("<span class='bad'>disconnected</span>");
  }
  s += F("</td></tr>");

  s += F("<tr><td>MQTT</td><td>");
  s += mqttConnected ? F("<span class='ok'>connected</span>") : F("<span class='bad'>disconnected</span>");
  if (cfg.mqttHost.length()) {
    s += F(" ");
    s += htmlEscape(cfg.mqttHost);
    s += F(":");
    s += String(cfg.mqttPort);
  }
  s += F("</td></tr>");

  s += F("<tr><td>BLE</td><td>");
  if (heater.bleConnected) {
    s += F("<span class='ok'>connected</span>");
  } else {
    s += F("<span class='bad'>disconnected</span>");
    if (cfg.configured && !setupMode) {
      s += F(" - reconnect requested");
    }
  }
  s += F(" failures: ");
  s += String(bleFailCount);
  s += F("</td></tr>");

  s += F("<tr><td>Heater</td><td>");
  s += F("Power <b>");
  s += heater.power ? "ON" : "OFF";
  s += F("</b>, Percent <b>");
  s += String(heater.percent);
  s += F("%</b>, Indicator LED <b>");
  s += heater.indicatorLed ? "ON" : "OFF";
  s += F("</b></td></tr>");

  s += F("<tr><td>Last state age</td><td>");
  if (stateAge >= 0) {
    s += String(stateAge);
    s += F(" s");
  } else {
    s += F("unknown");
  }
  s += F("</td></tr>");

  if (pendingPercentCommand || pendingIndicatorCommand) {
    s += F("<tr><td>Pending</td><td>");
    if (pendingPercentCommand) {
      s += F("percent=");
      s += String(pendingPercent);
      s += F("% ");
    }
    if (pendingIndicatorCommand) {
      s += F("indicator_led=");
      s += pendingIndicatorValue ? "on" : "off";
    }
    s += F("</td></tr>");
  }

  s += F("</table>");

  if (heater.lastError.length()) {
    s += F("<p class='bad'>Last error: ");
    s += htmlEscape(heater.lastError);
    s += F("</p>");
  }

  s += F("<h2>Control</h2>");
  s += F("<div class='cards'>");
  s += F("<a class='btn' href='/off'>Off</a>");
  s += F("<a class='btn' href='/set?percent=10'>10%</a>");
  s += F("<a class='btn' href='/set?percent=25'>25%</a>");
  s += F("<a class='btn' href='/set?percent=50'>50%</a>");
  s += F("<a class='btn' href='/set?percent=75'>75%</a>");
  s += F("<a class='btn' href='/set?percent=100'>100%</a>");
  s += F("</div>");

  s += F("<form action='/set' method='get'><div class='row'>");
  s += F("<label>Percent</label>");
  s += F("<input type='range' min='0' max='100' name='percent' value='");
  s += String(heater.percent);
  s += F("' oninput='pct.value=this.value'><output id='pct'>");
  s += String(heater.percent);
  s += F("</output>%<br><button type='submit'>Set</button></div></form>");

  s += F("<h2>Maintenance</h2><div class='cards'>");
  s += F("<a class='btn' href='/indicator?value=on'>Indicator LED on</a>");
  s += F("<a class='btn' href='/indicator?value=off'>Indicator LED off</a>");
  s += F("<a class='btn' href='/reconnect'>Reconnect BLE</a>");
  s += F("<a class='btn' href='/settings'>Settings</a>");
  s += F("</div>");

  s += pageFooter();
  server.send(200, "text/html", s);
}

void handleSettings() {
  if (!requireAuth()) return;

  String s = pageHeader("Settings");
  s += F("<form action='/save' method='post'>");

  s += F("<h2>Wi-Fi</h2>");
  s += F("<p><a class='btn' href='/wifi_scan'>Scan Wi-Fi networks</a></p>");
  s += F("<label>SSID</label><input name='wifi_ssid' value='"); s += htmlEscape(cfg.wifiSsid); s += F("'>");
  s += F("<label>Password</label><input type='password' name='wifi_pass' placeholder='Leave blank to keep saved password'>");

  s += F("<h2>MQTT</h2>");
  s += F("<p><a class='btn' href='/mqtt_test'>Test saved MQTT settings</a></p>");
  s += F("<p class='hint'>Save and restart first if you changed MQTT settings on this page.</p>");
  s += F("<label>Host</label><input name='mqtt_host' value='"); s += htmlEscape(cfg.mqttHost); s += F("'>");
  s += F("<label>Port</label><input type='number' name='mqtt_port' value='"); s += String(cfg.mqttPort); s += F("'>");
  s += F("<label>Username</label><input name='mqtt_user' value='"); s += htmlEscape(cfg.mqttUser); s += F("'>");
  s += F("<label>Password</label><input type='password' name='mqtt_pass' placeholder='Leave blank to keep saved password'>");

  s += F("<h2>Heater</h2>");
  s += F("<p><a href='/scan'>Scan BLE heaters</a></p>");
  s += F("<label>BLE address</label><input name='heater_addr' value='"); s += htmlEscape(cfg.heaterAddress); s += F("'>");
  s += F("<label>BLE name</label><input name='heater_name' value='"); s += htmlEscape(cfg.heaterName); s += F("'>");
  s += F("<label>Heater password</label><input type='password' name='heater_pass' placeholder='Leave blank to keep saved password'>");
  s += F("<h3>Bluetooth when heating is off</h3>");
  s += F("<p class='hint'>Enable means the heater can still be turned on later over BLE after heating is off.</p>");
  s += F("<label class='choice'><input type='radio' name='keep_ble_off' value='enable' ");
  if (cfg.keepBluetoothWhenOff) s += F("checked");
  s += F("> Enable</label>");
  s += F("<label class='choice'><input type='radio' name='keep_ble_off' value='disable' ");
  if (!cfg.keepBluetoothWhenOff) s += F("checked");
  s += F("> Disable</label>");

  s += F("<h2>Home Assistant</h2>");
  s += F("<label>Device ID</label><input name='device_id' value='"); s += htmlEscape(cfg.deviceId); s += F("'>");
  s += F("<label>Device name</label><input name='device_name' value='"); s += htmlEscape(cfg.deviceName); s += F("'>");

  s += F("<h2>Web login and recovery AP</h2>");
  s += F("<p class='hint'>First-time setup AP password is <code>");
  s += htmlEscape(String(DEFAULT_SETUP_AP_PASSWORD));
  s += F("</code>. After you save a web password, future recovery AP mode uses that web password as its WPA2 password. Minimum 8 characters.</p>");
  s += F("<label>Username</label><input name='web_user' value='"); s += htmlEscape(cfg.webUser); s += F("'>");
  s += F("<label>Password</label><input type='password' name='web_pass' placeholder='Leave blank to keep saved password; minimum 8 characters'>");
  s += F("<p class='hint'>After setup, recovery AP is only started by holding the BOOT/setup button during reset. It does not start automatically just because Wi-Fi is down.</p>");

  s += F("<p><button type='submit'>Save and restart</button></p>");
  s += F("</form>");

  s += F("<hr><form action='/reset_config' method='post'><button class='danger' type='submit'>Reset config and restart</button></form>");

  s += pageFooter();
  server.send(200, "text/html", s);
}

void handleSave() {
  if (!requireAuth()) return;

  cfg.wifiSsid = formValue("wifi_ssid", cfg.wifiSsid);

  String newWifiPass = formValue("wifi_pass", "");
  if (newWifiPass.length() > 0) cfg.wifiPass = newWifiPass;

  cfg.mqttHost = formValue("mqtt_host", cfg.mqttHost);
  cfg.mqttPort = uint16_t(formValue("mqtt_port", String(cfg.mqttPort)).toInt());
  if (cfg.mqttPort == 0) cfg.mqttPort = 1883;
  cfg.mqttUser = formValue("mqtt_user", cfg.mqttUser);

  String newMqttPass = formValue("mqtt_pass", "");
  if (newMqttPass.length() > 0) cfg.mqttPass = newMqttPass;

  cfg.heaterAddress = formValue("heater_addr", cfg.heaterAddress);
  cfg.heaterName = formValue("heater_name", cfg.heaterName);

  String newHeaterPass = formValue("heater_pass", "");
  if (newHeaterPass.length() > 0) cfg.heaterPassword = newHeaterPass;

  String keepBle = formValue("keep_ble_off", cfg.keepBluetoothWhenOff ? "enable" : "disable");
  cfg.keepBluetoothWhenOff = (keepBle == "enable" || keepBle == "1" || keepBle == "true");

  cfg.deviceId = formValue("device_id", cfg.deviceId);
  cfg.deviceName = formValue("device_name", cfg.deviceName);

  cfg.webUser = formValue("web_user", cfg.webUser);

  String newWebPass = formValue("web_pass", "");
  if (newWebPass.length() > 0) {
    if (newWebPass.length() < 8) {
      server.send(400, "text/html", pageHeader("Invalid web password") +
        "<p class='bad'>Web password must be at least 8 characters because it is also used as the recovery AP WPA2 password.</p><p><a href='/settings'>Back</a></p>" +
        pageFooter());
      return;
    }
    cfg.webPass = newWebPass;
  }

  if (cfg.webPass.length() < 8) {
    cfg.webPass = DEFAULT_SETUP_AP_PASSWORD;
  }

  cfg.configured = true;
  saveConfig();

  server.send(200, "text/html", pageHeader("Saved") + "<p>Saved. Restarting...</p>" + pageFooter());
  delay(700);
  ESP.restart();
}


void handleWifiScan() {
  if (!requireAuth()) return;

  String s = pageHeader("Wi-Fi scan");
  s += F("<p>Scanning for Wi-Fi networks...</p>");
  server.sendContent(s);

  WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks(false, true);

  s = F("<table border='1' cellpadding='6' cellspacing='0'><tr><th>SSID</th><th>RSSI</th><th>Security</th><th>Use</th></tr>");

  if (n <= 0) {
    s += F("<tr><td colspan='4'>No networks found</td></tr>");
  } else {
    for (int i = 0; i < n; i++) {
      String ssid = WiFi.SSID(i);
      int32_t rssi = WiFi.RSSI(i);
      wifi_auth_mode_t enc = WiFi.encryptionType(i);
      bool open = enc == WIFI_AUTH_OPEN;

      s += F("<tr><td>");
      s += htmlEscape(ssid);
      s += F("</td><td>");
      s += String(rssi);
      s += F(" dBm</td><td>");
      s += open ? "open" : "secured";
      s += F("</td><td><a href='/use_wifi?ssid=");
      s += urlEncode(ssid);
      s += F("'>Use</a></td></tr>");
    }
  }

  s += F("</table><p><a href='/settings'>Back to settings</a></p>");
  s += pageFooter();

  server.sendContent(s);
  server.client().stop();

  WiFi.scanDelete();
}

void handleUseWifi() {
  if (!requireAuth()) return;

  if (server.hasArg("ssid")) {
    cfg.wifiSsid = server.arg("ssid");
    saveConfig();
  }

  server.sendHeader("Location", "/settings");
  server.send(302, "text/plain", "");
}

void handleMqttTest() {
  if (!requireAuth()) return;

  String s = pageHeader("MQTT test");

  if (cfg.mqttHost.length() == 0) {
    s += F("<p class='bad'>MQTT host is empty.</p>");
    s += F("<p><a href='/settings'>Back to settings</a></p>");
    s += pageFooter();
    server.send(200, "text/html", s);
    return;
  }

  if (WiFi.status() != WL_CONNECTED && cfg.wifiSsid.length() > 0) {
    s += F("<p>Wi-Fi is not connected. Trying to connect...</p>");
    server.sendContent(s);
    connectWifi();
    s = "";
  }

  if (WiFi.status() != WL_CONNECTED) {
    s += F("<p class='bad'>Wi-Fi is not connected, so MQTT cannot be tested.</p>");
    s += F("<p>Current Wi-Fi SSID: <code>");
    s += htmlEscape(cfg.wifiSsid);
    s += F("</code></p>");
    s += F("<p><a href='/settings'>Back to settings</a></p>");
    s += pageFooter();
    server.sendContent(s);
    server.client().stop();
    return;
  }

  if (mqtt.connected()) {
    mqtt.disconnect();
    delay(100);
  }

  bool ok = connectMqtt();

  if (ok && mqtt.connected()) {
    String topic = baseTopic() + "/test";
    String payload = "mqtt test ok";
    mqtt.publish(topic.c_str(), payload.c_str(), false);

    s += F("<p class='ok'>MQTT connection OK.</p>");
    s += F("<p>Published test message to <code>");
    s += htmlEscape(topic);
    s += F("</code>.</p>");
  } else {
    s += F("<p class='bad'>MQTT connection failed.</p>");
    s += F("<p>PubSubClient state: <code>");
    s += String(mqtt.state());
    s += F("</code></p>");
  }

  s += F("<p><a href='/settings'>Back to settings</a></p>");
  s += pageFooter();
  server.sendContent(s);
  server.client().stop();
}

void handleScan() {
  if (!requireAuth()) return;

  String s = pageHeader("BLE scan");
  s += F("<p>Scanning for 5 seconds...</p>");
  server.sendContent(s);

  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  NimBLEScanResults results = scan->start(5, false);

  s = F("<table border='1' cellpadding='6' cellspacing='0'><tr><th>Name</th><th>Address</th><th>Use</th></tr>");
  for (int i = 0; i < results.getCount(); i++) {
    NimBLEAdvertisedDevice d = results.getDevice(i);
    String name = d.haveName() ? String(d.getName().c_str()) : "";
    String addr = String(d.getAddress().toString().c_str());

    if (name.length() == 0 && addr.length() == 0) continue;

    s += F("<tr><td>");
    s += htmlEscape(name);
    s += F("</td><td><code>");
    s += htmlEscape(addr);
    s += F("</code></td><td><a href='/use_scanned?addr=");
    s += htmlEscape(addr);
    s += F("&name=");
    s += htmlEscape(name);
    s += F("'>Use</a></td></tr>");
  }
  s += F("</table><p><a href='/settings'>Back to settings</a></p>");
  s += pageFooter();
  server.sendContent(s);
  server.client().stop();

  scan->clearResults();
}

void handleUseScanned() {
  if (!requireAuth()) return;

  if (server.hasArg("addr")) cfg.heaterAddress = server.arg("addr");
  if (server.hasArg("name")) cfg.heaterName = server.arg("name");
  saveConfig();

  server.sendHeader("Location", "/settings");
  server.send(302, "text/plain", "");
}

void handleSetPercent() {
  if (!requireAuth()) return;

  int p = server.arg("percent").toInt();
  p = constrain(p, 0, 100);

  queuePercentCommand((uint8_t)p);
  bool queued = pendingPercentCommand;

  if (server.method() == HTTP_GET) {
    server.sendHeader("Location", "/");
    server.send(302, "text/plain", "");
  } else {
    JsonDocument doc;
    doc["ok"] = true;
    doc["queued"] = queued;
    doc["percent"] = p;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
  }
}

void handleOff() {
  if (!requireAuth()) return;
  queuePercentCommand(0);
  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleIndicator() {
  if (!requireAuth()) return;

  String v = server.arg("value");
  queueIndicatorCommand(v == "on" || v == "ON" || v == "1" || v == "true");

  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleReconnect() {
  if (!requireAuth()) return;

  disconnectBle();
  requestBleReconnect();
  ensureBleConnected();

  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleResetConfig() {
  if (!requireAuth()) return;
  server.send(200, "text/html", pageHeader("Reset") + "<p>Config cleared. Restarting...</p>" + pageFooter());
  clearConfigAndRestart();
}

void handleApiStatus() {
  if (!requireAuth()) return;

  JsonDocument doc;
  doc["percent"] = heater.percent;
  doc["power"] = heater.power ? "ON" : "OFF";
  doc["ble_connected"] = heater.bleConnected;
  doc["indicator_led"] = heater.indicatorLed;
  doc["wifi_connected"] = WiFi.status() == WL_CONNECTED;
  doc["wifi_rssi"] = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  doc["mqtt_connected"] = mqtt.connected();
  doc["ble_fail_count"] = bleFailCount;
  doc["state_age_sec"] = (heater.valid && lastHeaterStateMs > 0) ? long((millis() - lastHeaterStateMs) / 1000) : -1;
  doc["pending_percent"] = pendingPercentCommand;
  doc["pending_indicator"] = pendingIndicatorCommand;
  doc["last_error"] = heater.lastError;

  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void setupWeb() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/settings", HTTP_GET, handleSettings);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/wifi_scan", HTTP_GET, handleWifiScan);
  server.on("/use_wifi", HTTP_GET, handleUseWifi);
  server.on("/mqtt_test", HTTP_GET, handleMqttTest);
  server.on("/scan", HTTP_GET, handleScan);
  server.on("/use_scanned", HTTP_GET, handleUseScanned);
  server.on("/set", HTTP_GET, handleSetPercent);
  server.on("/set", HTTP_POST, handleSetPercent);
  server.on("/off", HTTP_GET, handleOff);
  server.on("/indicator", HTTP_GET, handleIndicator);
  server.on("/reconnect", HTTP_GET, handleReconnect);
  server.on("/reset_config", HTTP_POST, handleResetConfig);
  server.on("/api/status", HTTP_GET, handleApiStatus);
  server.begin();
}

bool setupButtonHeld(uint32_t holdMs) {
  pinMode(SETUP_BUTTON_PIN, INPUT_PULLUP);

  if (digitalRead(SETUP_BUTTON_PIN) != LOW) {
    return false;
  }

  Serial.printf("Setup button held. Keep holding for %.1f seconds to start recovery portal...\n", holdMs / 1000.0);

  unsigned long start = millis();
  while (millis() - start < holdMs) {
    if (digitalRead(SETUP_BUTTON_PIN) != LOW) {
      Serial.println("Setup button released, normal boot.");
      return false;
    }
    delay(50);
  }

  Serial.println("Setup button confirmed.");
  return true;
}

bool connectWifi() {
  if (cfg.wifiSsid.length() == 0) return false;

  Serial.printf("Connecting Wi-Fi SSID: %s\n", cfg.wifiSsid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("Wi-Fi connected: %s\n", WiFi.localIP().toString().c_str());
    return true;
  }

  Serial.println("Wi-Fi failed");
  return false;
}

void startSetupAp() {
  setupMode = true;

  uint32_t chip = (uint32_t)ESP.getEfuseMac();
  String ssid = "WilhelmSetup-" + String(chip, HEX);

  // AP+STA allows the setup portal to scan Wi-Fi networks while hosting the portal.
  WiFi.mode(WIFI_AP_STA);

  String apPassword = cfg.configured ? cfg.webPass : String(DEFAULT_SETUP_AP_PASSWORD);
  if (apPassword.length() < 8) {
    apPassword = DEFAULT_SETUP_AP_PASSWORD;
  }

  WiFi.softAP(ssid.c_str(), apPassword.c_str());

  Serial.println(cfg.configured ? "Protected recovery AP started" : "Protected first-time setup AP started");
  Serial.printf("SSID: %s\n", ssid.c_str());
  Serial.printf("AP password: %s\n", apPassword.c_str());
  Serial.printf("URL: http://%s\n", WiFi.softAPIP().toString().c_str());

  if (!cfg.configured) {
    Serial.println("First-time setup uses WPA2 AP password only. Set web login in Settings.");
  } else {
    Serial.println("Recovery portal also requires web login.");
  }
}

std::string readChar(NimBLERemoteCharacteristic *ch) {
  if (!ch) return std::string();
  return ch->readValue();
}

bool writeChar(NimBLERemoteCharacteristic *ch, const uint8_t *data, size_t len, bool response = true) {
  if (!ch) return false;
  return ch->writeValue(data, len, response);
}

bool discoverBleCharacteristics() {
  if (!bleClient || !bleClient->isConnected()) return false;

  chAccess = nullptr;
  chAdmin = nullptr;
  chValue = nullptr;
  chConfig = nullptr;

  chAccess = bleClient->getService(NimBLEUUID("00009f00-a37d-e411-bedb-50ed7800a5a5")) ?
             bleClient->getService(NimBLEUUID("00009f00-a37d-e411-bedb-50ed7800a5a5"))->getCharacteristic(NimBLEUUID(UUID_ACCESS_STATUS)) : nullptr;

  chAdmin = bleClient->getService(NimBLEUUID("00009f00-a37d-e411-bedb-50ed7800a5a5")) ?
            bleClient->getService(NimBLEUUID("00009f00-a37d-e411-bedb-50ed7800a5a5"))->getCharacteristic(NimBLEUUID(UUID_ADMIN_PASS)) : nullptr;

  chValue = bleClient->getService(NimBLEUUID("00008e00-a37d-e411-bedb-50ed7800a5a5")) ?
            bleClient->getService(NimBLEUUID("00008e00-a37d-e411-bedb-50ed7800a5a5"))->getCharacteristic(NimBLEUUID(UUID_CHANNEL_VALUE)) : nullptr;

  chConfig = bleClient->getService(NimBLEUUID("00008d10-a37d-e411-bedb-50ed7800a5a5")) ?
             bleClient->getService(NimBLEUUID("00008d10-a37d-e411-bedb-50ed7800a5a5"))->getCharacteristic(NimBLEUUID(UUID_CONFIG)) : nullptr;

  if (!chAccess || !chAdmin || !chValue || !chConfig) {
    heater.lastError = "Missing one or more GATT characteristics";
    Serial.println(heater.lastError);
    return false;
  }

  return true;
}

bool connectBleByAddress() {
  if (cfg.heaterAddress.length() == 0) return false;

  NimBLEAddress address(cfg.heaterAddress.c_str());
  bleClient = NimBLEDevice::createClient();
  bleClient->setConnectTimeout(8);

  Serial.printf("Connecting BLE address: %s\n", cfg.heaterAddress.c_str());
  bool ok = bleClient->connect(address);
  if (!ok) {
    NimBLEDevice::deleteClient(bleClient);
    bleClient = nullptr;
    heater.lastError = "BLE connect by address failed";
    return false;
  }

  return true;
}

bool connectBleByName() {
  if (cfg.heaterName.length() == 0) return false;

  Serial.printf("Scanning for BLE name: %s\n", cfg.heaterName.c_str());
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  NimBLEScanResults results = scan->start(5, false);

  bool found = false;
  NimBLEAdvertisedDevice foundDevice;

  for (int i = 0; i < results.getCount(); i++) {
    NimBLEAdvertisedDevice d = results.getDevice(i);
    if (d.haveName() && cfg.heaterName == String(d.getName().c_str())) {
      foundDevice = d;
      found = true;
      break;
    }
  }

  if (!found) {
    scan->clearResults();
    heater.lastError = "BLE device name not found";
    return false;
  }

  cfg.heaterAddress = String(foundDevice.getAddress().toString().c_str());
  saveConfig();

  bleClient = NimBLEDevice::createClient();
  bleClient->setConnectTimeout(8);

  Serial.printf("Connecting BLE scanned address: %s\n", cfg.heaterAddress.c_str());
  bool ok = bleClient->connect(&foundDevice);
  scan->clearResults();

  if (!ok) {
    NimBLEDevice::deleteClient(bleClient);
    bleClient = nullptr;
    heater.lastError = "BLE connect by name failed";
    return false;
  }

  return true;
}

bool unlockAdmin() {
  if (!chAccess || !chAdmin) return false;

  std::string status = readChar(chAccess);
  if (hasAdminAccess(status)) {
    heater.unlocked = true;
    return true;
  }

  if (cfg.heaterPassword.length() == 0) {
    heater.lastError = "Heater password missing";
    return false;
  }

  std::string payload;
  payload.push_back(char(0x00));
  payload += cfg.heaterPassword.c_str();

  bool ok = chAdmin->writeValue((uint8_t *)payload.data(), payload.size(), true);
  delay(200);

  status = readChar(chAccess);
  heater.unlocked = hasAdminAccess(status);

  if (!heater.unlocked) {
    heater.lastError = "Admin unlock failed";
  }

  return heater.unlocked;
}

bool readHeaterState() {
  if (!chValue) return false;

  std::string data = readChar(chValue);
  if (data.size() >= 4 && uint8_t(data[0]) == 0x00) {
    heater.percent = uint8_t(data[3]);
    heater.power = heater.percent > 0;
    heater.valid = true;
    lastHeaterStateMs = millis();
    if (heater.percent > 0) saveLastPercent(heater.percent);
    return true;
  }

  heater.lastError = "Unexpected 8e02 state";
  return false;
}

bool readIndicatorLed() {
  if (!chConfig) return false;

  std::string config = readChar(chConfig);
  if (config.size() >= 1) {
    heater.indicatorLed = (uint8_t(config[0]) & 0x80) != 0;
    return true;
  }

  return false;
}

bool ensureKeepBluetoothWhenOff() {
  if (!cfg.keepBluetoothWhenOff) return true;
  if (!chConfig) return false;

  std::string config = readChar(chConfig);
  if (config.size() < 4) return false;

  // 8d11 byte[3] bit 0:
  // 0 = Bluetooth available when heating is off
  // 1 = Bluetooth disabled when heating is off
  if ((uint8_t(config[3]) & 0x01) == 0) return true;

  std::string out = config;
  out[3] = char(uint8_t(out[3]) & 0xFE);

  bool ok = chConfig->writeValue((uint8_t *)out.data(), out.size(), true);
  delay(200);
  return ok;
}

void requestBleReconnect() {
  forceBleConnectAttempt = true;
  lastBleAttempt = 0;
}

void queuePercentCommand(uint8_t percent) {
  pendingPercent = constrain(percent, 0, 100);
  pendingPercentCommand = true;
  requestBleReconnect();
  processPendingCommands();
}

void queueIndicatorCommand(bool enabled) {
  pendingIndicatorValue = enabled;
  pendingIndicatorCommand = true;
  requestBleReconnect();
  processPendingCommands();
}

void processPendingCommands() {
  if (!pendingPercentCommand && !pendingIndicatorCommand) return;
  if (!ensureBleConnected()) return;

  if (pendingIndicatorCommand) {
    bool value = pendingIndicatorValue;
    pendingIndicatorCommand = false;
    if (!setIndicatorLed(value)) {
      pendingIndicatorValue = value;
      pendingIndicatorCommand = true;
      return;
    }
  }

  if (pendingPercentCommand) {
    uint8_t value = pendingPercent;
    pendingPercentCommand = false;
    if (!writePercent(value)) {
      pendingPercent = value;
      pendingPercentCommand = true;
      return;
    }
  }
}

bool ensureBleConnected() {
  if (bleClient && bleClient->isConnected() && heater.unlocked) {
    heater.bleConnected = true;
    return true;
  }

  unsigned long now = millis();
  uint32_t retryInterval = bleFailCount < 10 ? 5000 : 30000;

  if (!forceBleConnectAttempt && now - lastBleAttempt < retryInterval) {
    return false;
  }

  forceBleConnectAttempt = false;
  lastBleAttempt = now;

  disconnectBle();

  heater.lastError = "";

  bool connected = false;
  if (cfg.heaterAddress.length() > 0) {
    connected = connectBleByAddress();
  }
  if (!connected) {
    connected = connectBleByName();
  }

  if (!connected || !bleClient || !bleClient->isConnected()) {
    heater.bleConnected = false;
    bleFailCount++;
    publishState();
    return false;
  }

  heater.bleConnected = true;
  heater.rssi = bleClient->getRssi();

  if (!discoverBleCharacteristics()) {
    bleFailCount++;
    disconnectBle();
    publishState();
    return false;
  }

  if (!unlockAdmin()) {
    bleFailCount++;
    disconnectBle();
    publishState();
    return false;
  }

  ensureKeepBluetoothWhenOff();
  readHeaterState();
  readIndicatorLed();

  bleFailCount = 0;

  publishAvailability();
  publishState();

  Serial.println("BLE connected and unlocked");
  return true;
}

void disconnectBle() {
  heater.bleConnected = false;
  heater.unlocked = false;

  chAccess = nullptr;
  chAdmin = nullptr;
  chValue = nullptr;
  chConfig = nullptr;

  if (bleClient) {
    if (bleClient->isConnected()) {
      bleClient->disconnect();
    }
    NimBLEDevice::deleteClient(bleClient);
    bleClient = nullptr;
  }
}

bool writePercent(uint8_t percent) {
  if (!ensureBleConnected() || !chValue) return false;

  percent = constrain(percent, 0, 100);

  uint8_t payload[4];
  if (percent == 0) {
    payload[0] = 0x00;
    payload[1] = 0x01;
    payload[2] = 0x00;
    payload[3] = 0x00;
  } else {
    payload[0] = 0x00;
    payload[1] = 0x01;
    payload[2] = 0x01;
    payload[3] = percent;
  }

  bool ok = writeChar(chValue, payload, sizeof(payload), true);
  delay(100);
  readHeaterState();
  readIndicatorLed();
  publishState();

  return ok;
}

bool setIndicatorLed(bool enabled) {
  if (!ensureBleConnected() || !chConfig) return false;

  std::string config = readChar(chConfig);
  if (config.size() < 1) return false;

  std::string out = config;
  if (enabled) {
    out[0] = char(uint8_t(out[0]) | 0x80);
  } else {
    out[0] = char(uint8_t(out[0]) & 0x7F);
  }

  bool ok = chConfig->writeValue((uint8_t *)out.data(), out.size(), true);
  delay(100);
  readIndicatorLed();
  publishState();

  return ok;
}

void mqttCallback(char *topic, byte *payload, unsigned int length) {
  String t(topic);
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += char(payload[i]);

  Serial.printf("MQTT %s = %s\n", topic, msg.c_str());

  String base = baseTopic();

  if (t == "homeassistant/status") {
    if (msg == "online") {
      publishDiscovery();
      publishAvailability();
      publishState();
    }
    return;
  }

  if (t == base + "/set/percent") {
    int p = msg.toInt();
    queuePercentCommand((uint8_t)constrain(p, 0, 100));
    return;
  }

  if (t == base + "/set/power") {
    msg.toUpperCase();
    if (msg == "ON") {
      uint8_t p = cfg.lastNonZeroPercent > 0 ? cfg.lastNonZeroPercent : 25;
      queuePercentCommand(p);
    } else if (msg == "OFF") {
      queuePercentCommand(0);
    }
    return;
  }

  if (t == base + "/set/indicator_led") {
    msg.toUpperCase();
    if (msg == "ON" || msg == "1" || msg == "TRUE") queueIndicatorCommand(true);
    if (msg == "OFF" || msg == "0" || msg == "FALSE") queueIndicatorCommand(false);
    return;
  }

  if (t == base + "/cmd/reconnect") {
    disconnectBle();
    requestBleReconnect();
    ensureBleConnected();
    publishState();
    return;
  }
}

bool connectMqtt() {
  if (cfg.mqttHost.length() == 0) return false;
  if (WiFi.status() != WL_CONNECTED) return false;
  if (mqtt.connected()) return true;

  if (millis() - lastMqttAttempt < 5000) return false;
  lastMqttAttempt = millis();

  mqtt.setServer(cfg.mqttHost.c_str(), cfg.mqttPort);
  mqtt.setCallback(mqttCallback);

  String clientId = "wilhelm-" + cfg.deviceId + "-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  String willTopic = availabilityTopic();

  Serial.printf("Connecting MQTT: %s:%u\n", cfg.mqttHost.c_str(), cfg.mqttPort);

  bool ok;
  if (cfg.mqttUser.length() > 0) {
    ok = mqtt.connect(
      clientId.c_str(),
      cfg.mqttUser.c_str(),
      cfg.mqttPass.c_str(),
      willTopic.c_str(),
      0,
      true,
      "offline"
    );
  } else {
    ok = mqtt.connect(
      clientId.c_str(),
      willTopic.c_str(),
      0,
      true,
      "offline"
    );
  }

  if (!ok) {
    Serial.printf("MQTT failed rc=%d\n", mqtt.state());
    return false;
  }

  Serial.println("MQTT connected");

  mqtt.subscribe((baseTopic() + "/set/percent").c_str());
  mqtt.subscribe((baseTopic() + "/set/power").c_str());
  mqtt.subscribe((baseTopic() + "/set/indicator_led").c_str());
  mqtt.subscribe((baseTopic() + "/cmd/reconnect").c_str());
  mqtt.subscribe("homeassistant/status");

  publishDiscovery();
  publishAvailability();
  publishState();

  return true;
}

void publishAvailability() {
  if (!mqtt.connected()) return;

  mqtt.publish(availabilityTopic().c_str(), "online", true);

  // Legacy/status topic for humans and backwards compatibility.
  mqtt.publish((baseTopic() + "/status").c_str(), "online", true);
}

void publishState() {
  if (!mqtt.connected()) return;

  JsonDocument doc;
  doc["percent"] = heater.percent;
  doc["power"] = heater.power ? "ON" : "OFF";
  doc["ble_connected"] = heater.bleConnected;
  doc["indicator_led"] = heater.indicatorLed;
  doc["heater_rssi"] = heater.rssi;
  doc["wifi_connected"] = WiFi.status() == WL_CONNECTED;
  doc["wifi_rssi"] = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  doc["mqtt_connected"] = mqtt.connected();
  doc["ble_fail_count"] = bleFailCount;
  doc["state_age_sec"] = (heater.valid && lastHeaterStateMs > 0) ? long((millis() - lastHeaterStateMs) / 1000) : -1;
  doc["pending_percent"] = pendingPercentCommand;
  doc["pending_indicator"] = pendingIndicatorCommand;
  doc["last_error"] = heater.lastError;
  doc["uptime_sec"] = millis() / 1000;

  String out;
  serializeJson(doc, out);

  mqtt.publish((baseTopic() + "/state").c_str(), out.c_str(), true);
}

void addDevice(JsonDocument &doc) {
  JsonObject device = doc["device"].to<JsonObject>();
  JsonArray ids = device["identifiers"].to<JsonArray>();
  ids.add(cfg.deviceId);
  device["name"] = cfg.deviceName;
  device["manufacturer"] = "Plantasjen / Plantagen";
  device["model"] = "Wilhelm / W310-006-T";
  device["sw_version"] = "wilhelm-heater-esp32 0.1.0";
}

void addAvailability(JsonDocument &doc) {
  doc["availability_topic"] = availabilityTopic();
  doc["payload_available"] = "online";
  doc["payload_not_available"] = "offline";
}

void publishDiscoveryPayload(const String &component, const String &objectId, JsonDocument &doc) {
  if (!mqtt.connected()) return;

  String topic = "homeassistant/" + component + "/" + cfg.deviceId + "/" + objectId + "/config";
  String payload;
  serializeJson(doc, payload);
  mqtt.publish(topic.c_str(), payload.c_str(), true);
}

void publishDiscovery() {
  if (!mqtt.connected()) return;

  String stateTopic = baseTopic() + "/state";

  {
    JsonDocument doc;
    doc["name"] = "Heat level";
    doc["unique_id"] = cfg.deviceId + "_heat_level";
    doc["state_topic"] = stateTopic;
    doc["command_topic"] = baseTopic() + "/set/percent";
    doc["value_template"] = "{{ value_json.percent }}";
    doc["min"] = 0;
    doc["max"] = 100;
    doc["step"] = 1;
    doc["mode"] = "slider";
    doc["unit_of_measurement"] = "%";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("number", "heat_level", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "Power";
    doc["unique_id"] = cfg.deviceId + "_power";
    doc["state_topic"] = stateTopic;
    doc["command_topic"] = baseTopic() + "/set/power";
    doc["value_template"] = "{{ value_json.power }}";
    doc["payload_on"] = "ON";
    doc["payload_off"] = "OFF";
    doc["state_on"] = "ON";
    doc["state_off"] = "OFF";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("switch", "power", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "Indicator LED";
    doc["unique_id"] = cfg.deviceId + "_indicator_led";
    doc["state_topic"] = stateTopic;
    doc["command_topic"] = baseTopic() + "/set/indicator_led";
    doc["value_template"] = "{{ 'ON' if value_json.indicator_led else 'OFF' }}";
    doc["payload_on"] = "ON";
    doc["payload_off"] = "OFF";
    doc["state_on"] = "ON";
    doc["state_off"] = "OFF";
    doc["entity_category"] = "config";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("switch", "indicator_led", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "BLE connected";
    doc["unique_id"] = cfg.deviceId + "_ble_connected";
    doc["state_topic"] = stateTopic;
    doc["value_template"] = "{{ 'ON' if value_json.ble_connected else 'OFF' }}";
    doc["payload_on"] = "ON";
    doc["payload_off"] = "OFF";
    doc["device_class"] = "connectivity";
    doc["entity_category"] = "diagnostic";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("binary_sensor", "ble_connected", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "Wi-Fi RSSI";
    doc["unique_id"] = cfg.deviceId + "_wifi_rssi";
    doc["state_topic"] = stateTopic;
    doc["value_template"] = "{{ value_json.wifi_rssi }}";
    doc["unit_of_measurement"] = "dBm";
    doc["device_class"] = "signal_strength";
    doc["entity_category"] = "diagnostic";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("sensor", "wifi_rssi", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "Heater RSSI";
    doc["unique_id"] = cfg.deviceId + "_heater_rssi";
    doc["state_topic"] = stateTopic;
    doc["value_template"] = "{{ value_json.heater_rssi }}";
    doc["unit_of_measurement"] = "dBm";
    doc["device_class"] = "signal_strength";
    doc["entity_category"] = "diagnostic";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("sensor", "heater_rssi", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "State age";
    doc["unique_id"] = cfg.deviceId + "_state_age";
    doc["state_topic"] = stateTopic;
    doc["value_template"] = "{{ value_json.state_age_sec }}";
    doc["unit_of_measurement"] = "s";
    doc["entity_category"] = "diagnostic";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("sensor", "state_age", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "Last error";
    doc["unique_id"] = cfg.deviceId + "_last_error";
    doc["state_topic"] = stateTopic;
    doc["value_template"] = "{{ value_json.last_error }}";
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:alert-circle-outline";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("sensor", "last_error", doc);
  }

  {
    JsonDocument doc;
    doc["name"] = "Reconnect BLE";
    doc["unique_id"] = cfg.deviceId + "_reconnect_ble";
    doc["command_topic"] = baseTopic() + "/cmd/reconnect";
    doc["payload_press"] = "PRESS";
    doc["entity_category"] = "diagnostic";
    addDevice(doc);
    addAvailability(doc);
    publishDiscoveryPayload("button", "reconnect_ble", doc);
  }

  Serial.println("MQTT discovery published");
}

void printSerialHelp() {
  Serial.println();
  Serial.println("Serial console commands:");
  Serial.println("  help                 Show this help");
  Serial.println("  status               Print Wi-Fi/MQTT/BLE/heater status");
  Serial.println("  ip                   Print IP addresses");
  Serial.println("  reconnect            Force BLE reconnect");
  Serial.println("  mqtt                 Force MQTT reconnect/test");
  Serial.println("  on <percent>         Set heater percent, example: on 25");
  Serial.println("  off                  Turn heating off");
  Serial.println("  led on|off           Set indicator LED");
  Serial.println("  config               Print non-secret config summary");
  Serial.println("  reset_config         Clear saved config and restart");
  Serial.println();
}

void printSerialStatus() {
  Serial.println();
  Serial.println("=== Wilhelm heater status ===");

  Serial.printf("Uptime: %lu s\n", millis() / 1000);

  Serial.printf("Wi-Fi: %s\n", WiFi.status() == WL_CONNECTED ? "connected" : "disconnected");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("  SSID: %s\n", WiFi.SSID().c_str());
    Serial.printf("  IP: %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("  RSSI: %d dBm\n", WiFi.RSSI());
  }

  if (setupMode) {
    Serial.println("Setup/recovery AP: active");
    Serial.printf("  AP IP: %s\n", WiFi.softAPIP().toString().c_str());
  }

  Serial.printf("MQTT: %s\n", mqtt.connected() ? "connected" : "disconnected");
  if (cfg.mqttHost.length()) {
    Serial.printf("  Broker: %s:%u\n", cfg.mqttHost.c_str(), cfg.mqttPort);
  }
  if (!mqtt.connected()) {
    Serial.printf("  MQTT state: %d\n", mqtt.state());
  }

  Serial.printf("BLE: %s\n", heater.bleConnected ? "connected" : "disconnected");
  Serial.printf("  Fail count: %u\n", bleFailCount);
  Serial.printf("  Heater RSSI: %d\n", heater.rssi);

  Serial.printf("Heater: percent=%u power=%s indicator_led=%s\n",
                heater.percent,
                heater.power ? "ON" : "OFF",
                heater.indicatorLed ? "ON" : "OFF");

  long stateAge = (heater.valid && lastHeaterStateMs > 0) ? long((millis() - lastHeaterStateMs) / 1000) : -1;
  Serial.printf("State age: %ld s\n", stateAge);

  if (pendingPercentCommand) {
    Serial.printf("Pending percent command: %u\n", pendingPercent);
  }
  if (pendingIndicatorCommand) {
    Serial.printf("Pending indicator command: %s\n", pendingIndicatorValue ? "ON" : "OFF");
  }

  if (heater.lastError.length()) {
    Serial.printf("Last error: %s\n", heater.lastError.c_str());
  }

  Serial.println("======================");
  Serial.println();
}

void printSerialIp() {
  Serial.println();
  Serial.println("=== Network ===");

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("STA IP: %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("Gateway: %s\n", WiFi.gatewayIP().toString().c_str());
    Serial.printf("Subnet: %s\n", WiFi.subnetMask().toString().c_str());
    Serial.printf("DNS: %s\n", WiFi.dnsIP().toString().c_str());
  } else {
    Serial.println("STA IP: not connected");
  }

  if (setupMode) {
    Serial.printf("AP IP: %s\n", WiFi.softAPIP().toString().c_str());
    Serial.println("Setup portal URL: http://192.168.4.1");
  }

  Serial.println("===============");
  Serial.println();
}

void printSerialConfigSummary() {
  Serial.println();
  Serial.println("=== Config summary, secrets hidden ===");
  Serial.printf("Configured: %s\n", cfg.configured ? "yes" : "no");
  Serial.printf("Device ID: %s\n", cfg.deviceId.c_str());
  Serial.printf("Device name: %s\n", cfg.deviceName.c_str());
  Serial.printf("Wi-Fi SSID: %s\n", cfg.wifiSsid.c_str());
  Serial.printf("MQTT host: %s:%u\n", cfg.mqttHost.c_str(), cfg.mqttPort);
  Serial.printf("MQTT user set: %s\n", cfg.mqttUser.length() ? "yes" : "no");
  Serial.printf("Heater name: %s\n", cfg.heaterName.c_str());
  Serial.printf("Heater address: %s\n", cfg.heaterAddress.c_str());
  Serial.printf("Heater password set: %s\n", cfg.heaterPassword.length() ? "yes" : "no");
  Serial.printf("Web user: %s\n", cfg.webUser.c_str());
  Serial.printf("Web password set: %s\n", cfg.webPass.length() ? "yes" : "no");
  Serial.printf("Bluetooth available when heating off: %s\n", cfg.keepBluetoothWhenOff ? "enabled" : "disabled");
  Serial.println("======================================");
  Serial.println();
}

void handleSerialCommand(String line) {
  line.trim();
  if (line.length() == 0) return;

  String lower = line;
  lower.toLowerCase();

  if (lower == "help" || lower == "?") {
    printSerialHelp();
    return;
  }

  if (lower == "status") {
    printSerialStatus();
    return;
  }

  if (lower == "ip") {
    printSerialIp();
    return;
  }

  if (lower == "config") {
    printSerialConfigSummary();
    return;
  }

  if (lower == "reconnect") {
    Serial.println("Forcing BLE reconnect...");
    disconnectBle();
    requestBleReconnect();
    ensureBleConnected();
    publishState();
    printSerialStatus();
    return;
  }

  if (lower == "mqtt") {
    Serial.println("Forcing MQTT reconnect/test...");
    if (mqtt.connected()) mqtt.disconnect();
    connectMqtt();
    publishAvailability();
    publishState();
    Serial.printf("MQTT connected: %s state=%d\n", mqtt.connected() ? "yes" : "no", mqtt.state());
    return;
  }

  if (lower == "off") {
    Serial.println("Queue heater off");
    queuePercentCommand(0);
    printSerialStatus();
    return;
  }

  if (lower.startsWith("on ")) {
    int p = lower.substring(3).toInt();
    p = constrain(p, 0, 100);
    Serial.printf("Queue heater percent %d\n", p);
    queuePercentCommand((uint8_t)p);
    printSerialStatus();
    return;
  }

  if (lower == "led on") {
    Serial.println("Queue indicator LED on");
    queueIndicatorCommand(true);
    printSerialStatus();
    return;
  }

  if (lower == "led off") {
    Serial.println("Queue indicator LED off");
    queueIndicatorCommand(false);
    printSerialStatus();
    return;
  }

  if (lower == "reset_config") {
    Serial.println("Clearing saved config and restarting...");
    clearConfigAndRestart();
    return;
  }

  Serial.printf("Unknown command: %s\n", line.c_str());
  Serial.println("Type 'help' for commands.");
}

void serialConsoleTick() {
  while (Serial.available() > 0) {
    char c = char(Serial.read());

    if (c == '\r') continue;

    if (c == '\n') {
      handleSerialCommand(serialLine);
      serialLine = "";
      continue;
    }

    if (serialLine.length() < 160) {
      serialLine += c;
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println();
  Serial.println("Wilhelm Heater ESP32 MQTT Controller");
  Serial.println("Serial console ready. Type 'help' and press Enter.");

#if RESET_CONFIG_ON_BOOT
  Serial.println("RESET_CONFIG_ON_BOOT enabled. Clearing saved config.");
  prefs.begin("wilhelm", false);
  prefs.clear();
  prefs.end();
#endif

  bool forceSetupPortal = setupButtonHeld(SETUP_BUTTON_HOLD_MS);

  loadConfig();

  NimBLEDevice::init("");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);

  bool wifiOk = false;

  if (cfg.configured || String(DEFAULT_WIFI_SSID).length() > 0) {
    wifiOk = connectWifi();
  }

  if (!cfg.configured) {
    startSetupAp();
  } else if (forceSetupPortal) {
    startSetupAp();
  } else if (!wifiOk) {
    Serial.println("Wi-Fi failed. Not starting setup AP automatically after setup.");
    Serial.println("Hold BOOT/setup button during reset to start protected recovery AP.");
  }

  setupWeb();

  if (wifiOk && cfg.configured) {
    connectMqtt();
    ensureBleConnected();
  }

  printSerialIp();
  printSerialStatus();
}

void loop() {
  serialConsoleTick();
  server.handleClient();

  if (WiFi.status() == WL_CONNECTED) {
    if (!mqtt.connected()) {
      connectMqtt();
    } else {
      mqtt.loop();
    }
  } else if (cfg.configured && !setupMode && millis() - lastWifiRetry > 30000) {
    lastWifiRetry = millis();
    Serial.println("Wi-Fi disconnected. Retrying without starting AP.");
    connectWifi();
  }

  if (!setupMode && cfg.configured) {
    ensureBleConnected();
    processPendingCommands();

    if (millis() - lastStateRead > 10000) {
      lastStateRead = millis();
      if (ensureBleConnected()) {
        readHeaterState();
        readIndicatorLed();
      }
    }

    if (millis() - lastStatePublish > 15000) {
      lastStatePublish = millis();
      publishAvailability();
      publishState();
    }
  }

  if (millis() - lastSerialStatusMs > 60000) {
    lastSerialStatusMs = millis();
    Serial.printf("Status: wifi=%s mqtt=%s ble=%s percent=%u ip=%s last_error=%s\n",
                  WiFi.status() == WL_CONNECTED ? "up" : "down",
                  mqtt.connected() ? "up" : "down",
                  heater.bleConnected ? "up" : "down",
                  heater.percent,
                  WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "-",
                  heater.lastError.length() ? heater.lastError.c_str() : "-");
  }

  delay(5);
}
