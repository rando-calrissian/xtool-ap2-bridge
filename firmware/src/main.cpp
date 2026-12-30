// SPDX-License-Identifier: GPL-3.0-or-later
// Wi-Fi to Bluetooth bridge for the xTool SafetyPro AP2 air purifier.
//
//   GET /                      page with buttons
//   GET /status                state as JSON
//   GET /fan?level=2&source=u1 what one machine wants: off, 0-4, on or auto
//        &off_after=600        release it after that many seconds
//        &ttl=600              release it unless repeated within that many seconds
//        &refresh=1            only keeps an unchanged request alive
//   GET /off?delay=300&source=u1   release later (run-on), or now without delay
//   GET /off?all=1             drop every request and switch off now
//   GET /forget                forget the saved AP2 and its bond
//
// Each source has its own request and the highest level wins, so one machine
// finishing can't switch the fan off while another still needs it. Without
// `source` a request belongs to "web".
//
// MQTT (optional): publishes <topic>/state, listens on <topic>/set (off, 0-4,
// auto, on) and <topic>/off_delay (seconds), and announces itself to Home Assistant.
// Those count as "home-assistant"; add /<source> to a topic for something else.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WebServer.h>
#include <WiFi.h>

#include "ap2_protocol.h"
#if !__has_include("config.h")
#error "Copy include/config.example.h to include/config.h and fill it in"
#endif
#include "config.h"
#include "ha_discovery.h"
#include "requests.h"

static const char *NUS_SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
static const char *NUS_WRITE = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
static const char *NUS_NOTIFY = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";

// Manufacturer data the AP2 broadcasts: "MK", then the start of its device ID.
static const std::string AP2_ADVERT = "MK\x45\x73\x60";

static const int NOTHING = -2;  // no level waiting to be sent

// ---- State shared by the web server and the Bluetooth task ----

struct Shared {
  bool connected = false;
  bool haveStatus = false;
  ap2::Status status;
  uint32_t statusAt = 0;
  Requests requests;
  int wanted = NOTHING;        // level waiting to be sent or confirmed
  int tries = 0;
  bool forget = false;
  String how = "none yet";     // how the last connection was made
  String error;
  uint32_t connections = 0;
  uint32_t lostAt = 0;
};
static Shared shared;
static SemaphoreHandle_t lock;

struct Guard {
  Guard() { xSemaphoreTake(lock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(lock); }
};

static bool due(uint32_t when) { return (int32_t)(millis() - when) >= 0; }

// Sends the AP2 what the requests add up to. Call with the lock held.
static void applyRequests() {
  shared.wanted = shared.requests.effective();
  shared.tries = 0;
  shared.error = "";
}

// ---- Bluetooth ----

static NimBLEClient *client = nullptr;
static NimBLERemoteCharacteristic *writeChar = nullptr;
static ap2::FrameReader reader;
static Preferences prefs;
static NimBLEAddress savedAddress;
static bool haveSaved = false;

static void onNotify(NimBLERemoteCharacteristic *, uint8_t *data, size_t len, bool) {
  Guard g;
  for (const std::string &text : reader.feed(data, len)) {
    ap2::Status next = shared.status;
    if (!ap2::parseStatus(text, next)) {
      Serial.printf("[ap2] other message: %s\n", text.c_str());
      continue;
    }
    if (!shared.haveStatus || next.isAuto != shared.status.isAuto ||
        next.level != shared.status.level || next.fault != shared.status.fault)
      Serial.printf("[ap2] %s, level %d, fault %d\n", next.isAuto ? "auto" : "manual",
                    next.level, next.fault);
    shared.status = next;
    shared.haveStatus = true;
    shared.statusAt = millis();
    if (shared.wanted != NOTHING && shared.tries > 0 && ap2::matches(next, shared.wanted))
      shared.wanted = NOTHING;  // confirmed
  }
}

static bool send(const std::string &command) {
  std::string frame = ap2::encode(command);
  return writeChar && writeChar->writeValue((const uint8_t *)frame.data(), frame.size(), true);
}

static void loadSaved() {
  prefs.begin("ap2", false);
  String addr = prefs.getString("addr", "");
  haveSaved = addr.length() > 0;
  if (haveSaved) {
    savedAddress = NimBLEAddress(std::string(addr.c_str()), prefs.getUChar("type", 0));
    Serial.printf("[ble] saved AP2: %s\n", addr.c_str());
  }
}

static void save(const NimBLEAddress &addr) {
  if (haveSaved && savedAddress == addr) return;
  prefs.putString("addr", addr.toString().c_str());
  prefs.putUChar("type", addr.getType());
  savedAddress = addr;
  haveSaved = true;
}

// Scans for a few seconds. Also accepts the saved address on its own, because a
// broadcast aimed at one device carries no manufacturer data.
static bool scanForAp2(NimBLEAddress &found, String &how) {
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(60);  // leave the radio some time for Wi-Fi
  NimBLEScanResults results = scan->getResults(4000, false);
  bool ok = false;
  for (int i = 0; i < results.getCount() && !ok; i++) {
    const NimBLEAdvertisedDevice *dev = results.getDevice(i);
    if (dev->haveManufacturerData() && dev->getManufacturerData().compare(0, AP2_ADVERT.size(), AP2_ADVERT) == 0) {
      how = "normal broadcast";
      ok = true;
    } else if (haveSaved && dev->getAddress() == savedAddress) {
      how = dev->getAdvType() == BLE_HCI_ADV_TYPE_ADV_DIRECT_IND_HD ? "directed broadcast" : "broadcast from saved address";
      ok = true;
    }
    if (ok) found = dev->getAddress();
  }
  scan->clearResults();
  return ok;
}

class LinkEvents : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient *, int reason) override {
    Serial.printf("[ble] disconnected: code %d %s\n", reason, NimBLEUtils::returnCodeToString(reason));
  }
};
static LinkEvents linkEvents;

