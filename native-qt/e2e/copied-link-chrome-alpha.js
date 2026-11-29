'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const { chromium } = require('playwright');

async function readPlayback(page) {
  return page.evaluate(async () => {
    const [id, peer] = Object.entries(window.session?.rpcs || {}).find(([, p]) => p.packedAlpha) || [];
    const result = { ready: !!peer?.packedAlpha?.ready, announcements: window.reviewAnnouncements || 0 };
    if (!result.ready) return result;
    const stats = Array.from((await peer.getStats()).values());
    result.frames = stats.find(s => s.type === 'inbound-rtp' && s.kind === 'video')?.framesDecoded || 0;
    const rendered = getRenderedRemoteElement(id);
    if (!rendered || !result.frames) return result;
    const canvas = document.createElement('canvas');
    canvas.width = 160; canvas.height = 90;
    const ctx = canvas.getContext('2d');
    ctx.drawImage(rendered, 0, 0, 160, 90);
    const { data } = ctx.getImageData(0, 0, 160, 90);
    let blue = 0, clear = 0;
    for (let i = 0; i < data.length; i += 4) {
      if (data[i + 3] < 12) ++clear;
      if (data[i + 3] > 240 && data[i] < 64 && Math.abs(data[i + 1] - 96) < 32 && data[i + 2] > 220) ++blue;
    }
    return { ...result, foreground: blue / 14400, transparent: clear / 14400 };
  });
}

(async () => {
  const url = fs.readFileSync(0, 'utf8').trim();
  const channel = process.argv[2] || 'chrome';
  const browser = await chromium.launch({ channel, args: ['--autoplay-policy=no-user-gesture-required'] });
  try {
    const page = await browser.newPage();
    await page.addInitScript(require('./drop-first-alpha-announcement'));
    await page.goto(url, { waitUntil: 'domcontentloaded' });
    for (const dropFirst of [false, true]) {
      if (dropFirst) {
        await page.evaluate(() => sessionStorage.setItem('reviewDelayAnnouncement', '1'));
        await page.reload({ waitUntil: 'domcontentloaded' });
      }
      const deadline = Date.now() + 45000;
      let result;
      do {
        result = await readPlayback(page);
        if (result.foreground > .25 && result.transparent > .25 && result.frames >= 10) break;
        await page.waitForTimeout(500);
      } while (Date.now() < deadline);
      console.log(JSON.stringify({ channel, dropFirst, ...result }));
      assert(result.foreground > .25 && result.transparent > .25 && result.frames >= 10, 'Layered window must decode with blue and transparent pixels');
      if (dropFirst) assert(result.announcements >= 2, 'Sender must recover after the first announcement is lost');
    }
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
