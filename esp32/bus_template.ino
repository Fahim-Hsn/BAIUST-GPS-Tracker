#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <TinyGPS++.h>
#include <U8g2lib.h>

// Wi-Fi
const char* ssid     = "WFAF";
const char* password = "WFAF1212";

// Server / Token / Device
const char* serverURL  = "http://<SERVER_IP>:3000/gps"; // e.g. http://172.104.160.132:3000/gps
const char* AUTH_TOKEN = "BCC2025";
const char* DEVICE_ID  = "bus01"; // change per device

// OLED (1.3" SH1106 I2C)
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

// GPS
TinyGPSPlus gps;
HardwareSerial GPSserial(2); // RX=16, TX=17

unsigned long lastDisplayMillis = 0;
unsigned long lastSendMillis = 0;

void setup(){
  Serial.begin(115200);
  delay(100);

  u8g2.begin();
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_ncenB08_tr);
  u8g2.drawStr(0, 12, "Booting..."); u8g2.sendBuffer();

  GPSserial.begin(9600, SERIAL_8N1, 16, 17);

  WiFi.begin(ssid, password);
  u8g2.clearBuffer(); u8g2.drawStr(0,12,"WiFi connecting..."); u8g2.sendBuffer();
  unsigned long t0 = millis();
  while (WiFi.status()!=WL_CONNECTED && millis()-t0<15000){ delay(300); Serial.print("."); }

  u8g2.clearBuffer();
  if (WiFi.status()==WL_CONNECTED){ u8g2.drawStr(0,12,"WiFi OK"); u8g2.setCursor(0,28); u8g2.print("IP: "); u8g2.print(WiFi.localIP()); }
  else { u8g2.drawStr(0,12,"WiFi FAIL"); }
  u8g2.sendBuffer(); delay(1200);
}

void loop(){
  while(GPSserial.available()) gps.encode(GPSserial.read());

  unsigned long now = millis();

  if (now - lastDisplayMillis > 1000){
    lastDisplayMillis = now;
    drawOLED();
  }

  if (now - lastSendMillis > 2000){
    lastSendMillis = now;
    if (WiFi.status()==WL_CONNECTED && gps.location.isValid()){
      postPoint();
    }
  }
}

void drawOLED(){
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_ncenB08_tr);
  if (gps.location.isValid()){
    char latbuf[32], lonbuf[32], satbuf[18], timebuf[22], spdbuf[18];
    snprintf(latbuf,sizeof(latbuf),"Lat: %.6f", gps.location.lat());
    snprintf(lonbuf,sizeof(lonbuf),"Lon: %.6f", gps.location.lng());
    snprintf(satbuf,sizeof(satbuf),"Sats: %u", gps.satellites.value());
    double sp = gps.speed.kmph(); snprintf(spdbuf,sizeof(spdbuf),"Spd: %.1f", sp);
    if (gps.time.isValid()){
      int hourDhaka = (gps.time.hour()+6)%24;
      snprintf(timebuf,sizeof(timebuf),"Time: %02d:%02d:%02d", hourDhaka, gps.time.minute(), gps.time.second());
    } else snprintf(timebuf,sizeof(timebuf),"Time: --:--:--");
    u8g2.drawStr(0,12,latbuf); u8g2.drawStr(0,28,lonbuf);
    u8g2.drawStr(0,44,satbuf); u8g2.drawStr(0,60,spdbuf);
    // u8g2.drawStr(64,60,timebuf); // optional
  } else {
    u8g2.drawStr(0,24,"Waiting for GPS fix...");
  }
  u8g2.sendBuffer();
}

void postPoint(){
  HTTPClient http; http.begin(serverURL);
  http.addHeader("Content-Type","application/json");
  http.addHeader("Authorization", String("Bearer ") + AUTH_TOKEN);

  String utc_ts = "null";
  if (gps.date.isValid() && gps.time.isValid()){
    char ts[32];
    snprintf(ts,sizeof(ts),"%04d-%02d-%02dT%02d:%02d:%02dZ",
      (int)gps.date.year(), (int)gps.date.month(), (int)gps.date.day(),
      (int)gps.time.hour(), (int)gps.time.minute(), (int)gps.time.second());
    utc_ts = "\"" + String(ts) + "\"";
  }

  String payload = "{";
  payload += "\"device_id\":\""+String(DEVICE_ID)+"\",";
  payload += "\"lat\":"+String(gps.location.lat(),6)+",";
  payload += "\"lon\":"+String(gps.location.lng(),6)+",";
  payload += "\"speed_kph\":"+String(gps.speed.kmph(),2)+",";
  payload += "\"sats\":"+String(gps.satellites.value())+",";
  payload += "\"utc_ts\":"+utc_ts;
  payload += "}";

  int code = http.POST(payload);
  Serial.printf("POST -> %d\n", code);
  if (code>0) Serial.println(http.getString());
  http.end();
}