static void dropLink() {
  writeChar = nullptr;
  if (client->isConnected()) client->disconnect();
  for (int i = 0; i < 40 && client->isConnected(); i++) delay(50);
}

// The AP2 can lose its bond, for example when it is unplugged, and an old key is
// then useless. So each failure deletes the bond, and the attempts go: with the
// bond we have, with a new one, then with none. What worked last is used next time.
static int failures = 0;

static bool giveUp(const char *why) {
  Serial.printf("[ble] %s, trying again\n", why);
  dropLink();
  NimBLEDevice::deleteAllBonds();
  failures++;
  return false;
}

static bool connectTo(const NimBLEAddress &addr, const String &how, uint32_t timeoutMs) {
  client->setConnectTimeout(timeoutMs);
  if (!client->connect(addr)) return false;
  Serial.printf("[ble] connected to %s (%s)\n", addr.toString().c_str(), how.c_str());

  if (USE_BONDING && failures % 3 != 2) {
    if (!client->secureConnection()) {
      Serial.printf("[ble] bonding error: code %d %s\n", client->getLastError(),
                    NimBLEUtils::returnCodeToString(client->getLastError()));
      return giveUp("bonding failed");
    }
    Serial.println("[ble] bonding ok");
  } else {
    Serial.println("[ble] connecting without a bond");
  }

  NimBLERemoteService *service = client->isConnected() ? client->getService(NUS_SERVICE) : nullptr;
  NimBLERemoteCharacteristic *notifyChar = service ? service->getCharacteristic(NUS_NOTIFY) : nullptr;
  writeChar = service ? service->getCharacteristic(NUS_WRITE) : nullptr;
  {
    Guard g;
    reader.reset();
  }
  if (!writeChar || !notifyChar || !notifyChar->subscribe(true, onNotify))
    return giveUp("serial service not reachable");
  save(addr);
  Guard g;
  shared.connected = true;
  shared.haveStatus = false;
  shared.statusAt = millis();
  shared.how = how;
  shared.connections++;
  // The AP2 comes back switched off after a power cut, so ask again.
  if (!shared.requests.all().empty()) applyRequests();
  return true;
}

// Runs while connected: sends requests and polls. Returns when the link is gone.
static void serve() {
  uint32_t nextPoll = millis();
  uint32_t nextTry = millis();
  while (client->isConnected()) {
    int level = NOTHING;
    bool silent, forget;
    {
      Guard g;
      forget = shared.forget;
      silent = due(shared.statusAt + 3 * POLL_MS + 2000);
      if (shared.wanted != NOTHING && due(nextTry)) {
        if (shared.tries >= 5) {
          shared.error = "AP2 did not confirm the last request";
          shared.wanted = NOTHING;
        } else {
          level = shared.wanted;
          shared.tries++;
        }
      }
    }
    if (forget) return;
    if (silent) {
      Serial.println("[ble] no answers, dropping the link");
      return;
    }
    if (level != NOTHING) {
      std::string command = ap2::levelCommand(level);
      Serial.printf("[ap2] send %s\n", command.c_str());
      send(command);
      nextTry = millis() + 1500;
      nextPoll = millis() + 1000;
    } else if (due(nextPoll)) {
      send("M9033");
      nextPoll = millis() + POLL_MS;
    }
    delay(50);
  }
}

