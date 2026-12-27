// Render the benchmark independently of the publisher and its clock.
exports.render = () => {
  document.body.style.margin = 0;
  const canvas = document.querySelector('canvas');
  canvas.width = 1920;
  canvas.height = 1080;
  canvas.style.width = '100vw';
  canvas.style.height = '100vh';
  document.body.style.overflow = 'hidden';
  const gl = canvas.getContext('webgl2', { powerPreference: 'high-performance', antialias: false });
  if (!gl) throw Error('WebGL2 unavailable');
  const debug = gl.getExtension('WEBGL_debug_renderer_info');
  const renderer = debug ? gl.getParameter(debug.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
  if (/swiftshader|llvmpipe/i.test(renderer)) throw Error('No GPU renderer');
  const program = gl.createProgram();
  function attach(type, code) {
    const shader = gl.createShader(type);
    gl.shaderSource(shader, '#version 300 es\n' + code);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(shader));
    gl.attachShader(program, shader);
  }
  attach(gl.VERTEX_SHADER, `
    void main() {
      vec2 p = vec2(gl_VertexID == 1 ? 3. : -1., gl_VertexID == 2 ? 3. : -1.);
      gl_Position = vec4(p, 0., 1.);
    }`);
  attach(gl.FRAGMENT_SHADER, `
    precision highp float;
    uniform float time;
    uniform int picture;
    out vec4 color;
    float hash(vec2 v) {
      vec3 p = fract(vec3(v.xyx) * vec3(.1031,.103,.0973));
      p += dot(p,p.yzx + 33.33);
      return fract((p.x+p.y)*p.z);
    }
    float noise(vec2 p) {
      vec2 i=floor(p), f=fract(p);
      f=f*f*(3.-2.*f);
      return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),
                 mix(hash(i+vec2(0,1)),hash(i+vec2(1,1)),f.x),f.y);
    }
    float terrain(vec2 p) {
      float v=0., w=.5;
      for(int i=0;i<6;i++){
        v+=noise(p)*w;
        p=mat2(1.6,-1.2,1.2,1.6)*p;
        w*=.51;
      }
      return v;
    }
    float turn(float z) { return 8.*sin(z*.028)+5.*sin(z*.043); }
    void main() {
      vec2 uv=gl_FragCoord.xy/vec2(1920.,1080.);
      vec2 p=(uv-.5)*vec2(1.78,1.);
      float z=time*28., pan=(turn(z+24.)-turn(z))/24.;
      float x=p.x+pan;
      vec3 fog=vec3(.84,.88,.91);
      vec3 c=mix(fog,vec3(.14,.47,.79),max(p.y*2.,0.));
      float mountains=.44*terrain(vec2(3.*x,z*.002))-.08;
      if(p.y<mountains) {
        float rock=terrain(vec2(x*22.,p.y*50.)+z*.004);
        c=mix(vec3(.2,.31,.35),fog,rock*.7+.2);
        if(p.y+rock*.1>.26) c+=vec3(.22);
      }
      if(p.y<-.005){
        float d=-1.65/p.y;
        float t=d+z, lateral=d*x+turn(z)-turn(t);
        vec2 at=vec2(lateral,t);
        float detail=terrain(at*2.);
        c=mix(vec3(.10,.22,.07),vec3(.69,.68,.26),detail);
        if(abs(lateral)<5.){
          c=vec3(.13+.27*detail);
          if(abs(lateral)>4.6) c=mix(vec3(.87,.18,.10),vec3(.94),step(.5,fract(t*.26)));
          if(abs(abs(lateral)-1.6)<.075 && fract(t*.1)<.52) c=vec3(.97);
        }
        c*=.75+.25*smoothstep(.26,.54,noise(at*.11));
        c=mix(c,fog,1.-exp(-d*.009));
      }
      // The center of each swatch is the reference for decoded RGB error.
      if(uv.y>.37 && uv.y<.64 && uv.x>.25 && uv.x<.75) {
        int i=int((uv.x-.25)*16.);
        vec3 swatch=vec3(i&1,(i>>1)&1,(i>>2)&1);
        c=.1+.8*swatch;
      }
      // Same 12-bit complementary marker as FrameTrace, below the swatches.
      int cell=int(floor((gl_FragCoord.x-540.)/30.));
      if(uv.y>.10 && uv.y<.23 && cell>=0 && cell<28) {
        if(cell==0 || cell==27) c=vec3(1,0,1);
        else if(cell==1 || cell==26) c=vec3(0,1,1);
        else c=vec3(float(((picture >> ((cell-2)%12)) & 1) ^ (cell>=14 ? 1 : 0)));
      }
      color=vec4(c,1.);
    }`);
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(program));
  gl.useProgram(program);
  const time = gl.getUniformLocation(program, 'time');
  const picture = gl.getUniformLocation(program, 'picture');
  window.presentations = 0;
  function draw(t) {
    gl.uniform1i(picture, window.presentations & 4095);
    gl.uniform1f(time, (t / 1000) % 120);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    window.presentations++;
    requestAnimationFrame(draw);
  }
  requestAnimationFrame(draw);
  return renderer;
};

