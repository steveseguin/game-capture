// Analyze both decoded Chrome tracks in place. Keep at most one minute of
// markers and counters per page, regardless of the duration of the session.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { setTimeout: wait } = require('node:timers/promises');

async function observe({ channels, tones }) {
  const reader = kind => new MediaStreamTrackProcessor({
    track: pc.getReceivers().find(r => r.track.kind === kind).track, maxBufferSize: 100
  }).readable.getReader();
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = 8;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const input = new Float32Array(480);
  const filters = Array.from({ length: channels }, () => new Float64Array(6));
  const sample = Array.from({ length: channels }, () => new Float32Array(4800));
  const cycles = tones.map(f => Array.from({ length: 4800 }, (_, i) => {
    const t = 2 * Math.PI * f * i / 48000;
    return [Math.sin(t), Math.cos(t)];
  }));
  // FL, FR, C, LFE, SL, SR. All inputs in endurance mode carry distinct tones.
  const stereoSlots = [[0, 2, 3, 4], [1, 2, 3, 5]];
  function fresh() {
    return { timeOrigin: performance.timeOrigin, frames: 0, videoFrames: 0, maxVideoGapMs: 0,
      videoStalls: [], peaks: Array(channels).fill(0), floor: Array(channels).fill(1),
      high: Array(channels).fill(0), clips: 0, gaps: 0, maxBlockMs: 0, impulses: 0,
      routingErrors: 0, spectrumChecks: 0, markers: [], flashes: [] };
  }
  const inbound = async () => [...(await pc.getStats()).values()]
    .find(s => s.type === 'inbound-rtp' && s.kind === 'audio');
  let previous = await inbound(), batch = fresh(), total = 0, last = 0;
  let bright = false, quiet = false, failure = '', lastVideo = 0;
  // The same 6th order Butterworth high pass at 6 kHz as asio-analyze.py.
  // Preserve state across both callback and report boundaries.
  const stages = [[.20822075,.84028692,.18834516],[1,.94280904,.33333333],[1,1.19543396,.69059892]];
  function audio(frame, ms) {
    if (frame.numberOfChannels !== channels || frame.sampleRate !== 48000 || frame.numberOfFrames !== 480)
      throw Error('Unexpected PCM format');
    if (last) batch.maxBlockMs = Math.max(batch.maxBlockMs, ms - last);
    last = ms;
    const part = total % 100;
    for (let ch = 0; ch < channels; ch++) {
      frame.copyTo(input, { format: 'f32-planar', planeIndex: ch });
      const state = filters[ch];
      let peak = 0, sum = 0, high = 0;
      for (let i = 0; i < 480; ++i) {
        let v = input[i];
        peak = Math.max(peak, Math.abs(v));
        sum += v*v;
        for (let k = 0; k < 3; k++) {
          const b = stages[k], at = k*2, x = v*b[0];
          v = x + state[at];
          state[at] = -2*x + b[1]*v + state[at+1];
          state[at+1] = x - b[2]*v;
        }
        if (total || i >= 96) high = Math.max(high, Math.abs(v));
      }
      const rms = Math.sqrt(sum/480);
      if (!Number.isFinite(rms)) throw Error('Invalid samples');
      batch.peaks[ch] = Math.max(batch.peaks[ch], peak);
      batch.floor[ch] = Math.min(batch.floor[ch], rms);
      batch.high[ch] = Math.max(batch.high[ch], high);
      if (peak >= .99) batch.clips++;
      if (rms < .005) batch.gaps++;
      if (high > .005) batch.impulses++;
      if (!ch) {
        const dip = rms < (channels === 6 ? .034 : .051);
        if (!quiet && dip && total) batch.markers.push(ms);
        quiet = dip;
      }
      if (part < 10) {
        sample[ch].set(input, part*480);
        if (part === 9) {
          for (const slot of channels === 6 ? [ch] : stereoSlots[ch]) {
            let s = 0, c = 0;
            for (let i = 0; i < 4800; i++) {
              s += sample[ch][i] * cycles[slot][i][0];
              c += sample[ch][i] * cycles[slot][i][1];
            }
            batch.spectrumChecks++;
            // The LFE contribution to stereo is half level, even during dips.
            if (Math.hypot(s, c)/2400 < (channels === 6 ? .01 : .005)) batch.routingErrors++;
          }
        }
      }
    }
    total++;
    batch.frames += 480;
  }
  function video(frame, ms) {
    if (lastVideo) {
      batch.maxVideoGapMs = Math.max(batch.maxVideoGapMs, ms-lastVideo);
      if (ms-lastVideo >= 150) batch.videoStalls.push([lastVideo, ms]);
    }
    lastVideo = ms;
    batch.videoFrames++;
    ctx.drawImage(frame, 0, 0, 8, 8);
    const white = ctx.getImageData(2, 2, 1, 1).data[0] > 180;
    if (white && !bright) batch.flashes.push(ms);
    bright = white;
  }
  async function read(stream, process) {
    for (;;) {
      const { done, value } = await stream.read();
      if (done) throw Error('Track ended');
      try { process(value, performance.now()); } finally { value.close(); }
    }
  }
  Promise.all([read(reader('audio'), audio), read(reader('video'), video)])
    .catch(e => { failure = String(e); });
  window.snapshot = async () => {
    const current = await inbound();
    if (failure || pc.connectionState !== 'connected' || !current) throw Error(failure || 'Receiver lost');
    const result = batch;
    batch = fresh();
    for (const key of ['packetsReceived','packetsLost','concealedSamples',
      'insertedSamplesForDeceleration','removedSamplesForAcceleration'])
      result[key] = current[key] - previous[key];
    result.duration = (current.timestamp - previous.timestamp)/1000;
    previous = current;
    return result;
  };
}

