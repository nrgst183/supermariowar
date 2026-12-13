#!/usr/bin/env node
// The Discord Activity's server: serves the web build (its folder: the first argument, default
// build/discord) and is the relay its games play through (WebSockets at /relay; see
// src/smw/rollback/WebSocketTransport.h for the protocol). No dependencies: Node 18 or later.
//
//   node platform/discord/server/server.js [web folder] [--port 8765] [--host 127.0.0.1]
//
// A room is a Discord Activity's instance (?room= on /relay): the games in it see each other.
//
// For Discord (the Developer Portal's app; see README.md): DISCORD_CLIENT_ID and
// DISCORD_CLIENT_SECRET in the environment. The page gets the client id from /api/config, and
// /api/token trades the code of Discord's authorize for a token (the secret stays here), for the
// player's Discord name. Discord's proxy may put /.proxy before every path: it's taken off.

'use strict';

const http = require('http');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const zlib = require('zlib');

const args = process.argv.slice(2);
function option(name, fallback) {
  const i = args.indexOf(name);
  if (i < 0) return fallback;
  const value = args[i + 1];
  args.splice(i, 2);
  return value;
}
const port = Number(option('--port', process.env.PORT || 8765));
const host = option('--host', '127.0.0.1');
const root = path.resolve(args[0] || path.join(__dirname, '..', '..', '..', 'build', 'discord'));
const clientId = process.env.DISCORD_CLIENT_ID || '';
const clientSecret = process.env.DISCORD_CLIENT_SECRET || '';

// The path asked for, without Discord's proxy prefix
function pathOf(req) {
  const url = new URL(req.url, 'http://x');
  let name = url.pathname;
  if (name === '/.proxy' || name.startsWith('/.proxy/')) name = name.slice(7) || '/';
  return { url, name };
}

function sendJson(res, status, value) {
  const body = JSON.stringify(value);
  res.writeHead(status, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' }).end(body);
}

// ---- Discord: the client id, and the code of an authorize traded for a token
function api(req, res, name) {
  if (name === '/api/config') {
    sendJson(res, 200, { clientId });
    return;
  }
  if (name === '/api/token' && req.method === 'POST') {
    let body = '';
    req.on('data', (chunk) => { body += chunk; if (body.length > 4096) req.destroy(); });
    req.on('end', async () => {
      let code = '';
      try { code = String(JSON.parse(body).code || ''); } catch { /* bad body */ }
      if (!code || !clientId || !clientSecret) {
        sendJson(res, 400, { error: clientSecret ? 'no code' : 'the server has no DISCORD_CLIENT_SECRET' });
        return;
      }
      try {
        const answer = await fetch('https://discord.com/api/oauth2/token', {
          method: 'POST',
          headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
          body: new URLSearchParams({ client_id: clientId, client_secret: clientSecret, grant_type: 'authorization_code', code }),
        });
        const data = await answer.json();
        if (!answer.ok || !data.access_token) {
          console.log(`token: Discord said ${answer.status}`);
          sendJson(res, 502, { error: 'Discord refused the code' });
          return;
        }
        sendJson(res, 200, { access_token: data.access_token });
      } catch (err) {
        console.log(`token: ${err.message}`);
        sendJson(res, 502, { error: 'could not reach Discord' });
      }
    });
    return;
  }
  sendJson(res, 404, { error: 'not found' });
}

const types = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.wasm': 'application/wasm',
  '.data': 'application/octet-stream',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
  '.json': 'application/json',
};

// ---- the files

