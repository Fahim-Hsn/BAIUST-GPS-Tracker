#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <TinyGPS++.h>
#include <U8g2lib.h>

#define WIFI_SSID   "WFAF"
#define WIFI_PASS   "WFAF1212"

#define DEVICE_ID   "bus01" 
#define SERVER_URL  "http://172.104.160.132:3000/gps"
#define AUTH_TOKEN  "BCC2025"

// Dhaka offset
#define DHAKA_UTC_OFFSET_HRS 6

// GPS UART pins
#define GPS_RX_PIN 16   // ESP32 RX2 ← GPS TX
#define GPS_TX_PIN 17   // ESP32 TX2 → GPS RX (optional)

// Rates
#define POST_INTERVAL_MS 1000
#define OLED_INTERVAL_MS 1000

U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

TinyGPSPlus gps;
HardwareSerial GPSserial(2);

unsigned long lastPost = 0;
unsigned long lastOled = 0;

//filters
const int   MIN_SATS        = 5.0;    
const float MAX_HDOP        = 2.5;  
const float MOVE_DEADBAND_M = 1.0;  
const float SPEED_CLAMP_KPH = 5.0;  
const float EMA_ALPHA       = 0.40; 

double lastLatFiltered = NAN, lastLonFiltered = NAN;
float  speedEMA = 0.0f;

static inline String two(uint8_t v){ char b[3]; snprintf(b,sizeof(b),"%02u",v); return String(b); }

void drawSplash(const char* line1, const char* line2 = nullptr) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_9x18B_tr);
  u8g2.setCursor(0, 18); u8g2.print("GPS Tracker");
  u8g2.setFont(u8g2_font_6x12_tr);
  u8g2.setCursor(0, 36); u8g2.print(line1 ? line1 : "");
  if (line2) { u8g2.setCursor(0, 50); u8g2.print(line2); }
  u8g2.sendBuffer();
}

void wifiEnsureConnected() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  drawSplash("WiFi connecting...");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);
  drawSplash(WiFi.status()==WL_CONNECTED ? "WiFi OK" : "WiFi failed");
  delay(700);
}

double haversineMeters(double lat1,double lon1,double lat2,double lon2){
  const double R=6371000.0;
  double dLat=(lat2-lat1)*DEG_TO_RAD;
  double dLon=(lon2-lon1)*DEG_TO_RAD;
  double a=sin(dLat/2)*sin(dLat/2)+cos(lat1*DEG_TO_RAD)*cos(lat2*DEG_TO_RAD)*sin(dLon/2)*sin(dLon/2);
  double c=2*atan2(sqrt(a),sqrt(1-a));
  return R*c;
}

/* Dhaka local time string from GPS date/time */
String dhakaLocalISO() {
  if (!gps.date.isValid() || !gps.time.isValid()) return String("");
  int y=gps.date.year(), m=gps.date.month(), d=gps.date.day();
  int hh=gps.time.hour(), mm=gps.time.minute(), ss=gps.time.second();

  hh += DHAKA_UTC_OFFSET_HRS;
  while(hh>=24){ hh-=24; d+=1; }
  char buf[40];
  snprintf(buf,sizeof(buf),"%04d-%02d-%02d %02d:%02d:%02d +06:00", y,m,d,hh,mm,ss);
  return String(buf);
}

// Filter current reading
struct FiltOut {
  bool  valid;
  double lat, lon;
  float speedKph;
};
FiltOut filterReading() {
  FiltOut out{false,0,0,0};
  if(!gps.location.isValid()) return out;

  // sats/hdop gate
  int sats = gps.satellites.isValid() ? gps.satellites.value() : 0;
  float hdop = gps.hdop.isValid() ? gps.hdop.hdop() : 99.0f;

  double lat = gps.location.lat();
  double lon = gps.location.lng();

  if(isnan(lastLatFiltered)){ lastLatFiltered=lat; lastLonFiltered=lon; }

  if(sats < MIN_SATS || hdop > MAX_HDOP){
    out.valid=true; out.lat=lastLatFiltered; out.lon=lastLonFiltered; out.speedKph=0;
    return out;
  }

  // deadband
  double dist = haversineMeters(lastLatFiltered,lastLonFiltered,lat,lon);
  if(dist <= MOVE_DEADBAND_M){ lat=lastLatFiltered; lon=lastLonFiltered; }
  else { lastLatFiltered=lat; lastLonFiltered=lon; }

  float sp = gps.speed.isValid() ? gps.speed.kmph() : 0.0f;
  if(sp <= SPEED_CLAMP_KPH) sp=0.0f;
  speedEMA = EMA_ALPHA*sp + (1.0f-EMA_ALPHA)*speedEMA;

  out.valid=true; out.lat=lat; out.lon=lon; out.speedKph=speedEMA;
  return out;
}