module.exports = async function endurance(peers, opts) {
  const { output, seconds, tones, rejoin } = opts;
  const log = path.join(output, 'endurance.jsonl');
  const summaries = [];
  await Promise.all(peers.map(p => p.page.evaluate(observe, { channels: p.six ? 6 : 2, tones })));
  const start = performance.now();
  let nextJoin = Math.min(seconds/2, 1800);
  for (let target = Math.min(60, seconds); ; target = Math.min(seconds, target+60)) {
    if (target >= nextJoin) {
      await wait(Math.max(0, start + nextJoin*1000 - performance.now()));
      await rejoin();
      nextJoin += 1800;
    }
    await wait(Math.max(0, start + target*1000 - performance.now()));
    const rows = await Promise.all(peers.map(p => p.page.evaluate(() => window.snapshot())));
    fs.appendFileSync(log, JSON.stringify({ target, rows }) + '\n');
    summaries.push(rows);
    if (target === seconds) break;
  }
  const result = peers.map((p, index) => {
    const rows = summaries.map(r => r[index]);
    const sum = key => rows.reduce((s, r) => s+r[key], 0);
    const audio = rows.flatMap(r => r.markers);
    const flashes = rows.flatMap(r => r.flashes);
    const offsets = [];
    let v = 0;
    for (const a of audio) {
      while (v < flashes.length && flashes[v] < a-300) v++;
      if (v < flashes.length && flashes[v] < a+300) offsets.push(flashes[v++] - a);
    }
    function median(values) { return values.sort((a,b) => a-b)[Math.floor(values.length/2)]; }
    const edge = Math.max(3, Math.floor(offsets.length/4));
    return { six: p.six, samples: sum('frames'), packets: sum('packetsReceived'), lost: sum('packetsLost'),
      videoFrames: sum('videoFrames'), maxVideoGapMs: Math.max(...rows.map(r => r.maxVideoGapMs)),
      concealed: sum('concealedSamples'), clips: sum('clips'), gaps: sum('gaps'), impulses: sum('impulses'),
      routingErrors: sum('routingErrors'), spectrumChecks: sum('spectrumChecks'), markers: audio.length,
      flashes: flashes.length, pairs: offsets.length, maxBlockMs: Math.max(...rows.map(r => r.maxBlockMs)),
      driftMs: median(offsets.slice(-edge))-median(offsets.slice(0,edge)),
      medianOffsetMs: median(offsets.slice()), maxOffsetMs: Math.max(...offsets.map(Math.abs)) };
  });
  fs.writeFileSync(path.join(output, 'endurance.json'), JSON.stringify(result, null, 2));
  console.log(result);
  for (const r of result) {
    assert(Math.abs(r.samples/48000 - seconds) < seconds*.001+.2 && r.packets >= seconds*45);
    assert.equal(r.lost + r.concealed + r.clips + r.gaps + r.impulses + r.routingErrors, 0);
    assert(r.pairs >= Math.floor(seconds/2)-1 && Math.abs(r.driftMs) < 80 && r.maxOffsetMs < 150);
  }
  assert(!/source xruns [1-9]/.test(fs.readFileSync(path.join(output, 'source.log'), 'utf8')));
  return result;
};
