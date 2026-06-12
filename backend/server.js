import express from "express";
import cors from "cors";

const app = express();
app.use(cors());
app.use(express.json({ limit: "256kb" }));

const PORT = process.env.PORT || 3000;

const desiredEngine = new Map(); // device_id -> { engine_on:boolean, updated_at:string }

// ESP32 sends this (latest gps + actual engine state)
const latestGps = new Map();     // device_id -> { device_id, lat, lon, server_ts, engine_on }

const historyById = new Map();   
const HISTORY_SIZE = Number(process.env.HISTORY_SIZE || 500);

function isFiniteNumber(x) {
  return typeof x === "number" && Number.isFinite(x);
}

function getDesired(device_id) {
  // Default desired command = ON
  return desiredEngine.get(device_id) || { engine_on: true, updated_at: null };
}

// Routes

// Home
app.get("/", (_req, res) => {
  res.send("Simple GPS + Engine backend running");
});

// ESP32 -> POST /gps  (send gps + actual engine state)
app.post("/gps", (req, res) => {
  const p = req.body || {};
  const device_id = String(p.device_id || "").trim();
  if (!device_id) return res.status(400).json({ error: "device_id required" });

  const lat = Number(p.lat);
  const lon = Number(p.lon);
  if (!Number.isFinite(lat) || lat < -90 || lat > 90) {
    return res.status(400).json({ error: "Invalid lat" });
  }
  if (!Number.isFinite(lon) || lon < -180 || lon > 180) {
    return res.status(400).json({ error: "Invalid lon" });
  }

  const server_ts = new Date().toISOString();

  // Actual engine state from ESP32 (true/false)
  const engine_on = typeof p.engine_on === "boolean" ? p.engine_on : null;

  const point = {
    device_id,
    lat,
    lon,
    server_ts,
    engine_on, 

    // Optional fields (if ESP32 sends them)
    speed_kph: isFiniteNumber(p.speed_kph) ? p.speed_kph : null,
    sats: isFiniteNumber(p.sats) ? p.sats : null,
    course_deg: isFiniteNumber(p.course_deg) ? p.course_deg : null,
    alt_m: isFiniteNumber(p.alt_m) ? p.alt_m : null,
    hdop: isFiniteNumber(p.hdop) ? p.hdop : null,
    utc_ts: p.utc_ts || null,
    local_ts: p.local_ts || null,
    tz: p.tz || null,
    utc_offset_sec: isFiniteNumber(p.utc_offset_sec) ? p.utc_offset_sec : null,
  };

  latestGps.set(device_id, point);

  // history (optional)
  const arr = historyById.get(device_id) || [];
  arr.push(point);
  while (arr.length > HISTORY_SIZE) arr.shift();
  historyById.set(device_id, arr);

  res.json({ ok: true });
});

// Frontend -> POST /engine  
app.post("/engine", (req, res) => {
  const b = req.body || {};
  const device_id = String(b.device_id || "").trim();
  if (!device_id) return res.status(400).json({ error: "device_id required" });

  if (typeof b.engine_on !== "boolean") {
    return res.status(400).json({ error: "engine_on must be true/false" });
  }

  const updated_at = new Date().toISOString();
  desiredEngine.set(device_id, { engine_on: b.engine_on, updated_at });

  res.json({ ok: true, device_id, engine_on: b.engine_on, updated_at });
});

//ESP32 -> GET /engine?device_id=bus01
app.get("/engine", (req, res) => {
  const device_id = String(req.query.device_id || "").trim();
  if (!device_id) return res.status(400).json({ error: "device_id required" });

  const cmd = getDesired(device_id);
  res.json({ device_id, engine_on: !!cmd.engine_on, updated_at: cmd.updated_at });
});

// Frontend -> GET /status?device_id=bus01
app.get("/status", (req, res) => {
  const device_id = String(req.query.device_id || "").trim();
  if (!device_id) return res.status(400).json({ error: "device_id required" });

  const cmd = getDesired(device_id);
  const gps = latestGps.get(device_id) || null;

  res.json({
    device_id,
    desired_engine_on: !!cmd.engine_on,
    desired_updated_at: cmd.updated_at,
    actual_engine_on: gps ? gps.engine_on : null,
    last_gps: gps,
  });
});

// 5) GET /devices  (list all devices with last gps + desired/actual engine)
app.get("/devices", (_req, res) => {
  const out = [];
  for (const [device_id, p] of latestGps.entries()) {
    const cmd = getDesired(device_id);
    out.push({
      device_id,
      lat: p.lat,
      lon: p.lon,
      last_ts: p.server_ts,
      actual_engine_on: p.engine_on ?? null,
      desired_engine_on: !!cmd.engine_on,
    });
  }
  out.sort((a, b) => a.device_id.localeCompare(b.device_id));
  res.json(out);
});

// 6) GET /data?device_id=bus01 (latest point)
app.get("/data", (req, res) => {
  const device_id = String(req.query.device_id || "").trim();
  if (!device_id) return res.json({});
  res.json(latestGps.get(device_id) || {});
});

// 7) GET /history?device_id=bus01 (history list)
app.get("/history", (req, res) => {
  const device_id = String(req.query.device_id || "").trim();
  res.json(historyById.get(device_id) || []);
});

app.listen(PORT, () => console.log(`Listening on ${PORT}`));
