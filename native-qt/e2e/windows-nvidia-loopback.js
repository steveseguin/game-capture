// Packaged Windows publisher -> local WebRTC -> Chrome. No external signaling.
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { randomUUID } = require('node:crypto');
const { spawn } = require('node:child_process');
const { setTimeout: wait } = require('node:timers/promises');
const { chromium } = require('playwright');
const { WebSocketServer } = require('ws');

const [exe, reports, count = '2', seconds = '12'] = process.argv.slice(2);
assert(exe && reports && +seconds >= 2 && Number.isInteger(+count) && +count > 0,
  'Usage: node windows-nvidia-loopback.js <packaged exe> <reports> [runs] [seconds] [--cpu-viewer] [--motion [--no-trace] | --camera-id=ID | --spout-sender=name [--timestamps | --color-bars]] [--ffmpeg-h264 | --hevc | --cases=amf.h264,qsv.h265,...] [--resolution=1920x1080] [--fps=30|60] [--profile-cpu] [--delayed-nack | --retry-loss | --fec-loss=tail|media|parity [--fec-drops=12] | --burst-loss=PACKETS [--withhold-ms=380]] [--viewer-buffer-ms=800] [--bitrate-kbps=12000] [--video-pacing]');
const publisher = path.resolve(exe);
assert(fs.existsSync(path.join(path.dirname(publisher), 'platforms/qwindows.dll')));
const output = path.resolve(reports, randomUUID());
fs.mkdirSync(output, { recursive: true });
console.log(output);
const title = 'CaptureLoopback' + randomUUID().slice(0, 8);

const motion = process.argv.includes('--motion');
const cpuViewer = process.argv.includes('--cpu-viewer');
const noTrace = process.argv.includes('--no-trace');
assert(!noTrace || motion, 'Use --no-trace only for the window motion comparison');
const delayedNack = process.argv.includes('--delayed-nack');
const fecLoss = process.argv.find(s => s.startsWith('--fec-loss='))?.slice('--fec-loss='.length);
assert(fecLoss === undefined || ['tail','media','parity'].includes(fecLoss), 'Invalid --fec-loss');
const fecTail = fecLoss === 'tail';
const retryLoss = process.argv.includes('--retry-loss');
function integerOption(name, fallback, min, max) {
  const arg = process.argv.find(s => s.startsWith('--' + name + '='));
  if (!arg) return fallback;
  const value = arg.slice(name.length + 3);
  assert(/^\d+$/.test(value) && +value >= min && +value <= max, 'Invalid --' + name);
  return +value;
}
const fecDrops = integerOption('fec-drops', 12, 1, 500);
assert(!process.argv.some(s => s.startsWith('--fec-drops=')) || ['media','parity'].includes(fecLoss),
  'Use --fec-drops with --fec-loss=media or --fec-loss=parity');