const server = http.createServer((req, res) => {
  let { name } = pathOf(req);
  if (name.startsWith('/api/')) {
    api(req, res, name);
    return;
  }
  try { name = decodeURIComponent(name); } catch { res.writeHead(400).end(); return; }
  if (name === '/') name = '/activity.html';
  const file = path.join(root, path.normalize(name));
  if (!file.startsWith(root + path.sep)) {
    res.writeHead(403).end();
    return;
  }
  fs.stat(file, (err, stat) => {
    if (err || !stat.isFile()) {
      res.writeHead(404, { 'Content-Type': 'text/plain' }).end('not found');
      return;
    }
    //(the browser's copy, if it's still this one: nothing to send again)
    const etag = `"${stat.size.toString(16)}-${Math.floor(stat.mtimeMs).toString(16)}"`;
    const headers = {
      'Content-Type': types[path.extname(file)] || 'application/octet-stream',
      'Cache-Control': 'no-cache',
      'ETag': etag,
      'Vary': 'Accept-Encoding',
    };
    if (req.headers['if-none-match'] === etag) {
      res.writeHead(304, headers).end();
      return;
    }
    //The game's big files gzipped (made once, kept); the data without a length, so the page's loader
    //counts its progress against the data's real size
    if (compressible.has(path.extname(file)) && /\bgzip\b/.test(req.headers['accept-encoding'] || '')) {
      gzipped(file, stat).then((body) => {
        headers['Content-Encoding'] = 'gzip';
        if (path.extname(file) !== '.data')
          headers['Content-Length'] = body.length;
        res.writeHead(200, headers);
        res.end(body);
      }, () => {
        res.writeHead(500).end();
      });
      return;
    }
    headers['Content-Length'] = stat.size;
    res.writeHead(200, headers);
    fs.createReadStream(file).pipe(res);
  });
});

// ---- the game's files gzipped, each once (again if the file changes)
const compressible = new Set(['.data', '.wasm', '.js', '.html']);
const gzipCache = new Map();    // path -> { key, body: Promise<Buffer> }

function gzipped(file, stat) {
  const key = `${stat.size}-${stat.mtimeMs}`;
  const cached = gzipCache.get(file);
  if (cached && cached.key === key)
    return cached.body;
  const body = fs.promises.readFile(file).then((data) => new Promise((resolve, reject) => {
    const started = Date.now();
    zlib.gzip(data, { level: 9 }, (err, out) => {
      if (err) { reject(err); return; }
      if (data.length > 1048576)
        console.log(`gzipped ${path.basename(file)}: ${(data.length / 1048576).toFixed(1)} MB -> ${(out.length / 1048576).toFixed(1)} MB (${Date.now() - started} ms)`);
      resolve(out);
    });
  }));
  body.catch(() => gzipCache.delete(file));
  gzipCache.set(file, { key, body });
  return body;
}

// ---- the relay

const rooms = new Map();    // room name -> { nextId, members: Map id -> client, host }

function u32(v) {
  const b = Buffer.alloc(4);
  b.writeUInt32LE(v >>> 0);
  return b;
}

function sendFrame(client, payload) {
  if (client.closed) return;
  const n = payload.length;
  const header = n < 126 ? Buffer.from([0x82, n])
               : n < 65536 ? Buffer.from([0x82, 126, n >> 8, n & 255])
               : Buffer.concat([Buffer.from([0x82, 127, 0, 0, 0, 0]), (() => { const b = Buffer.alloc(4); b.writeUInt32BE(n); return b; })()]);
  client.socket.write(Buffer.concat([header, payload]));
}

function broadcast(room, payload, except) {
  for (const [id, member] of room.members)
    if (id !== except) sendFrame(member, payload);
}

function onMessage(client, data) {
  const room = client.room;
  if (data.length < 1) return;
  if (data[0] === 0x54 /* T */ && data.length >= 5) {
    const to = data.readUInt32LE(1);
    const target = room.members.get(to);
    if (target) sendFrame(target, Buffer.concat([Buffer.from('F'), u32(client.id), data.subarray(5)]));
    else sendFrame(client, Buffer.concat([Buffer.from('L'), u32(to)]));
  } else if (data[0] === 0x48 /* H */) {
    // The first claim wins; a later one is told who hosts
    if (!room.host || !room.members.has(room.host)) {
      room.host = client.id;
      broadcast(room, Buffer.concat([Buffer.from('H'), u32(room.host)]));
      console.log(`room ${room.name}: ${client.id} hosts`);
    } else if (room.host !== client.id) {
      sendFrame(client, Buffer.concat([Buffer.from('H'), u32(room.host)]));
    }
  }
}