static void bleTask(void *) {
  loadSaved();
  client = NimBLEDevice::createClient();
  client->setClientCallbacks(&linkEvents, false);
  uint32_t lastNote = 0;
  for (;;) {
    NimBLEAddress addr;
    String how;
    bool ok = false;
    if (scanForAp2(addr, how)) ok = connectTo(addr, how, 8000);
    // Not heard: it may still accept a connection to its known address.
    else if (haveSaved) ok = connectTo(savedAddress, "blind connect to saved address", 5000);

    if (ok) {
      serve();
      Serial.println("[ble] link lost");
      dropLink();
      Guard g;
      shared.connected = false;
      shared.lostAt = millis();
      shared.tries = 0;
    } else if (lastNote == 0 || millis() - lastNote > 30000) {
      lastNote = millis();
      Serial.println("[ble] AP2 not found yet. If it never has been, hold its power button 5+ s.");
    }

    bool forget;
    {
      Guard g;
      forget = shared.forget;
      shared.forget = false;
    }
    if (forget) {
      NimBLEDevice::deleteAllBonds();
      prefs.clear();
      haveSaved = false;
      Serial.println("[ble] forgot the saved AP2");
    }
    delay(500);
  }
}

// ---- Web server ----

static WebServer server(80);

static const char PAGE[] PROGMEM = R"HTML(<!doctype html><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>AP2</title>
<style>:root{color-scheme:light dark}body{font:17px system-ui;max-width:26rem;margin:2rem auto;padding:0 1rem}
#b{display:grid;grid-template-columns:repeat(3,1fr);gap:.5rem;margin:1rem 0}button{font:inherit;padding:.9rem;border-radius:.5rem;border:1px solid #8888}
button.on{background:#1769aa;color:#fff}#e{color:#c33}li{margin:.3rem 0}</style>
<h1>AP2 purifier</h1><p id="s">Loading…</p><p id="e"></p><div id="b"></div><ul id="r"></ul>
<script>
const names={off:'Off',1:'Level 1',2:'Level 2',3:'Level 3',4:'Level 4',auto:'Auto'},btn={},$=i=>document.getElementById(i);
for(const k of ['off','1','2','3','4','auto']){const x=document.createElement('button');x.textContent=names[k];
x.onclick=async()=>{await fetch(k=='off'?'/off?all=1':'/fan?level='+k);load()};btn[k]=x;$('b').append(x)}
async function load(){try{
const j=await(await fetch('/status')).json();
const now=!j.known?null:j.mode=='auto'?'auto':j.level?String(j.level):'off';
$('s').textContent=(j.connected?'Connected. ':'Not connected. ')+(now?names[now]:'State unknown')+(j.pending?' (request waiting)':'');
$('e').textContent=j.fault?'Fault '+j.fault+': '+j.fault_text:j.error;
$('r').replaceChildren(...j.requests.map(q=>{const l=document.createElement('li');
l.textContent=q.source+' wants '+names[q.level].toLowerCase()+(q.off_in!=null?', off in '+Math.ceil(q.off_in/60)+' min':'');return l}));
for(const k in btn)btn[k].className=j.connected&&k==now?'on':''}catch{$('s').textContent='Bridge not answering'}}
load();setInterval(load,3000)</script>)HTML";

static const char *faultText(int code) {
  switch (code) {
    case 0: return "";
    case 1: return "filter door not seated";
    case 2: return "filter tag not readable or filter spent";
    case 4: return "airflow blocked or filter clogged";
    default: return "unknown";
  }
}