/*================= OLED =================*/
void oledDraw() {
  FiltOut fo = filterReading();

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tr);

  // Header
  u8g2.setDrawColor(1); u8g2.drawBox(0,0,128,14);
  u8g2.setDrawColor(0);
  u8g2.setCursor(2,11); u8g2.print("ID:"); u8g2.print(DEVICE_ID);
  u8g2.setCursor(78,11); u8g2.print(WiFi.status()==WL_CONNECTED?"WiFi":"NoWiFi");
  u8g2.setDrawColor(1);

  if (fo.valid) {
    u8g2.setCursor(0,26); u8g2.print("Lat:"); u8g2.print(fo.lat,6);
    u8g2.setCursor(0,38); u8g2.print("Lon:"); u8g2.print(fo.lon,6);

    u8g2.setCursor(0,50); u8g2.print("Sats:");
    if (gps.satellites.isValid()) u8g2.print(gps.satellites.value()); else u8g2.print("-");

    u8g2.setCursor(64,50); u8g2.print("Spd:"); u8g2.print(fo.speedKph,1); u8g2.print("k");

    u8g2.setCursor(0,62); u8g2.print("Time:");
    if (gps.time.isValid()){
      int h = ((int)gps.time.hour() + DHAKA_UTC_OFFSET_HRS) % 24;
      u8g2.print(two(h)); u8g2.print(':'); u8g2.print(two(gps.time.minute())); u8g2.print(':'); u8g2.print(two(gps.time.second()));
    } else {
      u8g2.print("--:--:--");
    }

    // small heading dial
    if (gps.course.isValid()){
      float c=gps.course.deg(); int cx=118, cy=26;
      float rad=(c-90)*DEG_TO_RAD;
      int x2=cx+(int)(10*cos(rad)), y2=cy+(int)(10*sin(rad));
      u8g2.drawCircle(cx,cy,12,U8G2_DRAW_ALL); u8g2.drawLine(cx,cy,x2,y2);
    }
  } else {
    u8g2.setCursor(0,26); u8g2.print("GPS fix...");
    u8g2.setCursor(0,38); u8g2.print("Lon: -");
    u8g2.setCursor(0,50); u8g2.print("Sats: -   Spd: -");
    u8g2.setCursor(0,62); u8g2.print("Time: --:--:--");
  }

  u8g2.sendBuffer();
}

/*================= HTTP POST =================*/
void postIfReady() {
  if (WiFi.status() != WL_CONNECTED) return;

  FiltOut fo = filterReading();
  if (!fo.valid) return;

  HTTPClient http;
  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", String("Bearer ") + AUTH_TOKEN);

  String utc_ts="";
  if (gps.date.isValid() && gps.time.isValid()){
    char ts[40];
    snprintf(ts,sizeof(ts),"%04d-%02d-%02dT%02d:%02d:%02dZ",
      (int)gps.date.year(),(int)gps.date.month(),(int)gps.date.day(),
      (int)gps.time.hour(),(int)gps.time.minute(),(int)gps.time.second());
    utc_ts = String(ts);
  }
  String local_ts = dhakaLocalISO(); 
  String payload = "{";
  payload += "\"device_id\":\"" + String(DEVICE_ID) + "\"";
  payload += ",\"lat\":" + String(fo.lat,6);
  payload += ",\"lon\":" + String(fo.lon,6);
  payload += ",\"speed_kph\":" + String(fo.speedKph,1);

  if (gps.satellites.isValid()) payload += ",\"sats\":" + String(gps.satellites.value());
  if (gps.course.isValid())     payload += ",\"course_deg\":" + String(gps.course.deg(),1);
  if (gps.altitude.isValid())   payload += ",\"alt_m\":" + String(gps.altitude.meters(),1);
  if (gps.hdop.isValid())       payload += ",\"hdop\":" + String(gps.hdop.hdop(),1);

  if (utc_ts.length())   { payload += ",\"utc_ts\":\"" + utc_ts + "\""; }
  if (local_ts.length()) { payload += ",\"local_ts\":\"" + local_ts + "\""; }
  payload += ",\"utc_offset_sec\":21600";
  payload += ",\"tz\":\"Asia/Dhaka\"";

  payload += "}";

  int code = http.POST(payload);
  if (code > 0) Serial.printf("[HTTP %d] %s\n", code, http.getString().c_str());
  else          Serial.printf("[HTTP ERR] %s\n", http.errorToString(code).c_str());
  http.end();
}


void setup() {
  Serial.begin(115200);
  delay(200);

  u8g2.begin();
  drawSplash("Booting...");

  GPSserial.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  wifiEnsureConnected();
}

void loop() {
  while (GPSserial.available()) gps.encode(GPSserial.read());

  unsigned long now = millis();

  if (now - lastOled >= OLED_INTERVAL_MS) { lastOled = now; oledDraw(); }

  static unsigned long lastWi = 0;
  if (now - lastWi >= 5000) { lastWi = now; wifiEnsureConnected(); }

  if (now - lastPost >= POST_INTERVAL_MS) { lastPost = now; postIfReady(); }
}
