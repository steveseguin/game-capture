// Run against a packaged Windows app. Receive native Chunkcast media on
// loopback and decode it with the bundled FFmpeg. No hosted broadcast.
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { once } = require('node:events');
const { WebSocketServer } = require('ws');

async function main() {
  const [exe, reports] = process.argv.slice(2);
  const app = path.resolve(exe);
  const root = path.dirname(app);
  const output = fs.mkdtempSync(path.resolve(reports) + path.sep);
  console.log(output);
  const source = spawn('python', [path.join(__dirname, 'six-channel-source.py')], { windowsHide: true });
  try {
    assert.match(String((await once(source.stdout, 'data'))[0]), /SIX_CHANNEL_SOURCE_READY/);
    for (const audio of [true, false]) for (const fresh of [true, false]) {
      const server = new WebSocketServer({ host: '127.0.0.1', port: 0 });
      await once(server, 'listening');
      try {
        const chunks = [];
        let header;
        server.on('connection', ws => {
          const send = data => ws.send(Buffer.concat([Buffer.of(5), Buffer.from(JSON.stringify(data))]));
          send({ type: 'welcome', peerId: 'local' });
          send({ type: 'relay-ingest', demand: true, activeRelaySeeders: 1 });
          ws.on('message', data => {
            if (data[0] === 0) header = JSON.parse(data.subarray(1));
            if (data[0] === 1) chunks.push(data.subarray(1));
            if (data[0] === 2) ws.send(Buffer.from([3, 1, 0, 0, 0, 0, 0, 0, 0, 0]));
          });
        });
        const file = path.join(output, (audio ? 'audio' : 'video') + (fresh ? '-fresh' : ''));
        const fd = fs.openSync(file + '.log', 'w');
        const proc = spawn(app, ['--headless', '--source=window', '--window=Game Capture Six Channel Source',
          '--audio-source=selected-window', '--resolution=640x360', '--fps=30', '--video-encoder=software',
          '--output=chunkcast', '--duration-ms=8000', ...(audio ? ['--chunkcast-audio-only'] : []),
          ...(fresh ? ['--fresh-frames'] : [])], {
          cwd: root, windowsHide: true, timeout: 30000, stdio: ['ignore', fd, fd],
          env: { ...process.env, LOCALAPPDATA: output, GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING: '1',
            GAME_CAPTURE_CHUNKCAST_RELAY_URL: 'ws://127.0.0.1:' + server.address().port,
            GAME_CAPTURE_CHUNKCAST_WATCH_URL: 'http://127.0.0.1/watch.html' } });
        fs.closeSync(fd);
        assert.equal((await once(proc, 'close'))[0], 0);
        const log = fs.readFileSync(file + '.log', 'utf8');
        const warnings = [...log.matchAll(/--fresh-frames applies only to video/g)];
        assert.equal(warnings.length, Number(audio && fresh));
        if (warnings.length) assert(warnings[0].index < log.indexOf('[Headless] Starting Chunkcast'));
        assert.equal(header?.hasAudio, true);
        assert.equal(header.hasVideo, !audio);
        assert(chunks.length > 2);
        const decode = (...args) => {
          const result = spawnSync(path.join(root, 'ffmpeg/bin/ffmpeg.exe'),
            ['-v', 'error', '-xerror', '-i', 'pipe:0', ...args, 'pipe:1'],
            { input: Buffer.concat(chunks), windowsHide: true, maxBuffer: 8000000, timeout: 15000 });
          assert.equal(result.status, 0, String(result.stderr));
          return result.stdout;
        };
        const pcm = decode('-map', '0:a:0', '-ac', '1', '-ar', '48000', '-f', 's16le');
        assert(pcm.length >= 192000 && new Int16Array(pcm.buffer, pcm.byteOffset, pcm.length / 2)
          .some(v => Math.abs(v) > 50), 'Expected a decoded tone');
        if (!audio) assert(decode('-map', '0:v:0', '-vf', 'scale=64:36', '-pix_fmt', 'gray',
          '-f', 'rawvideo').length > 64 * 36 * 30);
        console.log({ audioOnly: audio, fresh, chunks: chunks.length, decodedAudioSeconds: pcm.length / 96000 });
      } finally {
        for (const client of server.clients) client.terminate();
        server.close();
      }
    }
  } finally { source.kill(); }
}
main().catch(e => { console.error(e); process.exitCode = 1; });