// Run in the receiver page with spout_test_sender --pattern=timestamp on
// the same machine. Browser presentation callbacks can skip decoded frames.
exports.watchTimestamps = () => {
  const video = document.querySelector('video');
  const canvas = document.createElement('canvas');
  canvas.width = 320;
  canvas.height = 80;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  ctx.imageSmoothingEnabled = false;
  const result = window.frameTimes = { observations: 0, ages: [], repeated: 0, reversed: 0 };
  let previous;
  function read(now, metadata) {
    video.requestVideoFrameCallback(read);
    const w = video.videoWidth, h = video.videoHeight;
    result.observations++;
    ctx.drawImage(video, w / 4, 3 * h / 16, w / 2, h / 4, 0, 0, 320, 80);
    const top = ctx.getImageData(0, 20, 320, 1).data;
    const bottom = ctx.getImageData(0, 60, 320, 1).data;
    let stamp = 0;
    for (let bit = 0; bit < 16; ++bit) {
      const pos = (10 + 20 * bit) * 4;
      if (Math.abs(top[pos] - bottom[pos]) < 128) return;
      if (bottom[pos] > top[pos]) stamp |= 1 << bit;
    }
    const display = Math.floor(performance.timeOrigin + metadata.expectedDisplayTime);
    const age = (display - stamp) & 0xffff;
    if (age >= 3000) return;
    const source = display - age;
    if (source === previous) result.repeated++;
    if (source < previous) result.reversed++;
    previous = source;
    result.ages.push(age);
  }
  video.requestVideoFrameCallback(read);
};

