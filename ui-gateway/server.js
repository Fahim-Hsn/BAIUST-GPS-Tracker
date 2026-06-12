import 'dotenv/config';
import express from 'express';
import path from 'path';
import helmet from 'helmet';
import cors from 'cors';
import fetch from 'node-fetch';
import { fileURLToPath } from 'url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const app = express();

app.use(helmet());
app.use(cors());
app.use(express.json());

const PORT = process.env.PORT || 8080;
const BACKEND_BASE = process.env.BACKEND_BASE || 'http://127.0.0.1:3000';
const AUTH_TOKEN = process.env.AUTH_TOKEN || '';

// health
app.get('/health', (_req, res) => res.json({ ok: true, port: PORT }));

// serve UI
app.use(express.static(path.join(__dirname, 'public')));

// proxy endpoints (GET only for simplicity - devices, data, history, live)
app.get('/proxy/:path(*)', async (req, res) => {
  try {
    const url = `${BACKEND_BASE}/${req.params.path}${req._parsedUrl.search || ''}`;
    const r = await fetch(url, { headers: { 'Authorization': `Bearer ${AUTH_TOKEN}` } });
    res.status(r.status);

    // SSE passthrough
    if (req.params.path.startsWith('live')) {
      r.body.pipe(res);
    } else {
      const text = await r.text();
      res.send(text);
    }
  } catch (e) {
    res.status(502).json({ error: 'Bad gateway', detail: String(e) });
  }
});

// root
app.get('/', (_req, res) => res.sendFile(path.join(__dirname, 'public', 'index.html')));

app.listen(PORT, () => console.log(`UI Gateway listening on ${PORT}`));