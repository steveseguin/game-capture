// Packaged Windows process capture -> real Chrome: six-channel and stereo peers.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const http = require('node:http');
const { spawn, spawnSync } = require('node:child_process');
const { WebSocketServer } = require('ws');
const { chromium } = require('playwright');
const opts = Object.fromEntries(process.argv.slice(2).map(v => {
  const i = v.indexOf('='); return [v.slice(2, i), v.slice(i + 1)];
}));
const publisher = path.resolve(opts.publisher);
const output = path.resolve(opts.output);
const toneProfile = opts['tone-profile'] || 'surround';
const reconnectCycles = Number(opts['reconnect-cycles'] || 0);
assert(Number.isInteger(reconnectCycles) && reconnectCycles >= 0 && reconnectCycles <= 10, 'Reconnect cycles must be 0..10');
assert(!reconnectCycles || opts.hosted === 'true', 'Reconnect journeys require the hosted viewer');
const frequencies = require('./six-channel-tone-profiles.json')[toneProfile];
assert(Array.isArray(frequencies), 'Unknown tone profile');
assert(toneProfile === 'surround' || opts['synthetic-capture'] === 'true', 'Voice profile requires synthetic capture');
fs.mkdirSync(output, { recursive: true });
assert(fs.existsSync(path.join(path.dirname(publisher), 'platforms/qwindows.dll')), 'Complete package required');
const wait = ms => new Promise(r => setTimeout(r, ms));
async function until(fn, label, timeout = 30000) {
  const end = Date.now() + timeout;
  while (Date.now() < end) { if (await fn()) return; await wait(100); }
  throw Error('Timed out: ' + label);
}
const children = [], logs = [];
function launch(file, args, name) {
  const log = fs.openSync(path.join(output, name + '.log'), 'w'); logs.push(log);
  const child = spawn(file, args, { cwd: path.dirname(file), windowsHide: true,
    env: { ...process.env, LOCALAPPDATA: output, GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING: '1', GC_AUDIO_TEST_PROFILE: toneProfile },
    stdio: ['ignore', log, log] });
  child.on('error', error => { child.launchError = error; });
  child.closed = new Promise(resolve => child.on('close', resolve));
  children.push(child); return child;
}
let browser, signal, server, app, source;
const hosted = opts.hosted === 'true';
const repair = opts['audio-nack'] === 'true';
assert(!repair || !hosted, 'Controlled loss requires local peers');
const siteViewer = opts['vdo-viewer'] === 'true';
const viewerBuffer = Number(opts['viewer-buffer-ms'] ?? 400);
const burst = Number(opts['audio-loss-burst'] ?? 1);
assert(!siteViewer || !('native-multiopus' in opts), 'The site viewer selects its own audio payload');
assert(!siteViewer || (repair && opts['synthetic-capture'] === 'true'),
  'The VDO.Ninja loss comparison requires synthetic capture and local --audio-nack=true');
