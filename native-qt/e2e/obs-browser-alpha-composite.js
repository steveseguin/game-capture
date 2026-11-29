'use strict';

// Read the packaged GUI's copied URL from stdin and measure the OBS program scene.
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const portable = require('./quality-obs-receiver');
const [root, output, ffmpeg] = process.argv.slice(2);
const viewerUrl = fs.readFileSync(0, 'utf8').trim();
assert(new URL(viewerUrl).searchParams.has('view'), 'Clipboard does not contain a viewer URL');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

async function measure(client, scene, label, background) {
  const deadline = Date.now() + 45000;
  const location = path.join(output, label + '.png');
  let backdropFraction = 0, foregroundFraction = 0;
  do {
    const { imageData } = await client.request('GetSourceScreenshot', {
      sourceName: scene, imageFormat: 'png', imageWidth: 160, imageHeight: 90
    });
    const png = Buffer.from(imageData.split(',')[1], 'base64');
    fs.writeFileSync(location, png);
    const rgb = execFileSync(ffmpeg, ['-v', 'error', '-i', 'pipe:0', '-frames:v', '1',
      '-f', 'rawvideo', '-pix_fmt', 'rgb24', 'pipe:1'], { input: png, windowsHide: true });
    assert.equal(rgb.length, 160 * 90 * 3);
    let backdrop = 0, foreground = 0;
    for (let i = 0; i < rgb.length; i += 3) {
      if (background.every((v, c) => Math.abs(v - rgb[i + c]) <= 20)) ++backdrop;
      if (rgb[i] < 64 && Math.abs(rgb[i + 1] - 96) < 32 && rgb[i + 2] > 220) ++foreground;
    }
    backdropFraction = backdrop / (160 * 90);
    foregroundFraction = foreground / (160 * 90);
    if (backdropFraction > .25 && foregroundFraction > .25) return { backdropFraction, foregroundFraction };
    await sleep(350);
  } while (Date.now() < deadline);
  throw Error(label + ' composite failed ' + JSON.stringify({ backdropFraction, foregroundFraction }));
}

(async () => {
  const obs = await portable.start(root, output, {
    requireNinjaPlugin: false, softwareWebGL: process.argv.includes('--software-webgl')
  });
  try {
    const client = obs.client;
    const scene = 'Browser Alpha ' + Date.now(), background = scene + ' background';
    const source = scene + ' viewer';
    await client.request('CreateScene', { sceneName: scene });
    await client.request('SetCurrentProgramScene', { sceneName: scene });
    const kinds = (await client.request('GetInputKindList')).inputKinds;
    const color = kinds.find(kind => kind === 'color_source_v3') || kinds.find(kind => kind.startsWith('color_source'));
    assert(color && kinds.includes('browser_source'), 'Missing color or browser source');
    await client.request('CreateInput', { sceneName: scene, inputName: background, inputKind: color,
      inputSettings: { width: 1280, height: 720, color: 0xff00ff00 }, sceneItemEnabled: true });
    await client.request('CreateInput', { sceneName: scene, inputName: source, inputKind: 'browser_source',
      inputSettings: { url: viewerUrl, width: 1280, height: 720 }, sceneItemEnabled: true });
    const actual = await client.request('GetInputSettings', { inputName: source });
    assert.equal(actual.inputSettings.url, viewerUrl);
    let green;
    try {
      green = await measure(client, scene, 'over-green', [0, 255, 0]);
    } catch (error) {
      // Distinguish a missing receiver picture from unavailable WebGL in
      // the same OBS browser renderer. Keep the failed composite as evidence.
      const probe = path.join(output, 'renderer.html');
      fs.writeFileSync(probe, `<body style="margin:0"><script>
        document.body.style.background = document.createElement('canvas').getContext('webgl') ? '#00ff00' : '#ff00ff';
      </script></body>`);
      await client.request('SetInputSettings', { inputName: source, inputSettings: { is_local_file: true, local_file: probe } });
      await sleep(4000);
      const { imageData } = await client.request('GetSourceScreenshot', {
        sourceName: source, imageFormat: 'png', imageWidth: 160, imageHeight: 90
      });
      const pixel = execFileSync(ffmpeg, ['-v', 'error', '-i', 'pipe:0', '-vf', 'crop=2:2',
        '-frames:v', '1', '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'],
        { input: Buffer.from(imageData.split(',')[1], 'base64'), windowsHide: true }).subarray(0, 3);
      console.log('OBS WebGL probe (green=available, magenta=unavailable):', [...pixel]);
      throw error;
    }
    await client.request('SetInputSettings', { inputName: background, inputSettings: { color: 0xffff00ff } });
    const magenta = await measure(client, scene, 'over-magenta', [255, 0, 255]);
    fs.writeFileSync(path.join(output, 'composite.json'), JSON.stringify({ green, magenta }, null, 2));
    console.log('OBS Browser Source preserved foreground and both OBS backdrops');
  } finally {
    await portable.stop(obs);
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