const burstPackets = integerOption('burst-loss', 0, 1, 100);
const withholdMs = integerOption('withhold-ms', 0, 0, 1000);
const bitrate = integerOption('bitrate-kbps', 12000, 250, 100000);
const viewerBuffer = integerOption('viewer-buffer-ms', fecLoss ? 200 : 800, 0, 4000);
const paced = process.argv.includes('--video-pacing');
const lossModes = [delayedNack, retryLoss, burstPackets, fecLoss].filter(Boolean).length;
assert(lossModes <= 1, 'Choose a single loss pattern');
assert(!noTrace || !lossModes, 'Run the loss probe separately');
assert(!withholdMs || burstPackets, 'Use --withhold-ms with --burst-loss');
assert(lossModes || viewerBuffer === 800, 'Use --viewer-buffer-ms with a loss pattern');
const spout = process.argv.find(arg => arg.startsWith('--spout-sender='));
const camera = process.argv.find(arg => arg.startsWith('--camera-id='));
if (camera) assert(!spout && !motion && camera.length > 12, 'Use a single camera by exact ID');
const timestamps = process.argv.includes('--timestamps');
const colorBars = process.argv.includes('--color-bars');
if (colorBars) assert(spout && !timestamps, 'Color bars require a local Spout sender with --pattern=color-bars');
const profileCpu = motion || process.argv.includes('--profile-cpu');
if (timestamps) assert(spout, 'Timestamps require a local Spout sender with --pattern=timestamp');
if (spout) assert(!motion && spout.slice('--spout-sender='.length).trim(), 'Use a named Spout source or --motion');
const requested = process.argv.find(arg => arg.startsWith('--cases='))?.slice(8);
const rate = Number(process.argv.find(arg => arg.startsWith('--fps='))?.slice(6) ?? 60);
assert([30, 60].includes(rate), 'Use --fps=30 or --fps=60');
const resolution = process.argv.find(arg => arg.startsWith('--resolution='))?.slice(13) ?? '1920x1080';
assert(/^[1-9][0-9]*x[1-9][0-9]*$/.test(resolution), 'Use --resolution=WIDTHxHEIGHT');
const [width, height] = resolution.split('x').map(Number);
assert(width % 2 === 0 && height % 2 === 0, 'Use even video dimensions');
if (timestamps) assert(width * 9 === height * 16, 'Use 16:9 output for the timestamp pattern');
const hevc = process.argv.includes('--hevc'), avc = process.argv.includes('--ffmpeg-h264');
assert(Number(hevc) + Number(avc) + Number(requested !== undefined) <= 1, 'Choose one encoder selection method');
const cases = requested?.split(',') ?? (hevc ? ['ffmpeg_nvenc.h265'] : avc ? ['ffmpeg_nvenc.h264'] : null);
if (fecLoss) assert(spout && !cases?.some(c => !c.endsWith('.h264')), 'Use H.264 and a detailed Spout source for FEC');
for (const entry of cases ?? []) {
  assert(/^(?:(?:auto|nvenc)\.h264|(?:ffmpeg_nvenc|qsv|amf)\.(?:h264|h265|av1)|software\.(?:h264|h265|av1|vp9))$/.test(entry),
    'Unsupported encoder.codec case ' + entry);
}
const scene = require('./windows-nvidia-motion');
const quantile = (a, f) => a.slice().sort((a,b) => a-b)[Math.floor((a.length - 1) * f)];