assert(Number.isInteger(viewerBuffer) && viewerBuffer >= 0 && viewerBuffer <= 4000);
assert(Number.isInteger(burst) && burst >= 1 && burst <= 10);
assert(repair || (!('audio-loss-burst' in opts) && !('viewer-buffer-ms' in opts)), 'Loss options require --audio-nack=true');
const relay = repair && require('./udp-loss-relay').create({probeSsrc:3333333, pathDelay:45});
const mappedDevice = opts['mapped-device'];
const left = Number(opts['first-input'] || 1);
assert(Number.isInteger(left) && left >= 1 && left < 256);
const asio = opts['asio-source'];
const endurance = opts['endurance'] === 'true';
const seconds = Number(opts['capture-seconds'] || 20);
if (endurance) assert(asio === 'jack' && seconds >= 30, 'Endurance requires JACK and at least 30s');
if (asio) {
  assert(mappedDevice?.startsWith('asio:') && ['jack', 'output'].includes(asio));
  assert(Number.isInteger(seconds) && seconds >= 10 && seconds <= (endurance ? 43200 : 300));
  assert(asio !== 'output' || /^\d+$/.test(opts['output-device']), 'Specify a playback device index');
}
const inputMap = asio ? (opts['input-map'] || '1,2,3,4,5,6') : [left + 1, left, 0, 0, left, left + 1].join(',');
if (asio) {
  assert(/^[0-8](,[0-8]){5}$/.test(inputMap), 'The reference supplies inputs 1 to 8');
  if (endurance) assert(!inputMap.includes('0') && new Set(inputMap.split(',')).size === 6,
    'Endurance requires six distinct active inputs');
  assert(asio === 'jack' || !/[3-8]/.test(inputMap), 'The output reference uses two channels');
}
if (mappedDevice) assert(!hosted && !opts['synthetic-capture'], 'Routed interface checks are local only');
const streamId = 'sixchannel' + crypto.randomBytes(8).toString('hex');
const report = { publisher, sha256: crypto.createHash('sha256').update(fs.readFileSync(publisher)).digest('hex'), receivers: [] };
report.syntheticCapture = opts['synthetic-capture'] === 'true';
report.hostedVdoNinja = hosted;
if (repair) report.audioRecovery = { siteViewer, viewerBuffer, burst };
report.toneProfile = asio || toneProfile;
report.frequencies = asio === 'jack' ? [...frequencies, 1700, 1900] :
  asio === 'output' ? frequencies.slice(0, 2) : frequencies;