// live: include the parts that change every second (left out when looking for changes).
static String statusJson(bool live = true) {
  Guard g;
  const ap2::Status &s = shared.status;
  String j = "{";
  j += "\"connected\":" + String(shared.connected ? "true" : "false");
  j += ",\"known\":" + String(shared.haveStatus ? "true" : "false");
  j += ",\"mode\":\"" + String(s.isAuto ? "auto" : "manual") + "\"";
  j += ",\"level\":" + String(s.level);
  j += ",\"running\":" + String(shared.haveStatus && s.level > 0 ? "true" : "false");
  j += ",\"fault\":" + String(s.fault);
  j += ",\"fault_text\":\"" + String(faultText(s.fault)) + "\"";
  j += ",\"pending\":" + String(shared.wanted != NOTHING ? "true" : "false");
  j += ",\"requests\":[";
  bool first = true;
  for (const Request &q : shared.requests.all()) {
    if (!first) j += ",";
    first = false;
    j += "{\"source\":\"" + String(q.source.c_str()) + "\",\"level\":\"" +
         (q.level == ap2::AUTO ? String("auto") : String(q.level)) + "\",\"off_in\":";
    int32_t left = (int32_t)(q.ends - millis()) / 1000;
    j += !q.endsSet ? String("null") : live ? String(left > 0 ? left : 0) : String("0");
    j += "}";
  }
  j += "]";
  j += ",\"filters\":[" + String(s.filter[0]);
  for (int i = 1; i < 5; i++) j += "," + String(s.filter[i]);
  j += "],\"serial\":\"" + String(s.serial.c_str()) + "\"";
  j += ",\"connected_by\":\"" + shared.how + "\"";
  j += ",\"connections\":" + String(shared.connections);
  j += ",\"error\":\"" + shared.error + "\"";
  if (live) j += ",\"uptime\":" + String(millis() / 1000);
  j += "}";
  return j;
}

// 200 when the AP2 is connected, 202 when the request has to wait for it.
static void reply() {
  bool connected;
  {
    Guard g;
    connected = shared.connected;
  }
  server.send(connected ? 200 : 202, "application/json", statusJson());
}

static void bad(const char *why) {
  server.send(400, "application/json", String("{\"error\":\"") + why + "\"}");
}

// Whole seconds, 0 to 24 h. Returns -1 if the text is anything else.
static long seconds(const String &text) {
  if (text.length() == 0 || text.length() > 5) return -1;
  for (char c : text)
    if (!isdigit((unsigned char)c)) return -1;
  long n = text.toInt();
  return n <= 86400 ? n : -1;
}

static bool parseLevel(String text, int &level) {
  text.toLowerCase();
  if (text == "auto") level = ap2::AUTO;
  else if (text == "off") level = 0;
  else if (text == "on") level = DEFAULT_ON_LEVEL;
  else if (text.length() == 1 && text[0] >= '0' && text[0] <= '4') level = text[0] - '0';
  else return false;
  return true;
}

static uint32_t ms(long s) { return s > 0 ? s * 1000UL : 0; }

// Times in seconds, 0 or less for none. Returns false if too many sources.
static bool setLevel(const std::string &source, int level, long ttl, long offAfter) {
  Guard g;
  if (!shared.requests.set(source, level, millis(), ms(ttl), ms(offAfter))) return false;
  applyRequests();
  return true;
}

static bool switchOff(const std::string &source, long wait) {
  Guard g;
  if (wait > 0) {
    int running = shared.haveStatus && !shared.status.isAuto ? shared.status.level : 0;
    return shared.requests.releaseLater(source, millis(), ms(wait), running);
  }
  shared.requests.release(source);
  applyRequests();
  return true;
}

static bool sourceArg(std::string &source) {
  source = server.hasArg("source") ? server.arg("source").c_str() : "web";
  if (Requests::validName(source)) return true;
  bad("source must be 1-20 letters, digits, - or _");
  return false;
}

// Reads an optional time. False, with an error sent, if it isn't valid.
static bool timeArg(const char *name, long &value) {
  value = 0;
  if (!server.hasArg(name)) return true;
  value = seconds(server.arg(name));
  if (value >= 0) return true;
  bad("times must be 0-86400 seconds");
  return false;
}

static void handleFan() {
  std::string source;
  int level;
  long ttl, after;
  if (!sourceArg(source) || !timeArg("ttl", ttl) || !timeArg("off_after", after)) return;
  if (!parseLevel(server.arg("level"), level)) return bad("level must be off, 0-4, on or auto");
  if (server.arg("refresh") == "1") {
    bool alive;
    {
      Guard g;
      alive = shared.requests.refresh(source, level, millis(), ms(ttl));
    }
    if (alive) return reply();
  }
  if (!setLevel(source, level, ttl, after)) return bad("too many sources");
  reply();
}

static void handleOff() {
  if (server.arg("all") == "1") {
    {
      Guard g;
      shared.requests.clear();
      applyRequests();
    }
    return reply();
  }
  std::string source;
  long wait;
  if (!sourceArg(source) || !timeArg("delay", wait)) return;
  if (!switchOff(source, wait)) return bad("too many sources");
  reply();
}

// ---- MQTT and Home Assistant ----

static WiFiClient mqttSocket;
static PubSubClient mqtt(mqttSocket);
static const bool useMqtt = sizeof(MQTT_HOST) > 1;