async function run(browser, index, source, renderer) {
  const [encoder, videoCodec] = cases ? cases[index % cases.length].split('.') : [index % 2 ? 'nvenc' : 'auto', 'h264'];
  const directory = path.join(output, String(index));
  fs.mkdirSync(directory);
  const server = new WebSocketServer({ host: '127.0.0.1', port: 0 });
  await new Promise(resolve => server.once('listening', resolve));
  const events = [];
  // Keep the twelve matched drops within one feedback window at 12 Mbps.
  const interval = fecTail ? 145 : fecLoss ? 100 : 3000;
  const relay = lossModes > 0 && require('./udp-loss-relay').create(delayedNack
    ? {probeSsrc:2222222, feedbackDelay:450, interval:1500}
    : {probeSsrc:2222222, pathDelay:45, interval, fecLoss, fecDrops, burstPackets, withholdMs: retryLoss ? 380 : withholdMs});
  let socket;
  server.on('connection', ws => {
    socket = ws;
    ws.on('message', async data => {
      const raw = relay ? await relay.transform(data, true) : data.toString();
      if (raw) events.push(JSON.parse(raw));
    });
  });
  const page = await browser.newPage();
  const streamID = 'local' + index;
  const uuid = 'localreceiver';
  const log = fs.openSync(path.join(directory, 'publisher.log'), 'w');
  const trace = path.join(directory, 'frames.csv');
  const input = camera ? [camera, '--source=camera'] :
    spout ? [spout, '--source=spout'] : ['--window=' + title, '--source=window'];
  const app = spawn(publisher, ['--headless', ...input, '--audio-source=none', ...(fecLoss ? ['--video-fec'] : []), ...(paced ? ['--video-pacing'] : []),
    '--resolution=' + resolution, '--fps=' + rate, '--bitrate-kbps=' + bitrate, '--video-encoder=' + encoder,
    '--video-codec=' + videoCodec, '--stream=' + streamID, '--server=ws://127.0.0.1:' + server.address().port,
    '--password=false', '--ice-mode=host', '--duration-ms=' + (+seconds * 1000 + (relay ? 11000 : 5500))],
    { cwd: path.dirname(publisher), windowsHide: true, stdio: ['ignore', log, log],
      env: { ...process.env, LOCALAPPDATA: directory, VERSUS_FRAME_TRACE: noTrace ? '' : trace,
        ...(timestamps && { VERSUS_FRAME_TRACE_PATTERN: 'timestamp' }), GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING: '1' } });
  fs.closeSync(log);
  const closed = new Promise(resolve => app.once('close', resolve));
  const usage = [];
  let monitor;
  if (profileCpu) {
    monitor = spawn('python', ['-u', '-c', [
      'import psutil, sys', 'proc = psutil.Process(int(sys.argv[1]))', 'try:',
      ' while proc.is_running(): print(proc.cpu_percent(1)/psutil.cpu_count())',
      'except psutil.NoSuchProcess: pass'
    ].join('\n'), String(app.pid)], { windowsHide: true });
    require('node:readline').createInterface({ input: monitor.stdout })
      .on('line', line => usage.push(Number(line)));
  }
  const timeout = setTimeout(() => app.kill(), +seconds * 1000 + 25000);
  async function until(fn) {
    for (let i = 0; i < 200; ++i) {
      assert.equal(app.exitCode, null, 'Publisher exited');
      if (await fn()) return;
      await wait(50);
    }
    throw Error('Receiver setup timed out');
  }
  try {
    await until(() => events.some(e => e.request === 'seed'));
    socket.send(JSON.stringify({ request: 'offerSDP', UUID: uuid, streamID }));
    await until(() => events.some(e => e.description?.type === 'offer'));
    const offer = events.find(e => e.description?.type === 'offer');
    const answer = await page.evaluate(async ({description, bufferMs}) => {
      const pc = window.pc = new RTCPeerConnection({ iceServers: [] });
      window.candidates = [];
      pc.onicecandidate = e => { if (e.candidate) candidates.push(e.candidate.toJSON()); };
      pc.ontrack = e => {
        if (e.track.kind !== 'video') return;
        if (bufferMs) e.receiver.jitterBufferTarget = bufferMs;
        const video = document.createElement('video');
        video.autoplay = video.muted = true;
        video.srcObject = new MediaStream([e.track]);
        document.body.appendChild(video);
      };
      window.readStats = async () => [...(await pc.getStats()).values()]
        .find(s => s.kind === 'video' && s.type === 'inbound-rtp');
      await pc.setRemoteDescription(description);
      await pc.setLocalDescription(await pc.createAnswer());
      return pc.localDescription.toJSON();
    }, {description: offer.description, bufferMs: relay && viewerBuffer});
    const send = msg => socket.send(JSON.stringify({ UUID: uuid, session: offer.session, streamID, ...msg }));
    if (relay) answer.sdp = answer.sdp.split('\r\n').filter(l => !l.startsWith('a=candidate:')).join('\r\n');
    if (fecLoss) {
      assert.match(answer.sdp, /^a=rtpmap:116 red\/90000$/m);
      assert.match(answer.sdp, /^a=rtpmap:117 ulpfec\/90000$/m);
    }
    send({ description: answer });
    let consumed = 0, sent = 0;
    await until(async () => {
      while (consumed < events.length) {
        const e = events[consumed++];
        if (e.candidate) await page.evaluate(c => pc.addIceCandidate(c), e.candidate);
      }
      const local = await page.evaluate(() => candidates);
      while (!relay && sent < local.length) send({ candidate: local[sent++] });
      return page.evaluate(async () => (await readStats())?.framesDecoded > 30);
    });
    const quality = motion || colorBars ? await page.evaluate(scene.quality, colorBars) : {};
    if (timestamps) await page.evaluate(scene.watchTimestamps);
    // Establish the receiver buffer first and leave time for the final
    // withheld packet to arrive before sampling loss.
    if (relay) await wait(3000);
    if (motion) await page.evaluate(scene.watchMotion);
    // Each page observes a different interval around the two RTC stats calls.
    // Pair each counter with its own page's monotonic clock.
    const sampleSource = () => ({ draws: window.presentations, time: performance.now() });
    const start = motion && await source.evaluate(sampleSource);
    const before = await page.evaluate(() => readStats());
    if (fecTail) await page.evaluate(() => {
      const video = document.querySelector('video');
      window.presented = [];
      function record(_, frame) {
        window.presented.push(frame.rtpTimestamp);
        video.requestVideoFrameCallback(record);
      }
      video.requestVideoFrameCallback(record);
    });
    if (relay) relay.setLoss(1);
    await wait(+seconds * 1000);
    if (relay) { relay.setLoss(0); await wait(1200); }
    const after = await page.evaluate(() => readStats());
    const presented = fecTail && new Set(await page.evaluate(() => window.presented));
    const pictures = motion && await page.evaluate(() => window.finishMotion());
    const timing = timestamps && await page.evaluate(() => window.frameTimes);
    const end = motion && await source.evaluate(sampleSource);
    const codec = await page.evaluate(async id => (await pc.getStats()).get(id)?.mimeType, after.codecId);
    const decoded = after.framesDecoded - before.framesDecoded;
    const elapsedMs = after.timestamp - before.timestamp;
    const fps = decoded * 1000 / elapsedMs;
    const emitted = after.jitterBufferEmittedCount - before.jitterBufferEmittedCount;
    // Use deltas over the observation window so setup stalls don't inflate
    // the mean delay. The decoder and jitter buffer count different events.
    const jitterBufferMs = emitted > 0
      ? (after.jitterBufferDelay - before.jitterBufferDelay) * 1000 / emitted : undefined;
    const decodeMs = decoded > 0 ? (after.totalDecodeTime - before.totalDecodeTime) * 1000 / decoded : undefined;
    assert.equal(await closed, 0, 'Publisher failed during streaming or shutdown');
    const logs = fs.readFileSync(path.join(directory, 'publisher.log'), 'utf8');
    const active = logs.match(/Video encoder selected .*active='([^']+)'/)?.[1];
    const sourceElapsedMs = motion && end.time - start.time;
    if (motion) assert(sourceElapsedMs > 0 && pictures.elapsedMs > 0 && elapsedMs > 0, 'Invalid motion interval');
    const viewer = motion && { cpuViewer, pictures, sourceElapsedMs, rtcElapsedMs: elapsedMs,
      viewerMotionFps: pictures.distinct * 1000 / pictures.elapsedMs,
      sourceFps: (end.draws - start.draws) * 1000 / sourceElapsedMs };
    if (noTrace) {
      // Keep the comparison independent of publisher-side readback and tracing.
      const stats = { index, encoder, active, codec, rate, bitrate, paced, renderer, trace: false,
        fps, ...viewer,
        packetLoss: after.packetsLost - before.packetsLost, ...quality };
      console.log(stats);
      fs.writeFileSync(path.join(directory, 'stats.json'), JSON.stringify(stats, null, 2));
      assert(!fs.existsSync(trace) && active && codec?.toLowerCase() === 'video/' + videoCodec);
      assert(stats.sourceFps >= 50 && fps >= rate - 2, 'Check motion comparison cadence');
      assert.equal(stats.packetLoss, 0, 'Receiver packet loss');
      assert(stats.viewerMotionFps >= rate * .75, 'Too few distinct pictures sampled in viewer');
      return;
    }
    const rows = fs.readFileSync(trace, 'utf8').trim().split(/\r?\n/).map(line => line.split(','));
    const submits = rows.filter(row => row[0] === 'submit');
    // A constant-rate output can repeat the last captured image indefinitely.
    // Count input timestamps independently of the browser's decode rate.
    const fresh = new Set(submits.map(row => row[2]).filter(t => Number(t) > 0));
    const duration = (Number(submits.at(-1)?.[1]) - Number(submits[0]?.[1])) / 1e7;
    const freshFps = duration > 0 ? Math.max(0, fresh.size - 1) / duration : 0;
    const packetPts = rows.filter(row => row[0] === 'packet').map(row => row[3]);
    const packets = new Set(packetPts);
    const freshSubmits = submits.filter((row, i) => Number(row[2]) > 0 && row[2] !== submits[i-1]?.[2]);
    // Use each trace stage's own monotonic timestamps. A long capture
    // stall can coexist with full-rate output from a cached picture.
    function cadence(stage) {
      const times = rows.filter(r => r[0] === stage).map(r => Number(r[1]));
      const span = times.at(-1) - times[0];
      const gaps = times.slice(1).map((now, i) => (now - times[i]) / 10000);
      return { count: times.length, fps: span > 0 ? (times.length - 1) * 1e7 / span : null,
        gapMaxMs: gaps.reduce((max, gap) => Math.max(max, gap), 0),
        gapsOver50Ms: gaps.filter(gap => gap > 50).length };
    }
    const captureAge = freshSubmits.map(row => (Number(row[1]) - Number(row[2])) / 10000);
    const captures = rows.filter(row => row[0] === 'capture');
    const published = new Map(captures.map(row => [row[2], Number(row[1])]));
    const matched = freshSubmits.filter(row => published.has(row[2]));
    const toPublish = matched.map(row => (published.get(row[2]) - Number(row[2])) / 10000);
    const toSubmit = matched.map(row => (Number(row[1]) - published.get(row[2])) / 10000);
    const timestampError = freshSubmits.map(row => Math.abs(Number(row[3]) - Number(row[2])) / 10000);
    let tail = 0;
    while (tail < 3 && tail < submits.length && !packets.has(submits.at(-1-tail)[3])) ++tail;
    const missing = submits.filter(row => !packets.has(row[3])).length - tail;
    const starts = new Map(submits.map(row => [row[3], Number(row[1])]));
    // A slow keyframe can leave later pictures one submission behind
    // even when the receiver continues to report full frame rate.
    const keyframes = new Set(rows.filter(r => r[0] === 'keyframe').map(r => r[3]));
    const delays = [], keyDelays = [], interDelays = [];
    // Include the current input. A depth of one means no earlier
    // picture is outstanding at submission.
    const pendingAtSubmit = [];
    let pending = 0;
    for (const [stage, now, , pts] of rows) {
      if (stage === 'submit') pendingAtSubmit.push(++pending);
      if (stage !== 'packet' || !starts.has(pts)) continue;
      --pending;
      const elapsed = (Number(now) - starts.get(pts)) / 10000;
      delays.push(elapsed);
      (keyframes.has(pts) ? keyDelays : interDelays).push(elapsed);
    }
    // Distinguish repeated textures from cached submissions and repeats
    // first observed downstream. The local 16-bit wall clock wraps every 65 s.
    const stamps = stage => rows.filter(row => row[0] === stage && Number(row[4]) >= 0).map(row => row[4]);
    const repeats = ids => ids.filter((id, i) => i && id === ids[i - 1]).length;
    const captured = timing && stamps('capture');
    const submitted = timing && stamps('submit');
    const repair = relay && relay.snapshot().find(r => r.ssrc[2222222]?.dropped)?.ssrc[2222222];
    if (fecTail && repair) {
      const targets = repair.fecTimestamps ?? [];
      repair.fecTargets = targets.length;
      repair.fecDisplayed = targets.filter(ts => presented.has(ts)).length;
      delete repair.fecTimestamps;
    }
    function pictureCounts(stage) {
      const frames = rows.filter(row => row[0] === stage);
      const ids = frames.map(row => Number(row[4])).filter(id => id >= 0);
      return { frames: frames.length, unreadable: frames.length - ids.length,
        changes: ids.filter((id, i) => !i || ids[i-1] !== id).length };
    }
    // A successfully warmed MFT is discarded before live input. Only split
    // at an explicit replacement, and keep any subsequent refusal fatal.
    const replacement = logs.indexOf("[VideoEncoder] Replacing warmed Media Foundation encoder '" + active + "' before live input");
    const liveStart = Math.max(0, replacement);
    const refusal = '[MFEncoder] Async input backpressure';
    const stats = { ...(repair && {repair}), index, encoder, active, codec, rate, bitrate, paced, cpuViewer, source: camera ? 'camera' : spout ? 'spout' : 'window', fps, freshFps, tail,
      cadence: Object.fromEntries(['capture-arrival', 'capture', 'submit', 'packet', 'sent']
        .map(stage => [stage, cadence(stage)])),
      ...(timing && { captureStamps: captured.length, repeatedCaptures: repeats(captured),
        submitStamps: submitted.length, repeatedSubmissions: repeats(submitted),
        observations: timing.observations, decodedStamps: timing.ages.length,
        repeatedStamps: timing.repeated, reversedStamps: timing.reversed,
        sourceToDisplayP50: quantile(timing.ages, .5), sourceToDisplayP95: quantile(timing.ages, .95) }),
      warmupFrame: Number(logs.match(/Warm-up probe produced encoded data on frame (\d+)/)?.[1]),
      captureToPublishP50: quantile(toPublish, .5), captureToPublishP95: quantile(toPublish, .95),
      publishToSubmitP50: quantile(toSubmit, .5), publishToSubmitP95: quantile(toSubmit, .95),
      captureToSubmitP50: quantile(captureAge, .5), captureToSubmitP95: quantile(captureAge, .95),
      captureToPtsAbsP50: quantile(timestampError, .5), captureToPtsAbsP95: quantile(timestampError, .95),
      maxPending: quantile(pendingAtSubmit, 1), pendingAtSubmitP95: quantile(pendingAtSubmit, .95),
      keyframes: keyDelays.length, keyframeToPacketP50: quantile(keyDelays, .5),
      keyframeToPacketMax: quantile(keyDelays, 1),
      interFrameToPacketP50: quantile(interDelays, .5),
      submitToPacketP50: quantile(delays, .5), submitToPacketP95: quantile(delays, .95),
      submitToPacketP99: quantile(delays, .99), receiverDropped: after.framesDropped - before.framesDropped,
      ...quality,
      ...(motion && { renderer, arrivals: rows.filter(r => r[0] === 'capture-arrival').length,
        rejected: rows.filter(r => r[0] === 'capture-rejected').length,
        capturePictures: pictureCounts('capture'), submitPictures: pictureCounts('submit'),
        ...viewer }),
      ...(profileCpu && { cpuMean: usage.reduce((s,v) => s+v,0) / usage.length }),
      ...(spout && { bufferedReadback: /Using (buffered texture|DX11 staging) readback/.test(logs) }),
      width: after.frameWidth, height: after.frameHeight, jitterBufferMs, decodeMs,
      receivedKbps: (after.bytesReceived - before.bytesReceived) * 8 / elapsedMs,
      ...(relay && {viewerBuffer, fecLoss, ...(burstPackets && {burstPackets, withholdMs}),
        pli: after.pliCount - before.pliCount, freezes: after.freezeCount - before.freezeCount,
        freezeSeconds: after.totalFreezesDuration - before.totalFreezesDuration, nacks: after.nackCount - before.nackCount}),
      packetLoss: after.packetsLost - before.packetsLost, submits: submits.length, missing,
      inputFormat: logs.match(/Input type set: (\w+)/)?.[1],
      drains: (logs.match(/NVIDIA MFT drained/g) || []).length,
      shutdowns: (logs.match(/NVIDIA MFT activation shutdown complete/g) || []).length,
      incompleteDrains: (logs.match(/NVIDIA MFT drain incomplete/g) || []).length,
      warmupBackpressure: logs.slice(0, liveStart).includes(refusal),
      backpressure: logs.includes(refusal, liveStart) || logs.includes('FFmpeg input queue is full') };
    console.log(stats);
    fs.writeFileSync(path.join(directory, 'stats.json'), JSON.stringify(stats, null, 2));
    if (timing) {
      assert(Number(captures[0]?.[4]) >= 0, 'First capture has no source timestamp');
      assert(captured.length > 30 && submitted.length > submits.length * .9, 'Unreadable publisher timestamps');
      assert(timing.observations > 30 && timing.ages.length > timing.observations * .9, 'Unreadable Spout timestamps');
      assert.equal(timing.reversed, 0, 'Decoded source time moved backwards');
      assert(timing.repeated < timing.ages.length * .1, 'Too many repeated source timestamps');
    }
    if (profileCpu) assert(usage.length && Number.isFinite(stats.cpuMean), 'Missing publisher CPU samples');
    if (motion || colorBars) assert(stats.swatchMaxError < 36, 'Check decoded color patches');
    if (colorBars && encoder === 'ffmpeg_nvenc' && videoCodec !== 'av1' && width >= 1280 && height * 16 === width * 9) {
      assert(stats.swatchMaxError <= 4 && stats.hdBarMaxError <= 4 && stats.grayMaxError <= 4, 'HD NVENC colour shift');
    }
    if (colorBars && stats.paddingMax !== null) assert(stats.paddingMax < 16, 'Check black margins around the fitted video');
    assert.equal(stats.width, width);
    assert.equal(stats.height, height);
    assert.equal(codec?.toLowerCase(), 'video/' + videoCodec, 'Unexpected receiver codec');
    if (encoder === 'software') {
      assert.equal(active, { h264: 'H264 Encoder MFT', h265: 'FFmpeg libkvazaar',
        av1: 'FFmpeg libaom-av1', vp9: 'FFmpeg libvpx-vp9' }[videoCodec]);
    } else if (encoder === 'nvenc' || encoder === 'auto') {
      assert.equal(active, 'FFmpeg h264_nvenc');
      assert(!logs.includes('Trying hardware encoder: NVIDIA H.264 Encoder MFT'),
        'Unsafe NVIDIA MFT activation');
      assert(stats.warmupFrame <= 3, 'NVENC warm-up queued extra frames');
    } else {
      const suffix = encoder === 'ffmpeg_nvenc' ? 'nvenc' : encoder;
      assert.equal(active, 'FFmpeg ' + (videoCodec === 'h265' ? 'hevc' : videoCodec) + '_' + suffix);
      if (suffix === 'nvenc') assert(stats.warmupFrame <= 3, 'NVENC warm-up queued extra frames');
      assert(stats.submitToPacketP50 < 2000 / rate, 'Hardware median delay reached two frames');
    }
    if (fecTail) {
      // Chrome counts missing originals even when parity recovers the picture.
      assert(repair?.fecTargets >= 10, 'Too few RED tails to verify FEC');
      assert.equal(stats.packetLoss, repair.fecTargets, 'Unexpected RTP loss');
      assert.equal(repair.repaired + repair.fecTargets, repair.dropped, 'Priming burst was not repaired');
      assert(repair.fecDisplayed >= .75 * repair.fecTargets, 'Missing FEC-recovered pictures');
    } else if (relay) {
      assert.equal(stats.packetLoss, 0, 'Unrepaired video loss after settling');
      assert.equal(repair?.repaired, repair?.dropped, 'Missing video retransmission');
      if (retryLoss) assert(repair?.withheldRetries > 0, 'No early retries to withhold');
      if (fecLoss) {
        assert.equal(repair?.dropped, 8 + fecDrops, 'Missing FEC comparison packets');
        if (fecLoss === 'parity') {
          assert(repair.parityDrops > 0, 'No parity packet dropped');
          assert.equal(repair.parityDrops + (repair.fallbackDrops ?? 0), fecDrops);
        }
        assert.equal(stats.freezes, 0, 'Viewer froze during FEC comparison');
      } else if (burstPackets) {
        assert(repair?.dropped >= Math.floor(+seconds / 2) * burstPackets, 'Missing scheduled packet bursts');
        assert.equal(stats.freezes, 0, 'Viewer froze during burst loss');
      } else {
        assert(repair?.maxDistance > 512 && repair.maxAge >= (retryLoss ? 380 : 450), 'No resend beyond the previous packet window');
      }
    } else assert.equal(stats.packetLoss, 0, 'Receiver packet loss');
    assert.equal(stats.receiverDropped, 0, 'Receiver dropped decoded video');
    assert.equal(stats.backpressure, false, 'Live encoder refused input');
    assert.equal(missing, 0, 'Unmatched video submission before teardown');
    assert.deepEqual(packetPts, submits.slice(0, submits.length - tail).map(row => row[3]),
      'Encoder returned a duplicate, unknown or out-of-order packet');
    assert(packetPts.every((pts, i) => !i || Number(pts) > Number(packetPts[i-1])), 'Video timestamps went backwards');
    assert(submits.length > rate && fps >= rate - 2, 'Check frame cadence');
    if (motion) {
      assert(stats.sourceFps >= 50, 'Source too slow');
      assert(stats.capturePictures.changes > 0 && stats.submitPictures.changes > 0 &&
        pictures.distinct > 0, 'No readable motion markers');
      assert(stats.viewerMotionFps >= rate * .75, 'Too few distinct pictures sampled in viewer');
    }
    if (camera) assert(freshFps >= 10, 'Camera stopped delivering frames');
    if (motion || spout) assert(freshFps >= rate * 5 / 6, 'Too few distinct captures for the motion benchmark');
    if (spout) {
      assert(stats.captureToSubmitP50 < 1000 / rate, 'Spout capture is queued for an extra frame');
      assert(stats.captureToPtsAbsP50 < 5, 'Video timestamps drifted from the Spout capture clock');
    } else if (freshSubmits.length >= 30) {
      assert(stats.captureToPtsAbsP50 < 1000 / rate, 'Fresh window timestamps are more than a frame from capture');
    }
  } finally {
    if (relay) relay.close();
    clearTimeout(timeout);
    monitor?.kill();
    if (app.exitCode === null) app.kill();
    await closed;
    for (const client of server.clients) client.terminate();
    server.close();
    await page.close();
  }
}

