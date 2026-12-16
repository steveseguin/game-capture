// Run inside the local receiver page. Keep the original channel planes before
// the browser maps a multichannel track onto the default stereo sound card.
async function record({ seconds, channels }) {
  const tracks = pc.getReceivers().map(r => r.track);
  const makeReader = kind => new MediaStreamTrackProcessor({
    track: tracks.find(t => t.kind === kind), maxBufferSize: 100
  }).readable.getReader();
  const audio = makeReader('audio'), video = makeReader('video');
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = 8;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const samples = window.captured = new Float32Array((seconds + 5) * 48000 * channels);
  const frames = [], flashes = [];
  const stats = async () => [...(await pc.getStats()).values()].filter(s => s.type === 'inbound-rtp');
  const before = await stats();
  let length = 0, bright = false;
  async function read(reader, process) {
    for (;;) {
      const { value, done } = await reader.read();
      if (done) return;
      try { process(value, performance.now()); } finally { value.close(); }
    }
  }
  const recording = Promise.all([
    read(audio, (frame, ms) => {
      if (frame.numberOfChannels !== channels || frame.sampleRate !== 48000)
        throw Error('Unexpected decoded audio format');
      frames.push([length / channels, ms, frame.timestamp]);
      const size = frame.numberOfFrames * channels;
      frame.copyTo(samples.subarray(length, length + size), { planeIndex: 0, format: 'f32' });
      length += size;
    }),
    read(video, (frame, ms) => {
      ctx.drawImage(frame, 0, 0, 8, 8);
      const white = ctx.getImageData(2, 2, 1, 1).data[0] > 180;
      if (white && !bright) flashes.push(ms);
      bright = white;
    })
  ]);
  try {
    await Promise.race([recording, new Promise(r => setTimeout(r, seconds * 1000))]);
  } finally {
    await Promise.all([audio.cancel(), video.cancel()]);
  }
  await recording;
  return { before, after: await stats(), length, frames, flashes, channels };
}

module.exports = async function capture(page, seconds, channels, prefix) {
  const fs = require('node:fs');
  const data = await page.evaluate(record, { seconds, channels });
  fs.writeFileSync(prefix + '.json', JSON.stringify(data));
  // Avoid pushing the entire recording through a single DevTools message.
  const file = fs.openSync(prefix + '.f32', 'w');
  try {
    const step = 1 << 20;
    for (let start = 0; start < data.length; start += step) {
      const encoded = await page.evaluate(([start, end]) => new Promise((resolve, reject) => {
        const reader = new FileReader();
        reader.onload = () => resolve(reader.result.split(',')[1]);
        reader.onerror = () => reject(reader.error);
        reader.readAsDataURL(new Blob([window.captured.subarray(start, end)]));
      }), [start, Math.min(start + step, data.length)]);
      fs.writeFileSync(file, Buffer.from(encoded, 'base64'));
    }
  } finally { fs.closeSync(file); }
};