report.reconnects = [];
async function api(route, body) {
  const info = JSON.parse(fs.readFileSync(path.join(output, 'control.json')));
  const r = await fetch(info.base_url + route, { method: body ? 'POST' : 'GET',
    headers: { Authorization: 'Bearer ' + info.token, 'Content-Type': 'application/json' },
    body: body ? JSON.stringify(body) : undefined });
  assert(r.ok); return r.json();
}
(async () => {
  try {
    server = http.createServer((req, res) => { res.setHeader('Content-Type', 'text/html'); res.end('<title>Six-channel receiver</title>'); });
    await new Promise(r => server.listen(0, '127.0.0.1', r));
    signal = new WebSocketServer({ host: '127.0.0.1', port: 0 });
    await new Promise(r => signal.on('listening', r));
    let socket;
    const events = [], viewers = new Map();
    signal.on('connection', ws => {
      socket = ws;
      ws.on('message', async data => {
        const raw = relay ? await relay.transform(data, true) : data.toString();
        if (!raw) return;
        const message = JSON.parse(raw);
        const viewer = viewers.get(message.UUID);
        if (viewer) viewer.send(JSON.stringify({ ...message, UUID: 'localpublisher' }));
        else events.push(message);
      });
    });
    if (asio) assert(!fs.existsSync(path.join(output, 'stop-reference')), 'Use a new report directory');
    source = launch(opts.python || 'python',
      asio ? [path.join(__dirname, 'asio-source.py'), asio,
        ...(asio === 'output' ? ['--device', opts['output-device']] : [])]
        : [path.join(__dirname, 'six-channel-source.py')], 'source');
    await until(() => { assert(source.exitCode === null, 'Source exited');
      return fs.readFileSync(path.join(output, 'source.log'), 'utf8').includes('SIX_CHANNEL_SOURCE_READY'); }, 'source');
    const appArgs = ['--headless', '--source=window', asio ? '--window=Game Capture ASIO Reference' : '--window=Game Capture Six Channel Source',
      ...(mappedDevice ? ['--audio-source=none', '--microphone-device=' + mappedDevice, '--microphone-map=' + inputMap]
        : ['--audio-source=selected-window']), '--audio-channels=6', '--audio-bitrate-kbps=384', '--no-audio-red',
      '--resolution=640x360', asio ? '--fps=60' : '--fps=30', '--video-encoder=software', `--stream=${streamId}`, '--password=false',
      ...(hosted ? [] : [`--server=ws://127.0.0.1:${signal.address().port}`]), '--ice-mode=host', `--duration-ms=${Math.max(120000, 60000 + reconnectCycles * 60000, asio ? 90000 + seconds * 1000 : 0)}`,
      '--local-control', `--local-control-discovery=${path.join(output, 'control.json')}`];
    app = report.syntheticCapture
      ? launch(path.resolve(__dirname, '../.cache/desktop-ui-python/Scripts/python.exe'),
          [path.join(__dirname, 'six-channel-instrumented-launch.py'), publisher, ...appArgs], 'publisher')
      : launch(publisher, appArgs, 'publisher');
    await until(() => { assert(app.exitCode === null, 'Publisher exited');
      return hosted ? fs.readFileSync(path.join(output, 'publisher.log'), 'utf8').includes('[App] VIEW URL:')
        : socket && events.some(e => e.request === 'seed'); }, 'publisher signaling');
    if (report.syntheticCapture) await until(() => fs.readFileSync(path.join(output, 'publisher.log'), 'utf8')
      .includes('synthetic-six-channel-capture'), 'synthetic capture attached');
    browser = await chromium.launch({ channel: 'chrome', headless: true, args: ['--autoplay-policy=no-user-gesture-required'] });
    report.browser = browser.version();
    const peers = [];
    // Load the public viewer code, but replace signaling locally. Only the
    // publisher's relayed ICE candidates may reach these two synthetic peers.
    async function routeViewer(page, uuid) {
      await page.route('**/*', route => {
        const request = route.request();
        return new URL(request.url()).origin === 'https://vdo.ninja' && request.method() === 'GET'
          ? route.continue() : route.abort();
      });
      await page.routeWebSocket('**/*', ws => {
        ws.onMessage(async raw => {
          if (typeof raw !== 'string' || !raw.startsWith('{')) return;
          const message = JSON.parse(raw);
          if (message.request === 'play' && message.streamID === streamId && !viewers.has(uuid)) {
            viewers.set(uuid, ws);
            socket.send(JSON.stringify({ request: 'offerSDP', UUID: uuid, streamID: streamId }));
          } else if (viewers.get(uuid) === ws && message.description?.type === 'answer') {
            const answer = { UUID: uuid, session: message.session, description: message.description };
            socket.send(await relay.transform(JSON.stringify(answer), false));
          }
        });
      });
    }
    async function connectViewer(six, label, existingPage) {
      const page = existingPage || await browser.newPage(siteViewer ? { serviceWorkers: 'block' } : {});
      if (siteViewer) await routeViewer(page, label);
      if (!existingPage) await page.addInitScript(localOnly => {
        window.reviewPeers = [];
        window.RTCPeerConnection = new Proxy(window.RTCPeerConnection, { construct(target, args) {
          if (localOnly) args[0] = { ...args[0], iceServers: [] };
          const pc = new target(...args); window.reviewPeers.push(pc); return pc;
        } });
      }, siteViewer);
      const link = siteViewer ? 'https://vdo.ninja/?view=' + streamId + '&password=false&stereo=4&local'
        : fs.readFileSync(path.join(output, 'publisher.log'), 'utf8').match(/\[App\] VIEW URL: (https:\/\/\S+)/)[1];
      const url = new URL(link); assert.equal(url.searchParams.get('stereo'), '4');
      if (!six) url.searchParams.set('stereo', '1');
      if (siteViewer && viewerBuffer) url.searchParams.set('buffer', String(viewerBuffer));
      url.searchParams.set('autostart', ''); url.searchParams.set('muted', '');
      if (existingPage) await page.reload({ waitUntil: 'domcontentloaded' });
      else await page.goto(url.href, { waitUntil: 'domcontentloaded' });
      await page.waitForFunction(() => window.reviewPeers.some(p => p.connectionState === 'connected' &&
        p.getReceivers().some(r => r.track.kind === 'audio')), null, { timeout: 40000 });
      await page.evaluate(() => { window.pc = window.reviewPeers.find(p => p.connectionState === 'connected' &&
        p.getReceivers().some(r => r.track.kind === 'audio')); });
      const sdp = await page.evaluate(() => ({ offer: pc.remoteDescription.sdp, answer: pc.localDescription.sdp }));
      fs.writeFileSync(path.join(output, label + '-offer.sdp'), sdp.offer);
      fs.writeFileSync(path.join(output, label + '-answer.sdp'), sdp.answer);
      return { page, six };
    }
    async function connectLocal(six, uuid) {
      socket.send(JSON.stringify({ request: 'offerSDP', UUID: uuid, streamID: streamId }));
      await until(() => events.some(e => e.UUID === uuid && e.description?.type === 'offer'), 'offer ' + uuid);
      const offer = events.find(e => e.UUID === uuid && e.description?.type === 'offer');
      const page = await browser.newPage();
      await page.goto(`http://127.0.0.1:${server.address().port}`);
      if (repair) {
        for (const pt of [111, 112]) assert(offer.description.sdp.includes('a=rtcp-fb:' + pt + ' nack\r\n'));
      }
      const answer = await page.evaluate(async ({ offer, six, native, repair }) => {
        const pc = window.pc = new RTCPeerConnection({ iceServers: [] });
        pc.ontrack = e => { if (e.track.kind === 'audio') {
          const audio = document.createElement('audio'); audio.autoplay = true;
          audio.srcObject = new MediaStream([e.track]); audio.muted = true;
          document.body.appendChild(audio); audio.play();
        } };
        window.candidates = []; pc.onicecandidate = e => { if (e.candidate) window.candidates.push(e.candidate.toJSON()); };
        await pc.setRemoteDescription(offer);
        const answer = await pc.createAnswer();
        if (six && native) {
          answer.sdp = answer.sdp.replace(/(m=audio .+?UDP\/TLS\/RTP\/SAVPF) /, '$1 112 ')
            .replace('a=rtpmap:111 opus/48000/2', 'a=rtpmap:112 multiopus/48000/6\r\na=fmtp:112 channel_mapping=0,4,1,2,3,5;num_streams=4;coupled_streams=2\r\na=rtpmap:111 opus/48000/2');
        } else if (six) {
          answer.sdp = answer.sdp.replace('opus/48000/2', 'multiopus/48000/6')
            .replace(/(a=fmtp:111[^\r\n]*)/, '$1;channel_mapping=0,4,1,2,3,5;num_streams=4;coupled_streams=2');
        } else answer.sdp = answer.sdp.replace(/(a=fmtp:111[^\r\n]*)/, '$1;stereo=1');
        // Exercise an explicit answer opt-in here. The actual site viewer answers independently.
        if (repair) {
          const pt = six && native ? 112 : 111;
          const line = 'a=rtcp-fb:' + pt + ' nack\r\n';
          if (!answer.sdp.includes(line)) answer.sdp = answer.sdp.replace(
            new RegExp('a=rtpmap:' + pt + ' [^\\r\\n]+\\r\\n'), '$&' + line);
        }
        await pc.setLocalDescription(answer);
        return pc.localDescription;
      }, { offer: offer.description, six, repair, native: opts['native-multiopus'] === 'true' });
      const response = JSON.stringify({ UUID: uuid, streamID: streamId, session: offer.session, description: answer });
      socket.send(relay ? await relay.transform(response, false) : response);
      const forwarded = new Set(); let sent = 0;
      await until(async () => {
        for (let i = 0; i < events.length; ++i) {
          const e = events[i];
          if (e.UUID === uuid && e.candidate && !forwarded.has(i)) {
            await page.evaluate(c => pc.addIceCandidate(c), e.candidate); forwarded.add(i);
          }
        }
        const candidates = await page.evaluate(() => window.candidates);
        while (!relay && sent < candidates.length) socket.send(JSON.stringify({ UUID: uuid, session: offer.session, candidate: candidates[sent++] }));
        return page.evaluate(() => pc.connectionState === 'connected');
      }, 'connected ' + uuid);
      // Apply the target to the negotiated receiver, after track setup.
      if (repair && viewerBuffer) await page.evaluate(ms => {
        pc.getReceivers().find(r => r.track.kind === 'audio').jitterBufferTarget = ms;
      }, viewerBuffer);
      fs.writeFileSync(path.join(output, uuid + '-offer.sdp'), offer.description.sdp);
      fs.writeFileSync(path.join(output, uuid + '-answer.sdp'), answer.sdp);
      return { page, six };
    }
    for (const six of [true, false]) {
      const uuid = six ? 'sixchannelreceiver' : 'stereoreceiver';
      peers.push(await (hosted || siteViewer ? connectViewer : connectLocal)(six, uuid));
    }
    await wait(2000);
    if (relay) {
      const readAudio = page => page.evaluate(async () => {
        const report = await pc.getStats();
        const audio = [...report.values()].find(s => s.kind === 'audio' && s.type === 'inbound-rtp');
        const path = [...report.values()].find(s => s.type === 'candidate-pair' && s.nominated);
        const targetMs = pc.getReceivers().find(r => r.track.kind === 'audio').jitterBufferTarget;
        return { targetMs, nacks: audio.nackCount ?? 0, lost: audio.packetsLost, concealed: audio.concealedSamples,
          rtt: path?.currentRoundTripTime, bufferMs: audio.jitterBufferDelay * 1000 / audio.jitterBufferEmittedCount };
      });
      const initial = await Promise.all(peers.map(p => readAudio(p.page)));
      relay.setLoss(burst);
      await wait(8000);
      relay.setLoss(0);
      await wait(1000);
      report.loss = relay.snapshot().map(({ uuid, ssrc }) => ({ uuid, audio: ssrc[3333333] }));
      const measured = [];
      for (const [index, { page, six }] of peers.entries()) {
        const peer = report.loss.find(r => r.uuid === (six ? 'sixchannelreceiver' : 'stereoreceiver') && r.audio?.dropped);
        assert(peer, 'No controlled audio loss');
        peer.receiver = await readAudio(page);
        peer.nacksDuringLoss = peer.receiver.nacks - initial[index].nacks;
        peer.concealedDuringLoss = peer.receiver.concealed - initial[index].concealed;
        measured.push(peer);
        console.log({ six, ...peer });
      }
      for (const peer of measured) {
        assert(peer.nacksDuringLoss > 0, 'No audio repair requests');
        assert.equal(peer.audio.repaired, peer.audio.dropped, 'Missing audio retransmission');
        assert.equal(peer.receiver.lost, 0, 'Unrepaired audio loss after settling');
        if (siteViewer) assert.equal(peer.concealedDuringLoss, 0, 'Site viewer concealed audio during loss or settling');
      }
    }
    async function measureReceiver({ page, six }, phase) {
      const result = await page.evaluate(async frequencies => {
        const ctx = new AudioContext({ sampleRate: 48000 }); await ctx.resume();
        const track = pc.getReceivers().find(r => r.track.kind === 'audio').track;
        let rawChannels = [];
        const rawSamples = [];
        let reader;
        if (typeof MediaStreamTrackProcessor !== 'undefined') {
          try {
            reader = new MediaStreamTrackProcessor({ track }).readable.getReader();
            (async () => { while (reader) { const next = await reader.read(); if (next.done) break;
              if (!rawChannels.includes(next.value.numberOfChannels)) rawChannels.push(next.value.numberOfChannels);
              for (let ch = 0; ch < next.value.numberOfChannels; ++ch) {
                const plane = new Float32Array(next.value.numberOfFrames);
                next.value.copyTo(plane, { planeIndex: ch, format: 'f32-planar' });
                rawSamples[ch] ||= []; rawSamples[ch].push(...plane);
              }
              next.value.close(); } })().catch(() => {});
          } catch (_) {}
        }
        const source = ctx.createMediaStreamSource(new MediaStream([track]));
        const code = `class Capture extends AudioWorkletProcessor { process(inputs) { if(inputs[0].length) this.port.postMessage(inputs[0].map(c=>Array.from(c))); return true; } } registerProcessor('capture',Capture);`;
        const blob = URL.createObjectURL(new Blob([code], { type: 'application/javascript' }));
        await ctx.audioWorklet.addModule(blob); URL.revokeObjectURL(blob);
        const node = new AudioWorkletNode(ctx, 'capture', { channelCountMode: 'max', channelInterpretation: 'discrete' });
        const mute = ctx.createGain(); mute.gain.value = 0;
        source.connect(node); node.connect(mute); mute.connect(ctx.destination);
        const samples = [];
        node.port.onmessage = e => { for (let ch = 0; ch < e.data.length; ++ch) { samples[ch] ||= []; samples[ch].push(...e.data[ch]); } };
        await new Promise(r => setTimeout(r, 3000));
        source.disconnect(); await ctx.close();
        if (reader) { await reader.cancel(); reader = null; }
        const measure = audio => audio.map(s => frequencies.map(f => {
          let real = 0, imag = 0;
          for (let i = 0; i < s.length; ++i) { real += s[i] * Math.cos(2 * Math.PI * f * i / 48000); imag += s[i] * Math.sin(2 * Math.PI * f * i / 48000); }
          return 2 * Math.hypot(real, imag) / s.length;
        }));
        const matrix = measure(rawSamples), webAudioMatrix = measure(samples);
        const stats = [...(await pc.getStats()).values()];
        const inbound = stats.find(s => s.type === 'inbound-rtp' && s.kind === 'audio');
        return { channels: rawSamples.length, rawChannels, frames: rawSamples[0]?.length, matrix, webAudioMatrix, inbound,
          codec: stats.find(s => s.id === inbound?.codecId), packetsReceived: inbound?.packetsReceived };
      }, frequencies);
      report.receivers.push({ phase, six, ...result });
      console.log(JSON.stringify({ phase, six, channels: result.channels, codec: result.codec?.mimeType }));
      report.audio = (await api('/diagnostics')).audio;
      assert.equal(result.channels, six ? 6 : 2, 'Decoded channel count');
      assert(result.frames > 96000 && result.packetsReceived > 100, 'Sustained audio');
      if (six && mappedDevice) {
        // Route a stereo loopback device in reverse, mute two slots and duplicate both inputs.
        for (const [slot, tone] of [[0, 1], [1, 0], [4, 0], [5, 1]]) {
          const row = result.matrix[slot];
          assert(row[tone] > .0005 && row[tone] > 3 * row[1 - tone], 'Incorrect input for slot ' + (slot + 1));
        }
        for (const row of result.matrix.slice(2, 4)) assert(row.every(v => v < .0001), 'Muted slot leaked');
      } else if (six && opts['stereo-endpoint'] === 'true') {
        assert(result.matrix[0][0] > .005 && result.matrix[1][1] > .005, 'Real endpoint audio');
        for (const row of result.matrix.slice(2)) assert(row.every(v => v < .001), 'Unused channels must be silent');
      } else if (six) for (let ch = 0; ch < 6; ++ch) {
        assert(result.matrix[ch][ch] > .005, 'Missing source channel ' + ch);
        for (let other = 0; other < 6; ++other) if (other !== ch)
          assert(result.matrix[ch][other] < result.matrix[ch][ch] * .1, `Crosstalk ${other} -> ${ch}`);
      }
      else {
        assert(result.matrix.every(row => row.some(v => v > (mappedDevice ? .0003 : .005))), 'Stereo fallback is audible');
        if (report.syntheticCapture) for (let ch = 0; ch < 6; ++ch)
          assert(Math.max(...result.matrix.map(row => row[ch])) > .003, 'Stereo fallback lost source channel ' + ch);
      }
    }
    if (endurance) {
      const rejoin = async () => {
        const uuid = 'probe' + report.reconnects.length;
        const { page, six } = await connectLocal(report.reconnects.length % 2 === 0, uuid);
        try {
          const result = await page.evaluate(async () => {
            const track = pc.getReceivers().find(r => r.track.kind === 'audio').track;
            const reader = new MediaStreamTrackProcessor({ track }).readable.getReader();
            const frames = await Promise.race([(async () => {
              let frames = 0, channels = 0, peak = 0;
              while (frames < 48000) {
                const { value, done } = await reader.read();
                if (done) throw Error('Probe ended');
                const plane = new Float32Array(value.numberOfFrames);
                value.copyTo(plane, { format: 'f32-planar', planeIndex: 0 });
                for (const sample of plane) peak = Math.max(peak, Math.abs(sample));
                frames += value.numberOfFrames;
                channels = value.numberOfChannels;
                value.close();
              }
              return { frames, channels, peak };
            })(), new Promise((_, reject) => setTimeout(() => reject(Error('Probe timeout')), 8000))]);
            await reader.cancel();
            return frames;
          });
          assert(result.channels === (six ? 6 : 2) && result.peak > .01);
          report.reconnects.push({ uuid, ...result });
        } finally {
          socket.send(JSON.stringify({ UUID: uuid, bye: true, streamID: streamId }));
          await page.close();
        }
      };
      report.receivers = await require('./asio-endurance')(peers, { output, seconds, rejoin,
        tones: inputMap.split(',').map(id => report.frequencies[Number(id) - 1]) });
    } else if (asio) {
      const capture = require('./asio-receiver');
      await Promise.all(peers.map(({ page, six }) =>
        capture(page, seconds, six ? 6 : 2, path.join(output, six ? 'six' : 'stereo'))));
      const analysis = spawnSync(opts.python || 'python',
        [path.join(__dirname, 'asio-analyze.py'), output, inputMap, String(seconds)],
        { windowsHide: true, stdio: 'inherit' });
      assert.equal(analysis.status, 0, 'Decoded ASIO signal checks failed');
      const quality = JSON.parse(fs.readFileSync(path.join(output, 'quality.json'), 'utf8'));
      report.receivers = [{ six: true, ...quality.six }, { six: false, ...quality.stereo }];
    } else for (const peer of peers) await measureReceiver(peer, 'initial');
    for (let cycle = 0; cycle < reconnectCycles; ++cycle) {
      const departingIndex = cycle % 2, staying = peers[1 - departingIndex], departing = peers[departingIndex];
      const action = cycle % 3 === 2 ? 'reload' : 'close-and-rejoin';
      const label = `reconnect-${cycle + 1}-${departing.six ? 'six' : 'stereo'}`;
      await staying.page.evaluate(async () => {
        const track = pc.getReceivers().find(r => r.track.kind === 'audio').track.clone();
        const reader = new MediaStreamTrackProcessor({ track }).readable.getReader();
        const stats = [...(await pc.getStats()).values()];
        const inbound = stats.find(s => s.type === 'inbound-rtp' && s.kind === 'audio');
        const watch = window.continuity = { track, reader, running: true, frames: 0, silentFrames: 0,
          channels: [], maxGapMs: 0, packetsBefore: inbound.packetsReceived, last: performance.now() };
        watch.done = (async () => {
          while (watch.running) {
            const { value, done } = await reader.read(); if (done) break;
            const now = performance.now(); watch.maxGapMs = Math.max(watch.maxGapMs, now - watch.last); watch.last = now;
            if (!watch.channels.includes(value.numberOfChannels)) watch.channels.push(value.numberOfChannels);
            let energy = 0;
            for (let ch = 0; ch < value.numberOfChannels; ++ch) {
              const samples = new Float32Array(value.numberOfFrames);
              value.copyTo(samples, { planeIndex: ch, format: 'f32-planar' });
              for (const sample of samples) energy += sample * sample;
            }
            watch.frames += value.numberOfFrames;
            if (energy / (value.numberOfFrames * value.numberOfChannels) < 1e-10) watch.silentFrames += value.numberOfFrames;
            value.close();
          }
        })();
      });
      if (action === 'close-and-rejoin') { await departing.page.close(); await wait(1000); }
      peers[departingIndex] = await connectViewer(departing.six, label, action === 'reload' ? departing.page : undefined);
      await wait(2000);
      const continuity = await staying.page.evaluate(async () => {
        const w = window.continuity;
        w.running = false; await w.reader.cancel(); await w.done; w.track.stop();
        const stats = [...(await pc.getStats()).values()];
        const inbound = stats.find(s => s.type === 'inbound-rtp' && s.kind === 'audio');
        return { frames: w.frames, silentFrames: w.silentFrames, channels: w.channels, maxGapMs: w.maxGapMs,
          packetsBefore: w.packetsBefore, packetsAfter: inbound.packetsReceived, connectionState: pc.connectionState };
      });
      report.reconnects.push({ cycle: cycle + 1, action, rejoinedSix: departing.six, stayingSix: staying.six, continuity });
      assert.equal(continuity.connectionState, 'connected', 'Other viewer disconnected');
      assert.deepEqual(continuity.channels, [staying.six ? 6 : 2], 'Other viewer channel count changed');
      assert(continuity.frames > 96000 && continuity.packetsAfter - continuity.packetsBefore > 100, 'Other viewer stopped receiving');
      assert(continuity.maxGapMs < 1000, 'Other viewer audio stalled for a second');
      assert(continuity.silentFrames < continuity.frames * .01, 'Other viewer audio went silent');
      for (const peer of peers) await measureReceiver(peer, label);
      fs.writeFileSync(path.join(output, 'results.json'), JSON.stringify(report, null, 2));
      console.log(JSON.stringify({ cycle: cycle + 1, action, stayingSix: staying.six, maxGapMs: continuity.maxGapMs }));
    }
    report.audio = (await api('/diagnostics')).audio;
    report.ok = true;
    report.stereoEndpoint = opts['stereo-endpoint'] === 'true';
  } catch (error) { report.error = String(error.stack || error); process.exitCode = 1; }
  finally {
    if (app?.exitCode === null) await api('/commands', { command: 'quit' }).catch(() => {});
    if (app) {
      let timer;
      await Promise.race([app.closed, new Promise(r => { timer = setTimeout(r, 15000); })]);
      clearTimeout(timer);
    }
    if (asio && source?.exitCode === null) {
      fs.writeFileSync(path.join(output, 'stop-reference'), '');
      await Promise.race([source.closed, wait(1500)]);
    }
    if (asio && report.ok) {
      const log = fs.readFileSync(path.join(output, 'publisher.log'), 'utf8');
      report.inputMap = inputMap;
      report.asio = log.match(/ASIO input: ([^\r\n]+)/)?.[1];
      report.callbacks = Number(log.match(/ASIO stopped: (\d+) callbacks, 0 dropped blocks/)?.[1]);
      if (!report.asio || !report.callbacks || source?.exitCode !== 0) {
        report.ok = false;
        report.error = 'Check ASIO callbacks, dropped blocks and source shutdown';
        process.exitCode = 1;
      }
    }
    report.cleanExit = app?.exitCode === 0;
    if (report.ok && !report.cleanExit) { report.ok = false; report.error = 'Publisher did not exit cleanly'; process.exitCode = 1; }
    if (relay) relay.close();
    if (browser) await browser.close();
    for (const child of children) if (child.exitCode === null && child.pid)
      spawnSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { windowsHide: true, stdio: 'ignore' });
    for (const log of logs) fs.closeSync(log);
    if (signal) { for (const ws of signal.clients) ws.terminate(); await new Promise(r => signal.close(r)); }
    if (server) await new Promise(r => server.close(r));
    fs.writeFileSync(path.join(output, 'results.json'), JSON.stringify(report, null, 2));
    if (report.error) console.error(report.error);
  }
})();