(async () => {
  const source = spout || camera ? null : await chromium.launch({ channel: motion ? 'chromium' : 'chrome', headless: false,
    args: ['--window-size=960,600', '--disable-renderer-backgrounding', '--disable-background-timer-throttling',
      '--disable-backgrounding-occluded-windows'] });
  let browser;
  try {
    const page = await source?.newPage({ viewport: motion ? { width: 1280, height: 720 } : { width: 960, height: 540 } });
    await page?.setContent('<title>' + title + '</title><canvas width="960" height="540"></canvas>');
    const renderer = motion ? await page.evaluate(scene.render) : null;
    if (!motion) await page?.evaluate(() => {
      const ctx = document.querySelector('canvas').getContext('2d');
      function draw(t) {
        ctx.fillStyle = '#142846'; ctx.fillRect(0, 0, 960, 540);
        ctx.fillStyle = '#def'; ctx.fillRect(t % 960, 0, 100, 540);
        ctx.font = '64px sans-serif'; ctx.fillText(Math.floor(t), 100, 250);
        requestAnimationFrame(draw);
      }
      requestAnimationFrame(draw);
    });
    // Optional control for readback stalls. Keep the WebGL source and publisher on their usual GPUs.
    browser = await chromium.launch({ channel: 'chrome',
      args: ['--autoplay-policy=no-user-gesture-required', ...(cpuViewer ? ['--disable-gpu'] : [])] });
    for (let i = 0; i < +count * (cases?.length ?? 1); ++i) {
      try { await run(browser, i, page, renderer); }
      catch (e) { console.error(i, e); process.exitCode = 1; }
    }
  } finally {
    await browser?.close();
    await source?.close();
  }
})().catch(e => { console.error(e); process.exitCode = 1; });
