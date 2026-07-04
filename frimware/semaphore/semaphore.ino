// agent-semaphore — a physical traffic light for AI agent status
// Red = an agent is working. Yellow = an agent is waiting for YOU. Green = all idle.
//
// Board:   Arduino Nano ESP32  (Tools -> Board -> Arduino ESP32 Boards -> Arduino Nano ESP32)
// Library: Adafruit NeoPixel   (Library Manager)
// Housing: https://www.printables.com/model/864750 (by Mofantastico)
//
// HTTP API (WiFi):
//   GET /set?agent=<name>&state=working|waiting|idle|gone
//        -> report an agent's state. Aggregation across all agents:
//           any WAITING -> yellow, else any WORKING -> red, else green.
//   GET /color?c=red|yellow|green|off
//        -> manual override (for testing). Any /set call clears it.
//   GET /state
//        -> plain-text dump of known agents and current light.
//
// Serial API (USB, 115200 baud) — fallback if you prefer the cable:
//   "R", "Y", "G", "O"                   -> manual override red/yellow/green/off
//   "<agent> working|waiting|idle|gone"  -> same as /set

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Adafruit_NeoPixel.h>
#include <map>

// ---------- CONFIG ----------
const char* WIFI_SSID = "YOUR_WIFI_NAME";      // 2.4 GHz network only (ESP32 has no 5 GHz radio)
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
const char* MDNS_NAME = "semaphore";           // reachable as http://semaphore.local

// PIN NUMBERING TRAP: on the Arduino Nano ESP32, the pin *labeled* D2 on the
// board is GPIO5 internally, and the NeoPixel library talks to the ESP32's RMT
// peripheral, which does not use the silkscreen labels. On my setup, with the
// data wire soldered to the pin labeled D2, the value that works is D5.
// If your LEDs stay dark: don't trust labels, run a pin scanner sketch that
// tries every pin and tells you which one lights up.
#define LED_PIN     D5
#define NUM_LEDS    8
#define BRIGHTNESS  80                    // 0-255. Stick is powered from 3V3; keep <=120.

// Printables model 864750: LEDs 0-7, visible: two per window, LEDs 2 and 5
// hidden by spacers. Wiring: stick 5V pad -> Nano 3V3 (yes, 3.3V on a "4-7VDC"
// part: it works, and it makes the 3.3V data signal spec-compliant without a
// level shifter), GND -> GND, DIN -> pin labeled D2.
// If your stick ends up mounted the other way around, swap RED_LEDS and GREEN_LEDS.
const int RED_LEDS[]    = {6, 7};
const int YELLOW_LEDS[] = {3, 4};
const int GREEN_LEDS[]  = {0, 1};

const unsigned long AGENT_TIMEOUT_MS = 30UL * 60UL * 1000UL;  // forget agents after 30 min
// ----------------------------

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
WebServer server(80);

enum AgentState { WORKING, WAITING, IDLE };
struct AgentInfo { AgentState state; unsigned long lastSeen; };
std::map<String, AgentInfo> agents;

enum LightColor { L_OFF, L_RED, L_YELLOW, L_GREEN };
LightColor current = L_OFF;
bool manualOverride = false;
LightColor manualColor = L_OFF;

void showColor(LightColor c) {
  current = c;
  strip.clear();
  uint32_t red    = strip.Color(255, 0, 0);
  uint32_t yellow = strip.Color(255, 140, 0);   // amber-ish; pure (255,255,0) looks greenish
  uint32_t green  = strip.Color(0, 255, 0);
  if (c == L_RED)    for (int i : RED_LEDS)    strip.setPixelColor(i, red);
  if (c == L_YELLOW) for (int i : YELLOW_LEDS) strip.setPixelColor(i, yellow);
  if (c == L_GREEN)  for (int i : GREEN_LEDS)  strip.setPixelColor(i, green);
  strip.show();
}

