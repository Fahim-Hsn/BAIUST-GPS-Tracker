#include <WiFi.h>
#include <HTTPClient.h>
#include <TinyGPS++.h>
#include <U8g2lib.h>
#include <math.h>

// WiFi 
#define WIFI_SSID   "CLOUD"
#define WIFI_PASS   "CLOUD311"

#define DEVICE_ID   "bus02"

#define SERVER_URL      "https://baiusttransporttrackergpsserver.vercel.app/gps"
#define ENGINE_CMD_URL  "https://baiusttransporttrackergpsserver.vercel.app/engine?device_id=" DEVICE_ID

#define GPS_RX_PIN 16
#define GPS_TX_PIN 17

#define RELAY_PIN 26
#define RELAY_ACTIVE_LEVEL HIGH  // HIGH or LOW

// Rates
#define POST_INTERVAL_MS   1000
#define OLED_INTERVAL_MS   1000
#define ENGINE_POLL_MS     1500

// Filters
const int   MIN_SATS        = 4;
const float MAX_HDOP        = 2.5;
const float MOVE_DEADBAND_M = 0.0;   
const float SPEED_CLAMP_KPH = 5.0;   
const float EMA_ALPHA       = 0.40;  

U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, 22, 21);

TinyGPSPlus gps;
HardwareSerial GPSserial(2);

unsigned long lastPost = 0;
unsigned long lastOled = 0;
unsigned long lastEnginePoll = 0;

// Filter state
double lastLatFiltered = NAN, lastLonFiltered = NAN;
float  speedEMA = 0.0f;

// Engine state
bool engineOn = true;
bool desiredEngineOn = true;

// POST status
int lastHttpCode = 0;
unsigned long lastHttpMillis = 0;
const unsigned long STATUS_SHOW_MS = 4000;

struct FiltOut {
  bool  valid;
  double lat;
  double lon;
  float speedKph;
  int   sats;
  float hdop;
};
FiltOut getFiltered(); 

static inline bool relayIsActiveLow() { return RELAY_ACTIVE_LEVEL == LOW; }

double haversineMeters(double lat1,double lon1,double lat2,double lon2){
  const double R = 6371000.0;
  double dLat = (lat2 - lat1) * DEG_TO_RAD;
  double dLon = (lon2 - lon1) * DEG_TO_RAD;
  double a = sin(dLat/2)*sin(dLat/2)
           + cos(lat1*DEG_TO_RAD)*cos(lat2*DEG_TO_RAD)*sin(dLon/2)*sin(dLon/2);
  double c = 2*atan2(sqrt(a), sqrt(1-a));
  return R * c;
}

void wifiEnsureConnected() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(250);
  }

  Serial.println(WiFi.status() == WL_CONNECTED ? "[WIFI] connected" : "[WIFI] failed");
}

void applyEngineState(bool on) {
  engineOn = on;
  int offLevel = relayIsActiveLow() ? HIGH : LOW;
  digitalWrite(RELAY_PIN, on ? RELAY_ACTIVE_LEVEL : offLevel);
  Serial.printf("[ENGINE] %s\n", engineOn ? "ON" : "OFF");
}

// engine command from server
bool parseDesiredEngine(const String& resp, bool &outDesiredOn) {
  String s = resp;
  s.trim();
  s.toUpperCase();

  // JSON {"engine_on":true/false}
  if (s.indexOf("ENGINE_ON") >= 0) {
    if (s.indexOf("TRUE")  >= 0) { outDesiredOn = true;  return true; }
    if (s.indexOf("FALSE") >= 0) { outDesiredOn = false; return true; }
  }
  // Plain text
  if (s == "ON")  { outDesiredOn = true;  return true; }
  if (s == "OFF") { outDesiredOn = false; return true; }

  return false;
}

void pollEngineCommand() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  http.begin(ENGINE_CMD_URL);

  int code = http.GET();
  if (code > 0) {
    String resp = http.getString();
    bool cmd;
    if (parseDesiredEngine(resp, cmd)) {
      desiredEngineOn = cmd;
      if (desiredEngineOn != engineOn) applyEngineState(desiredEngineOn);
      Serial.printf("[ENGINE CMD] %d desired=%s\n", code, desiredEngineOn ? "ON" : "OFF");
    } else {
      Serial.printf("[ENGINE CMD] %d unknown body: %s\n", code, resp.c_str());
    }
  } else {
    Serial.printf("[ENGINE CMD ERR] %d -> %s\n", code, http.errorToString(code).c_str());
  }

  http.end();
}

