# ESP32 Firmware (NEO-6M + SH1106 OLED)

- Board: ESP32 Dev Module
- Libraries: TinyGPS++, U8g2, WiFi, HTTPClient
- Pins:
  - GPS TX -> ESP32 GPIO16 (RX2)
  - GPS RX -> ESP32 GPIO17 (TX2)
  - OLED I2C: SDA=GPIO21, SCL=GPIO22, VCC=3.3V, GND=GND

Edit these in the sketch:
- ssid / password
- serverURL = "http://<SERVER_IP>:3000/gps"
- AUTH_TOKEN = "BCC2025"
- DEVICE_ID = "bus01" … "bus15"