exports.quality = async (colorBars = false) => {
  // spout_test_sender draws eight RGB bars across the top eighth.
  const bars = [[180,60,60], [60,180,60], [60,60,180], [180,180,60],
    [60,180,180], [180,60,180], [128,128,128], [240,240,240]];
  const hdBars = [[191,191,191], [191,191,0], [0,191,191], [0,191,0],
    [191,0,191], [191,0,0], [0,0,191], [0,0,0]];
  let hdBarMaxError = 0, grayMaxError = 0;
  const video = document.querySelector('video');
  const view = document.createElement('canvas');
  view.width = 1920;
  view.height = 1080;
  const ctx = view.getContext('2d', { willReadFrequently: true });
  let total = 0, worst = 0, paddingMax = null;
  const decodedRgb = [];
  const sample = new VideoFrame(video);
  const colorSpace = sample.colorSpace.toJSON();
  const yuv = [];
  if (colorBars && sample.displayWidth * 9 === sample.displayHeight * 16 && ['NV12', 'I420'].includes(sample.format)) {
    for (let i = 0; i < 8; ++i) {
      const rect = { x: Math.floor((i + .5) * sample.displayWidth / 16) * 2,
        y: Math.floor(sample.displayHeight / 32) * 2, width: 2, height: 2 };
      const bytes = new Uint8Array(sample.allocationSize({rect}));
      const layout = await sample.copyTo(bytes, {rect});
      yuv.push([bytes[0], bytes[layout[1].offset], bytes[layout[2]?.offset ?? layout[1].offset+1]]);
    }
  }
  sample.close();
  for (let frame = 0; frame < 6; ++frame) {
    await new Promise(r => setTimeout(r, 120));
    // The reference sender is 16:9. Sample the centers of its swatches
    // independently of the encoded size, and verify any black margins.
    const w = video.videoWidth, h = video.videoHeight;
    const scale = Math.min(w / view.width, h / view.height);
    const width = Math.round(view.width * scale), height = Math.round(view.height * scale);
    const x = Math.floor((w - width) / 2), y = Math.floor((h - height) / 2);
    if (colorBars && (x >= 8 || y >= 8)) {
      for (const side of [0, 1]) {
        const px = x ? (side ? w - 1 : 0) : Math.floor(w / 2);
        const py = y ? (side ? h - 1 : 0) : Math.floor(h / 2);
        ctx.drawImage(video, px, py, 1, 1, 0, 0, 1, 1);
        const [r, g, b] = ctx.getImageData(0, 0, 1, 1).data;
        paddingMax = Math.max(paddingMax ?? 0, r, g, b);
      }
    }
    ctx.drawImage(video, x, y, width, height, 0, 0, view.width, view.height);
    for (let i = 0; i < 8; ++i) {
      const data = colorBars ? ctx.getImageData(120 + i * 240, 67, 1, 1).data
        : ctx.getImageData(540 + i * 120, 544, 1, 1).data;
      if (!frame) decodedRgb.push(Array.from(data.slice(0, 3)));
      if (colorBars) {
        const patch = ctx.getImageData(120 + i * 240, 202, 1, 1).data;
        const gray = ctx.getImageData(120 + i * 240, 337, 1, 1).data;
        for (let ch = 0; ch < 3; ++ch) {
          hdBarMaxError = Math.max(hdBarMaxError, Math.abs(patch[ch] - hdBars[i][ch]));
          grayMaxError = Math.max(grayMaxError, Math.abs(gray[ch] - Math.round(i * 255 / 7)));
        }
      }
      for (let ch = 0; ch < 3; ++ch) {
        const expected = colorBars ? bars[i][ch] : (i & (1 << ch) ? 229.5 : 25.5);
        const delta = Math.abs(data[ch] - expected);
        total += delta;
        worst = Math.max(worst, delta);
      }
    }
  }
  return { swatchMeanError: total / 144, swatchMaxError: worst, decodedRgb, colorSpace, yuv, paddingMax,
    ...(colorBars && {hdBarMaxError, grayMaxError}) };
};

// Count only sampled picture changes. Even a narrow canvas read can stall
// presentation callbacks, so report missed samples separately from repeats.
exports.watchMotion = () => {
  const video = document.querySelector('video');
  const canvas = document.createElement('canvas');
  canvas.width = 640;
  canvas.height = 1;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const stats = { presented: 0, distinct: 0, unreadable: 0, repeats: 0, skippedCallbacks: 0 };
  const initial = video.getVideoPlaybackQuality();
  let previous, lastPresented, readMs = 0;
  function read(now, metadata) {
    callback = video.requestVideoFrameCallback(read);
    if (lastPresented !== undefined) stats.skippedCallbacks += metadata.presentedFrames - lastPresented - 1;
    lastPresented = metadata.presentedFrames;
    stats.presented++;
    const start = performance.now();
    ctx.drawImage(video, 0, Math.floor(.84 * video.videoHeight), video.videoWidth, 1, 0, 0, 640, 1);
    const row = ctx.getImageData(0, 0, 640, 1).data;
    readMs += performance.now() - start;
    const ends = [];
    for (let x = 0; x < 640; ++x)
      if (row[4*x] > 160 && row[4*x+1] < 100 && row[4*x+2] > 160) ends.push(x);
    if (ends.length < 6) { stats.unreadable++; return; }
    const step = (ends.at(-1) + 1 - ends[0]) / 28;
    const sample = cell => row[4 * Math.floor(ends[0] + (cell + .5) * step)];
    let id = 0;
    for (let bit = 0; bit < 12; ++bit) {
      const difference = sample(bit + 2) - sample(bit + 14);
      if (Math.abs(difference) < 128) { stats.unreadable++; return; }
      if (difference > 0) id |= 1 << bit;
    }
    if (previous === id) stats.repeats++;
    else stats.distinct++;
    previous = id;
  }
  const started = performance.now();
  let callback = video.requestVideoFrameCallback(read);
  window.finishMotion = () => {
    const elapsedMs = performance.now() - started;
    video.cancelVideoFrameCallback(callback);
    const final = video.getVideoPlaybackQuality();
    return { ...stats, elapsedMs, meanReadMs: stats.presented ? readMs / stats.presented : null,
      playbackDrops: final.droppedVideoFrames - initial.droppedVideoFrames };
  };
};
