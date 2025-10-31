import 'dotenv/config';
import express from 'express';
import helmet from 'helmet';
import cors from 'cors';
import path from 'path';
import { fileURLToPath } from 'url';

const app = express();
app.use(helmet());
app.use(cors());
app.use(express.json({ limit: '256kb' }));

const PORT = process.env.PORT || 3000;
const AUTH_TOKEN = process.env.AUTH_TOKEN || '';
const HISTORY_SIZE = parseInt(process.env.HISTORY_SIZE || '500', 10);

// in-memory store
let latestById = new Map();   // device_id => point
let historyById = new Map();  // device_id => [points]
const sseClients = new Map(); // device_id => Set(res)

// auth middleware
function auth(req, res, next) {
  if (!AUTH_TOKEN) return next();
  const hdr = req.headers['authorization'] || '';
  const token = hdr.startsWith('Bearer ') ? hdr.slice(7) : '';
  if (token === AUTH_TOKEN) return next();
  return res.status(401).json({ error: 'Unauthorized' });
}

// tiny validators
const fnum = (x) => typeof x === 'number' && isFinite(x);
function validPayload(p) {
  if (!p) return false;
  if (!fnum(p.lat) || p.lat < -90 || p.lat > 90) return false;
  if (!fnum(p.lon) || p.lon < -180 || p.lon > 180) return false;
  return true;
}

// POST /gps (from ESP32)
app.post('/gps', auth, (req, res) => {
  const p = req.body;
  if (!validPayload(p)) return res.status(400).json({ error: 'Invalid payload' });

  const now = new Date().toISOString();
  const point = {
    device_id : String(p.device_id || 'unknown'),
    lat       : p.lat,
    lon       : p.lon,
    speed_kph : fnum(p.speed_kph) ? p.speed_kph : null,
    course_deg: fnum(p.course_deg) ? p.course_deg : null,
    alt_m     : fnum(p.alt_m) ? p.alt_m : null,
    hdop      : fnum(p.hdop) ? p.hdop : null,
    sats      : fnum(p.sats) ? p.sats : null,
    age_ms    : fnum(p.age_ms) ? p.age_ms : null,
    utc_ts    : p.utc_ts || null,
    server_ts : now
  };

  // latest
  latestById.set(point.device_id, point);

  // history ring buffer
  const arr = historyById.get(point.device_id) || [];
  arr.push(point);
  while (arr.length > HISTORY_SIZE) arr.shift();
  historyById.set(point.device_id, arr);

  // SSE notify
  const set = sseClients.get(point.device_id);
  if (set) {
    const payload = `event: ${point.device_id}\ndata: ${JSON.stringify(point)}\n\n`;
    for (const res of set) res.write(payload);
  }

  res.json({ ok: true });
});

// GET /devices
app.get('/devices', auth, (_req, res) => {
  const out = [];
  for (const [id, p] of latestById.entries()) {
    out.push({ device_id: id, lat: p.lat, lon: p.lon, last_ts: p.server_ts });
  }
  out.sort((a,b)=>a.device_id.localeCompare(b.device_id));
  res.json(out);
});

// GET /data?device_id=bus01
app.get('/data', auth, (req, res) => {
  const id = String(req.query.device_id || '');
  if (!id) return res.json({});
  res.json(latestById.get(id) || {});
});

// GET /history?device_id=bus01
app.get('/history', auth, (req, res) => {
  const id = String(req.query.device_id || '');
  res.json(historyById.get(id) || []);
});

// GET /live?device_id=bus01  (SSE)
app.get('/live', auth, (req, res) => {
  const id = String(req.query.device_id || '');
  if (!id) return res.status(400).end('device_id required');

  res.set({
    'Content-Type': 'text/event-stream',
    'Cache-Control': 'no-cache',
    'Connection': 'keep-alive',
  });
  res.flushHeaders();
  res.write(`: connected ${id}\n\n`);

  let set = sseClients.get(id);
  if (!set) { set = new Set(); sseClients.set(id, set); }
  set.add(res);

  req.on('close', () => {
    set.delete(res);
    if (set.size === 0) sseClients.delete(id);
  });
});

// (optional) homepage
const __dirname = path.dirname(fileURLToPath(import.meta.url));
app.get('/', (_req, res) => res.send('GPS backend up.'));

app.listen(PORT, () => console.log(`GPS backend listening on ${PORT}`));