function leave(client) {
  if (client.closed) return;
  client.closed = true;
  const room = client.room;
  room.members.delete(client.id);
  console.log(`room ${room.name}: ${client.id} left (${room.members.size} in)`);
  broadcast(room, Buffer.concat([Buffer.from('L'), u32(client.id)]));
  if (room.host === client.id) {
    room.host = 0;
    broadcast(room, Buffer.concat([Buffer.from('H'), u32(0)]));
  }
  if (room.members.size === 0) rooms.delete(room.name);
  client.socket.destroy();
}

server.on('upgrade', (req, socket) => {
  const { url, name: wsPath } = pathOf(req);
  const key = req.headers['sec-websocket-key'];
  if (wsPath !== '/relay' || !key) {
    socket.end('HTTP/1.1 404 Not Found\r\n\r\n');
    return;
  }
  const accept = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
  socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n' +
               `Sec-WebSocket-Accept: ${accept}\r\n\r\n`);
  socket.setNoDelay(true);

  const name = (url.searchParams.get('room') || 'default').slice(0, 128);
  let room = rooms.get(name);
  if (!room) {
    room = { name, nextId: 0, members: new Map(), host: 0 };
    rooms.set(name, room);
  }
  const client = { id: ++room.nextId, room, socket, closed: false };
  const others = room.members.size;
  room.members.set(client.id, client);
  console.log(`room ${name}: ${client.id} joined (${room.members.size} in, host ${room.host})`);
  sendFrame(client, Buffer.concat([Buffer.from('W'), u32(client.id), u32(room.host), u32(others)]));

  // The frames: masked from the browser; a message may come in pieces (continuation frames)
  let buffer = Buffer.alloc(0);
  let pieces = [];
  socket.on('data', (chunk) => {
    buffer = Buffer.concat([buffer, chunk]);
    for (;;) {
      if (buffer.length < 2) return;
      const fin = buffer[0] & 0x80, opcode = buffer[0] & 0x0f;
      const masked = buffer[1] & 0x80;
      let length = buffer[1] & 0x7f, offset = 2;
      if (length === 126) {
        if (buffer.length < 4) return;
        length = buffer.readUInt16BE(2);
        offset = 4;
      } else if (length === 127) {
        if (buffer.length < 10) return;
        length = Number(buffer.readBigUInt64BE(2));
        offset = 10;
      }
      if (length > 1 << 24) { leave(client); return; }
      const maskAt = offset;
      if (masked) offset += 4;
      if (buffer.length < offset + length) return;
      const payload = Buffer.from(buffer.subarray(offset, offset + length));
      if (masked)
        for (let i = 0; i < payload.length; i++) payload[i] ^= buffer[maskAt + (i & 3)];
      buffer = buffer.subarray(offset + length);

      if (opcode === 0x8) { leave(client); return; }                       // close
      if (opcode === 0x9) {                                               // ping: pong
        socket.write(Buffer.concat([Buffer.from([0x8a, payload.length]), payload]));
        continue;
      }
      if (opcode === 0xa) continue;                                       // pong
      pieces.push(payload);
      if (fin) {
        const message = pieces.length === 1 ? pieces[0] : Buffer.concat(pieces);
        pieces = [];
        onMessage(client, message);
      }
    }
  });
  socket.on('close', () => leave(client));
  socket.on('error', () => leave(client));
});

server.listen(port, host, () => {
  //(the big ones gzipped now, not when the first player waits)
  for (const name of ['smw.data', 'smw.wasm', 'smw.js'])
    fs.stat(path.join(root, name), (err, stat) => { if (!err) gzipped(path.join(root, name), stat); });
  console.log(`serving ${root} at http://${host}:${port}/ (the relay: ws://${host}:${port}/relay)`);
  if (!clientId || !clientSecret)
    console.log('no DISCORD_CLIENT_ID / DISCORD_CLIENT_SECRET: in Discord, players get no Discord names');
});