LightColor aggregate() {
  unsigned long now = millis();
  // drop stale agents
  for (auto it = agents.begin(); it != agents.end(); ) {
    if (now - it->second.lastSeen > AGENT_TIMEOUT_MS) it = agents.erase(it);
    else ++it;
  }
  bool anyWaiting = false, anyWorking = false;
  for (auto& kv : agents) {
    if (kv.second.state == WAITING) anyWaiting = true;
    if (kv.second.state == WORKING) anyWorking = true;
  }
  if (anyWaiting) return L_YELLOW;
  if (anyWorking) return L_RED;
  return L_GREEN;
}

void refresh() {
  showColor(manualOverride ? manualColor : aggregate());
}

bool applyAgentState(const String& agent, const String& state) {
  manualOverride = false;
  if (state == "gone")         agents.erase(agent);
  else if (state == "working") agents[agent] = { WORKING, millis() };
  else if (state == "waiting") agents[agent] = { WAITING, millis() };
  else if (state == "idle")    agents[agent] = { IDLE,    millis() };
  else return false;
  refresh();
  return true;
}

// ---------- HTTP handlers ----------
void handleSet() {
  String agent = server.hasArg("agent") ? server.arg("agent") : "default";
  String state = server.arg("state");
  if (applyAgentState(agent, state))
    server.send(200, "text/plain", "ok " + agent + "=" + state);
  else
    server.send(400, "text/plain", "bad state (use working|waiting|idle|gone)");
}

void handleColor() {
  String c = server.arg("c");
  manualOverride = true;
  if      (c == "red")    manualColor = L_RED;
  else if (c == "yellow") manualColor = L_YELLOW;
  else if (c == "green")  manualColor = L_GREEN;
  else if (c == "off")    manualColor = L_OFF;
  else { server.send(400, "text/plain", "bad color"); return; }
  refresh();
  server.send(200, "text/plain", "ok");
}

void handleState() {
  String out = "light: ";
  out += (current == L_RED ? "red" : current == L_YELLOW ? "yellow"
        : current == L_GREEN ? "green" : "off");
  out += manualOverride ? " (manual)\n" : "\n";
  for (auto& kv : agents) {
    out += kv.first + ": ";
    out += (kv.second.state == WORKING ? "working" :
            kv.second.state == WAITING ? "waiting" : "idle");
    out += "\n";
  }
  server.send(200, "text/plain", out);
}

// ---------- Serial fallback ----------
void handleSerialLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  if (line == "R") { manualOverride = true; manualColor = L_RED;    refresh(); return; }
  if (line == "Y") { manualOverride = true; manualColor = L_YELLOW; refresh(); return; }
  if (line == "G") { manualOverride = true; manualColor = L_GREEN;  refresh(); return; }
  if (line == "O") { manualOverride = true; manualColor = L_OFF;    refresh(); return; }
  int sp = line.indexOf(' ');
  if (sp > 0) applyAgentState(line.substring(0, sp), line.substring(sp + 1));
}

void setup() {
  Serial.begin(115200);
  strip.begin();
  strip.setBrightness(BRIGHTNESS);

  // boot animation: quick R -> Y -> G sweep so you know it's alive
  showColor(L_RED);    delay(300);
  showColor(L_YELLOW); delay(300);
  showColor(L_GREEN);  delay(300);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // disable modem power-save: instant HTTP response instead of ~5s lag
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(250);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.print("Connected, IP: ");
    Serial.println(WiFi.localIP());
    if (MDNS.begin(MDNS_NAME)) Serial.printf("http://%s.local\n", MDNS_NAME);
  } else {
    Serial.println("\nWiFi failed - serial commands still work.");
  }

  server.on("/set",   handleSet);
  server.on("/color", handleColor);
  server.on("/state", handleState);
  server.begin();

  refresh();  // no agents yet -> green
}

String serialBuf;
void loop() {
  server.handleClient();
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\n') { handleSerialLine(serialBuf); serialBuf = ""; }
    else serialBuf += ch;
  }
}