static void onMqtt(char *topic, uint8_t *data, unsigned int len) {
  String text;
  for (unsigned i = 0; i < len && i < 16; i++) text += (char)data[i];
  text.trim();

  // <topic>/set or <topic>/off_delay, with an optional /<source> after it
  String what = topic + strlen(MQTT_TOPIC "/");
  std::string source = "home-assistant";
  int slash = what.indexOf('/');
  if (slash >= 0) {
    source = what.substring(slash + 1).c_str();
    what = what.substring(0, slash);
    if (!Requests::validName(source)) return;
  }
  int level;
  if (what == "off_delay") {
    long wait = seconds(text);
    if (wait >= 0) switchOff(source, wait);
  } else if (what == "set" && parseLevel(text, level)) {
    // A bare "on" keeps the level this source already asked for.
    if (text.equalsIgnoreCase("on")) {
      Guard g;
      for (const Request &q : shared.requests.all())
        if (q.source == source) level = q.level;
    }
    setLevel(source, level, 0, 0);
  }
}

static void mqttSetup() {
  mqttSocket.setConnectionTimeout(2000);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setSocketTimeout(3);
  mqtt.setBufferSize(1536);
  mqtt.setCallback(onMqtt);
}

static void mqttLoop() {
  static uint32_t nextConnect = 0, nextPublish = 0;
  static String last;
  if (!mqtt.connected()) {
    if (nextConnect != 0 && !due(nextConnect)) return;
    nextConnect = (millis() + 15000) | 1;
    char id[24];
    snprintf(id, sizeof(id), "ap2_%012llx", ESP.getEfuseMac());
    const char *user = sizeof(MQTT_USER) > 1 ? MQTT_USER : nullptr;
    const char *pass = sizeof(MQTT_PASSWORD) > 1 ? MQTT_PASSWORD : nullptr;
    if (!mqtt.connect(id, user, pass, MQTT_TOPIC "/bridge", 0, true, "offline")) {
      Serial.printf("[mqtt] connection failed, code %d\n", mqtt.state());
      return;
    }
    Serial.println("[mqtt] connected");
    for (const ha::Message &m : ha::discovery(MQTT_TOPIC, id))
      if (!mqtt.publish(m.topic.c_str(), m.payload.c_str(), true)) Serial.println("[mqtt] discovery message not sent");
    mqtt.publish(MQTT_TOPIC "/bridge", "online", true);
    mqtt.subscribe(MQTT_TOPIC "/set/#");
    mqtt.subscribe(MQTT_TOPIC "/off_delay/#");
    last = "";
  }
  mqtt.loop();
  if (!due(nextPublish)) return;
  nextPublish = millis() + 1000;
  String key = statusJson(false);
  if (key != last && mqtt.publish(MQTT_TOPIC "/state", statusJson().c_str(), true)) last = key;
}

// ---- Start ----

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nAP2 bridge");
  lock = xSemaphoreCreateMutex();

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  NimBLEDevice::init(HOSTNAME);
  NimBLEDevice::setSecurityAuth(true, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  xTaskCreate(bleTask, "ble", 8192, nullptr, 1, nullptr);

  server.on("/", [] { server.send_P(200, "text/html", PAGE); });
  server.on("/status", [] { server.send(200, "application/json", statusJson()); });
  server.on("/fan", handleFan);
  server.on("/off", handleOff);
  server.on("/forget", [] {
    {
      Guard g;
      shared.forget = true;
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.onNotFound([] { bad("no such address"); });
  server.begin();
  if (useMqtt) mqttSetup();
}

void loop() {
  static bool online = false;
  bool now = WiFi.status() == WL_CONNECTED;
  if (now && !online) {
    Serial.printf("[wifi] http://%s/ and http://%s.local/\n", WiFi.localIP().toString().c_str(), HOSTNAME);
    MDNS.end();
    if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
  } else if (!now && online) {
    Serial.println("[wifi] lost");
  }
  online = now;
  server.handleClient();
  if (useMqtt && now) mqttLoop();

  {
    Guard g;
    if (shared.requests.expire(millis())) applyRequests();
    // Out of reach for long: forget requests nobody is renewing, so the fan can't
    // start hours later when the AP2 comes back.
    if (!shared.connected && millis() - shared.lostAt > ON_REQUEST_EXPIRES_MS &&
        shared.requests.dropUnattended()) {
      applyRequests();
      shared.error = "AP2 out of reach, request dropped";
    }
  }
  delay(5);
}