FiltOut getFiltered() {
  FiltOut out{false, 0, 0, 0, 0, 99.0f};
  if (!gps.location.isValid()) return out;

  int sats  = gps.satellites.isValid() ? (int)gps.satellites.value() : 0;
  float hdop = gps.hdop.isValid() ? gps.hdop.hdop() : 99.0f;

  double lat = gps.location.lat();
  double lon = gps.location.lng();

  if (isnan(lastLatFiltered)) {
    lastLatFiltered = lat;
    lastLonFiltered = lon;
  }

  // Quality gate- if bad, hold last position
  if (sats < MIN_SATS || hdop > MAX_HDOP) {
    out.valid = true;
    out.lat = lastLatFiltered;
    out.lon = lastLonFiltered;
    out.speedKph = 0;
    out.sats = sats;
    out.hdop = hdop;
    return out;
  }

  // Deadband
  double dist = haversineMeters(lastLatFiltered, lastLonFiltered, lat, lon);
  if (dist <= MOVE_DEADBAND_M) {
    lat = lastLatFiltered;
    lon = lastLonFiltered;
  } else {
    lastLatFiltered = lat;
    lastLonFiltered = lon;
  }

  // Speed clamp + EMA
  float sp = gps.speed.isValid() ? gps.speed.kmph() : 0.0f;
  if (sp <= SPEED_CLAMP_KPH) sp = 0.0f;
  speedEMA = EMA_ALPHA * sp + (1.0f - EMA_ALPHA) * speedEMA;

  out.valid = true;
  out.lat = lat;
  out.lon = lon;
  out.speedKph = speedEMA;
  out.sats = sats;
  out.hdop = hdop;
  return out;
}

// OLED
void oledDraw() {
  FiltOut fo = getFiltered();

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tr);

  u8g2.setDrawColor(1);
  u8g2.drawBox(0, 0, 128, 14);
  u8g2.setDrawColor(0);
  u8g2.setCursor(2, 11);  u8g2.print("ID:"); u8g2.print(DEVICE_ID);
  u8g2.setCursor(64, 11); u8g2.print(engineOn ? "ENG:ON" : "ENG:OFF");
  u8g2.setDrawColor(1);

  // Status line (POST, WiFi)
  u8g2.setCursor(0, 26);
  if (millis() - lastHttpMillis <= STATUS_SHOW_MS && lastHttpCode != 0) {
    if (lastHttpCode == 200 || lastHttpCode == 201 || lastHttpCode == 204) {
      u8g2.print("Sending Data("); u8g2.print(lastHttpCode); u8g2.print(")");
    } else {
      u8g2.print("POST FAIL ("); u8g2.print(lastHttpCode); u8g2.print(")");
    }
  } else {
    u8g2.print(WiFi.status() == WL_CONNECTED ? "WiFi Connected" : "WiFi FAIL");
  }

  // GPS info
  if (fo.valid) {
    u8g2.setCursor(0, 40);
    u8g2.print("Lat:"); u8g2.print(fo.lat, 6);

    u8g2.setCursor(0, 52);
    u8g2.print("Lon:"); u8g2.print(fo.lon, 6);

    u8g2.setCursor(0, 64);
    u8g2.print("Speed:"); u8g2.print(fo.speedKph, 1); u8g2.print("k ");
    u8g2.print("Sate:"); u8g2.print(fo.sats);
  } else {
    u8g2.setCursor(0, 52);
    u8g2.print("Waiting GPS fix...");
  }

  u8g2.sendBuffer();
}

// POST GPS
void postIfReady() {
  if (WiFi.status() != WL_CONNECTED) return;

  FiltOut fo = getFiltered();
  if (!fo.valid) return;

  HTTPClient http;
  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");

  String payload = "{";
  payload += "\"device_id\":\"" + String(DEVICE_ID) + "\"";
  payload += ",\"lat\":" + String(fo.lat, 6);
  payload += ",\"lon\":" + String(fo.lon, 6);
  payload += ",\"speed_kph\":" + String(fo.speedKph, 1);
  payload += ",\"sats\":" + String(fo.sats);
  payload += ",\"hdop\":" + String(fo.hdop, 1);
  payload += ",\"engine_on\":" + String(engineOn ? "true" : "false");
  payload += "}";

  int code = http.POST(payload);
  lastHttpCode = code;
  lastHttpMillis = millis();

  if (code > 0) {
    Serial.printf("[POST] HTTP %d\n", code);
  } else {
    Serial.printf("[POST ERR] %d -> %s\n", code, http.errorToString(code).c_str());
  }

  http.end();
}

// Setup and Loop
void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(RELAY_PIN, OUTPUT);
  applyEngineState(true); // default ON

  u8g2.begin();
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tr);
  u8g2.drawStr(0, 12, "Booting...");
  u8g2.sendBuffer();

  GPSserial.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

  wifiEnsureConnected();
}

void loop() {
  while (GPSserial.available()) {
    gps.encode(GPSserial.read());
  }

  unsigned long now = millis();

  if (now - lastOled >= OLED_INTERVAL_MS) {
    lastOled = now;
    oledDraw();
  }

  static unsigned long lastWi = 0;
  if (now - lastWi >= 5000) {
    lastWi = now;
    wifiEnsureConnected();
  }

  if (now - lastEnginePoll >= ENGINE_POLL_MS) {
    lastEnginePoll = now;
    pollEngineCommand();
  }

  if (now - lastPost >= POST_INTERVAL_MS) {
    lastPost = now;
    postIfReady();
  }
}
