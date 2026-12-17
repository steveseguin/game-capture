#!/usr/bin/env node
'use strict';
// Capture the real four-band AppKit window and open the packaged app's viewer link in Chrome.
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('playwright');
const { waitFor } = require('./macos-media-receiver');
const dropFirst = require('./drop-first-alpha-announcement');

const [app, fixture, reports] = process.argv.slice(2);
assert(process.platform === 'darwin' && app && fixture && reports,
  'Usage: node macos-browser-alpha.js <Game Capture.app> <macos-alpha-fixture> <reports>');
const exe = path.resolve(app, 'Contents/MacOS/game-capture');
assert(fs.existsSync(path.resolve(app, 'Contents/Frameworks')), 'Use a deployed app');
const report = path.resolve(reports, crypto.randomUUID());
fs.mkdirSync(report, { recursive: true });
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
const result = { executableSha256: hash(exe), fixtureSha256: hash(fixture), harnessSha256: hash(__filename),
  cases: [], passed: false };
const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
  !/^(QT_|DYLD_|GAME_CAPTURE_|VERSUS_)/.test(key)));

async function playback(page, reload) {
  if (reload) {
    await page.evaluate(() => sessionStorage.setItem('reviewDelayAnnouncement', '1'));
    await page.reload({ waitUntil: 'domcontentloaded' });
  }
  const samples = [];
  await waitFor(async () => {
    const sample = await page.evaluate(async () => {
      const [id, peer] = Object.entries(window.session?.rpcs || {}).find(([, p]) => p.packedAlpha?.ready) || [];
      if (!peer) return;
      const stats = await peer.getStats();
      const video = [...stats.values()].find(s => s.type === 'inbound-rtp' && s.kind === 'video');
      if (!(video?.framesDecoded >= 10)) return;
      const rendered = getRenderedRemoteElement(id);
      if (!rendered) return;
      const canvas = document.createElement('canvas');
      canvas.width = 640;
      canvas.height = 360;
      const ctx = canvas.getContext('2d', { willReadFrequently: true });
      ctx.drawImage(rendered, 0, 0, 640, 360);
      const pixel = (x, y) => [...ctx.getImageData(x, y, 1, 1).data];
      let identity = 0;
      for (let i = 0; i < 16; ++i) if (pixel(20 + 40 * i, 22)[0] > 127) identity |= 1 << i;
      return { identity, bands: [80, 240, 400, 560].map(x => pixel(x, 120)),
        frames: video.framesDecoded, codec: stats.get(video.codecId)?.mimeType,
        width: video.frameWidth, height: video.frameHeight, announcements: window.reviewAnnouncements };
    });
    if (!sample) return false;
    samples.push(sample);
    assert.match(sample.codec, /^video\/H264$/i);
    assert.deepEqual([sample.width, sample.height], [1280, 360]);
    if (reload) assert(sample.announcements >= 2, 'Missing announcement recovery');
    for (const [i, [r, g, b, a]] of sample.bands.entries()) {
      assert(Math.abs(a - i * 85) <= 6, 'Incorrect opacity ' + JSON.stringify(sample));
      if (i) assert(Math.abs(r - 240) <= 16 && Math.abs(g - 60) <= 16 && Math.abs(b - 30) <= 16,
        'Incorrect foreground ' + JSON.stringify(sample));
    }
    return new Set(samples.map(s => s.identity)).size >= 5 && sample.frames > samples[0].frames;
  }, 30000, 'Chrome did not render moving transparent video');
  return samples;
}

async function publish(browser, title, encoder) {
  const entry = { encoder };
  result.cases.push(entry);
  const stream = 'macalpha' + crypto.randomBytes(12).toString('hex');
  const discovery = path.join(report, encoder + '-control.json');
  const log = path.join(report, encoder + '.log');
  const fd = fs.openSync(log, 'wx');
  const publisher = spawn(exe, ['--headless', '--window=' + title, '--stream=' + stream,
    '--password=false', '--audio-source=none', '--video-codec=h264', '--video-encoder=' + encoder,
    '--browser-alpha', '--width=640', '--height=360', '--fps=30', '--bitrate-kbps=4000',
    '--duration-ms=120000', '--local-control', '--local-control-port=0', '--local-control-discovery=' + discovery],
    { cwd: report, env, stdio: ['ignore', fd, fd] });
  fs.closeSync(fd);
  let page;
  try {
    page = await browser.newPage();
    const url = await waitFor(() => {
      assert.equal(publisher.exitCode, null, 'Publisher exited');
      return fs.existsSync(discovery) && fs.readFileSync(log, 'utf8').match(/\[App\] VIEW URL: (https:\/\/\S+)/)?.[1];
    }, 15000, 'No viewer link');
    assert.equal(new URL(url).origin, 'https://vdo.ninja');
    assert.equal(new URL(url).searchParams.get('view'), stream);
    const control = JSON.parse(fs.readFileSync(discovery));
    assert.equal(control.pid, publisher.pid);
    async function api(route, body) {
      const response = await fetch(control.base_url + route, { method: body ? 'POST' : 'GET',
        headers: { Authorization: 'Bearer ' + control.token, 'Content-Type': 'application/json' },
        body: JSON.stringify(body), signal: AbortSignal.timeout(5000) });
      assert(response.ok);
      return response.json();
    }
    await page.addInitScript(dropFirst);
    await page.goto(url, { waitUntil: 'domcontentloaded' });
    entry.initial = await playback(page, false);
    entry.recovered = await playback(page, true);
    const { source, video } = await api('/diagnostics');
    assert(source.mode === 'window' && source.alpha_detected && video.packed_alpha);
    assert.equal(video.hardware_encoder, encoder === 'videotoolbox');
    entry.activeEncoder = video.active_encoder;
    for (const key of ['encode_failures', 'encode_timeouts', 'send_failures']) assert.equal(video[key], 0, key);
    await api('/commands', { command: 'quit' });
    await waitFor(() => publisher.exitCode !== null, 10000, 'Publisher did not quit');
    assert.equal(publisher.exitCode, 0);
    assert(!fs.existsSync(discovery));
    console.log(encoder, entry.recovered.at(-1));
  } finally {
    if (publisher.exitCode === null) publisher.kill();
    await page?.close();
  }
}

(async () => {
  console.log('Reports: ' + report);
  const title = 'Mac Alpha Fixture ' + crypto.randomBytes(8).toString('hex');
  const source = spawn(path.resolve(fixture), [title], { stdio: ['pipe', 'pipe', 'inherit'] });
  let browser, ready = '';
  source.stdout.on('data', data => { ready += data; });
  try {
    await waitFor(() => ready.includes('windowId'), 5000, 'No fixture window');
    browser = await chromium.launch({ channel: 'chrome', args: ['--autoplay-policy=no-user-gesture-required'] });
    result.browser = browser.version();
    for (const encoder of ['videotoolbox', 'x264']) await publish(browser, title, encoder);
    result.passed = true;
  } catch (error) {
    result.error = error.stack;
    throw error;
  } finally {
    fs.writeFileSync(path.join(report, 'results.json'), JSON.stringify(result, null, 2));
    if (source.exitCode === null) source.stdin.end('quit\n');
    if (browser) await browser.close();
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
