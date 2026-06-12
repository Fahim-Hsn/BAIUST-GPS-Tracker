# Real-time Bus Tracker (ESP32 + Node/Express + Leaflet UI)

A production-ready, token-protected GPS tracker stack:

- **ESP32** + **u-blox NEO-6M** + **SH1106 OLED (I²C)**
- **Backend (Express)** with **SSE** for live updates
- **UI Gateway (Express)** proxy that hides the token from public frontend
- **Frontend** (Leaflet, Tailwind) for selecting up to 15 buses (bus01…bus15)

## Live Data Flow

ESP32 → HTTP POST `/gps` → Backend stores `latest` + `history` → SSE `/live?device_id=...` → UI Gateway `/proxy/*` → Browser UI.

---

## Quick Start (Ubuntu server)

```bash
# SSH
ssh root@<SERVER_IP>

# Backend
cd /opt && git clone https://github.com/<you>/realtime-bus-tracker.git
cd realtime-bus-tracker/backend
cp .env.example .env
# edit PORT, AUTH_TOKEN, HISTORY_SIZE
npm install --production
pm2 start server.js --name gps-backend
pm2 save

# UI Gateway
cd ../ui-gateway
cp .env.example .env
# BACKEND_BASE=http://127.0.0.1:3000
npm install --production
pm2 start server.js --name ui-gateway
pm2 save

# Firewall
ufw allow 8080/tcp
ufw deny 3000/tcp   # optional: keep backend private

# Health
curl http://127.0.0.1:8080/health
curl http://127.0.0.1:8080/proxy/devices