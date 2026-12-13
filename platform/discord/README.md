# Super Mario War as a Discord Activity

The web build played inside a Discord voice channel. Everyone who opens the
Activity in the same call is in the same game: the first one in hosts, the others join; anyone
who joins later takes a CPU's place, and anyone who leaves becomes a CPU again.

`server/server.js` is the whole server: it serves the game's files and is the relay the games play
through (WebSockets at `/relay`), with no dependencies beyond Node 18 or later. Inside Discord
the page also asks the player's Discord name (the `identify` scope), which needs the app's
client secret on the server.

## Build

1. The game, with Emscripten, into `build/discord` (`SMW_DISCORD` turns on this platform's code and
   copies `web/activity.html` next to the game):
   ```
   emcmake cmake -S . -B build/discord -G Ninja -DCMAKE_BUILD_TYPE=Release -DSMW_DISCORD=ON
   cmake --build build/discord --target smw
   ```
2. In `platform/discord/server`, once: `npm install`. Then `npm run build`: it bundles Discord's
   SDK into `build/discord/discord-sdk.js`.

The build packs a smaller copy of `data/` for the page to download (`pack_data.py`, run by the
build: about 25 MB instead of 58, and about 20 MB as the server sends it, gzipped). It leaves out
World mode's files (the Activity plays single games), recompresses the pictures losslessly, makes the
sound effects mono at 22 kHz and encodes the music again at about 100 kbps. It needs Python with
Pillow and numpy, and `soundfile` for the music (`pip install pillow numpy soundfile`; without
soundfile the music is copied as it is). The server sends the files gzipped, and a browser that has
them already gets "not modified": a second launch downloads nothing.

The files in this folder:

- `src`: the Activity's code (its lobby, its match settings' widgets, its keys, the relay's
  WebSocket network); the game's own code asks `platform::discordActivity` where it differs.
- `web/activity.html`: the page Discord opens.
- `server`: the server and relay (`server.js`), and the SDK's bundling.

## Try it outside Discord

```
node platform/discord/server/server.js build/discord --port 8765
```

Open `http://127.0.0.1:8765/activity.html?room=test&name=Mario` in two windows: both are in
room `test`. Without `?room=` everyone is in `default`.

## Put it on Discord

1. **Host the server** somewhere with HTTPS that Discord can reach, for example:
   - for trying it: a tunnel from this computer, e.g. `cloudflared tunnel --url http://localhost:8765`
     (it prints a `https://….trycloudflare.com` address; it changes every run);
   - to keep it up: any small Node host or VPS, running
     `node server.js path/to/web --host 0.0.0.0 --port $PORT` behind HTTPS.

   Upload `build/discord` (the game's files, `activity.html` and `discord-sdk.js`) and `server/server.js`.
2. **Create the app** at the Discord Developer Portal (Applications, New Application).
3. **OAuth2** page: copy the *Client ID* and reset/copy the *Client Secret*. Add a redirect,
   `https://127.0.0.1` (Discord wants one; the Activity doesn't use it).
4. On the server, set the environment variables `DISCORD_CLIENT_ID` and `DISCORD_CLIENT_SECRET`
   and restart it. Never put the secret in the page or in git.
5. **Activities > URL Mappings**: the root mapping, prefix `/`, target your server's host name
   without `https://` (e.g. `smw.example.com`).
6. **Activities > Settings**: enable Activities (and the platforms you want: desktop and web; the
   game needs a keyboard).
7. **Installation**: install the app to your server (or your account). While the app is
   unverified, only people listed under **App Testers** may be able to launch it: add your friends
   there if they can't.
8. In a voice channel, open the Activities launcher (the rocket) and pick the app.

The first time, Discord asks each player to let the app see their name; if they decline they
still play, under the game's default name.

## How it fits together

- Discord adds `frame_id` and `instance_id` to the page's address; the page uses the SDK's
  handshake, then the instance as the relay's room.
- Inside Discord every request goes through Discord's proxy as `/.proxy/...`; the server takes
  that prefix off, so the same server works in and out of Discord.
- The game keeps one WebSocket to the relay (`src/WebSocketTransport`); the rollback netplay runs over it as it does over UDP elsewhere.
