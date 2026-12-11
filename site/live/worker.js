// Runs the browser build of the emulator (manta.js / manta.wasm: the original MStar firmware, statically recompiled, plus the machine model) in a worker
// so the page stays responsive. Messages in: {type:'start', base, cold, overlay}, {type:'key', fn}, {type:'pause', on}, {type:'sound', on}, {type:'reboot-request'}, {type:'usb', image} (a FAT32 disk image built
// by the page from the visitor's files: written to the in-memory file system and hot-plugged as the EXPLORATORY virtual pendrive).
// Out: progress, log, ready, frame, audio {pcm: 48 kHz stereo int16}, stats (heartbeat), rebooting {why, sectors}, crashed {message} (machine stop, wasm trap or uncaught error), error (start failed).
let M = null, usbUnlink = 0, paused = false, lastSeq = 0, stopped = false, lastReason = '', lastNative = '';
const post = (m, t) => self.postMessage(m, t || []);
const crashed = msg => { if (stopped) return; stopped = true; post({ type: 'crashed', message: msg }); };
self.addEventListener('error', e => crashed('uncaught error: ' + (e.message || e)));
self.addEventListener('unhandledrejection', e => crashed('uncaught error: ' + (e.reason && e.reason.message || e.reason)));

let fetchMode = 'default';   // 'reload' = bypass the browser cache (the page's Re-download button)
async function fetchWithProgress(url, label, total) {
  const r = await fetch(url, { cache: fetchMode });
  if (!r.ok) throw new Error(label + ': HTTP ' + r.status);
  const len = +r.headers.get('content-length') || total || 0;
  if (!r.body || !r.body.getReader) { const b = new Uint8Array(await r.arrayBuffer()); post({ type: 'progress', label, got: b.length, total: b.length }); return b; }
  const reader = r.body.getReader(), parts = []; let got = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    parts.push(value); got += value.length;
    post({ type: 'progress', label, got, total: len });
  }
  const out = new Uint8Array(got); let o = 0;
  for (const p of parts) { out.set(p, o); o += p.length; }
  return out;
}

function key(fn) {
  if (!M || stopped) return;
  const n = M.lengthBytesUTF8(fn) + 1, p = M._malloc(n);
  M.stringToUTF8(fn, p, n); M._manta_key(p); M._free(p);
}

// EXPLORATORY DTV audio (--exploratory-dtv-audio): the decoded sound of the audio PID the firmware routes to its audio decoder, 48 kHz stereo
// int16, posted to the page as {type:'audio', pcm} while the page has sound on. While sound flows the worker holds the emulator to the
// sound's real-time pace (at most ~0.35 s ahead of the wall clock); when the emulator is slower the page plays silence in the gaps.
let soundOn = false, aBuf = 0, aSent = 0, aT0 = 0, aLast = 0;
const A_MAX = 9600;
function audioPump() {
  if (!M._manta_audio_read) return;
  if (!aBuf) aBuf = M._malloc(A_MAX * 4);
  const now = performance.now();
  for (;;) {
    const n = M._manta_audio_read(aBuf, A_MAX);
    if (!n) break;
    if (soundOn) {
      if (now - aLast > 500) { aT0 = now; aSent = 0; }   // sound (re)starts: new pacing timeline
      aLast = now; aSent += n;
      const pcm = M.HEAPU8.slice(aBuf, aBuf + n * 4).buffer;
      post({ type: 'audio', pcm }, [pcm]);
    }
    if (n < A_MAX) break;
  }
}
const audioAhead = () => soundOn && performance.now() - aLast < 500 ? aSent / 48 - (performance.now() - aT0) : -1;   // ms of sound ahead of the wall clock

function loop() {
  if (!M || stopped) return;
  if (audioAhead() > 350) { setTimeout(loop, 5); return; }
  if (paused) { post({ type: 'stats', dispatches: M._manta_dispatches(), slice: 0, ms: 0 }); setTimeout(loop, 50); return; }
  let r = 0;
  try {
    const t0 = performance.now(), d0 = M._manta_dispatches();
    while (r === 0 && performance.now() - t0 < 25 && audioAhead() < 350) r = M._manta_step(500000);
    audioPump();
    const seq = M._manta_frame_update();
    if (seq && seq !== lastSeq) {
      lastSeq = seq;
      const w = M._manta_frame_width(), h = M._manta_frame_height(), p = M._manta_frame_rgba();
      const buf = M.HEAPU8.slice(p, p + w * h * 4).buffer;
      post({ type: 'frame', w, h, buf, seq }, [buf]);
    }
    post({ type: 'stats', dispatches: M._manta_dispatches(), slice: M._manta_dispatches() - d0, ms: performance.now() - t0 });
    if (usbUnlink && --usbUnlink === 0) { try { M.FS.unlink('/data/usb.img'); } catch (_) {} post({ type: 'usb', state: 'inserted' }); }   // the device model keeps its own copy
  } catch (err) {
    crashed('the emulator crashed: ' + String(err && err.message || err) + (lastNative ? ' (' + lastNative + ')' : ''));
    return;
  }
  if (r !== 0) {
    // The firmware's own whole-chip reset (after a USB update): hand the flash to the page for a real cold boot instead of reporting a crash.
    if (/whole-chip reset/.test(lastReason)) { reboot('the firmware restarted the TV'); return; }
    crashed('the emulated machine stopped' + (lastReason ? ': ' + lastReason : '') + (lastNative ? ' (' + lastNative + ')' : '')); return;
  }
  setTimeout(loop, 0);
}

// Reboot = power cycle of the same TV: everything the firmware wrote to its flash (the copy-on-write overlay over the original image) is kept and a
// fresh machine (a new WebAssembly instance, so RAM, CPU and devices start from scratch) cold-boots from the reset vector with it. No save state is
// used and nothing is downloaded again: the emulator and the files fetched for the first start are kept in memory (assets).
let assets = null;   // {cfg, base, wasm, files}
function reboot(why) {
  if (!M) return;
  stopped = true;
  let overlay = null, sectors = 0;
  try {
    M.FS.mkdirTree('/data');
    const n = M.lengthBytesUTF8('/data/nvram.cow') + 1, p = M._malloc(n); M.stringToUTF8('/data/nvram.cow', p, n);
    sectors = M._manta_save_flash(p); M._free(p);
    if (sectors > 0) overlay = M.FS.readFile('/data/nvram.cow').slice();
  } catch (err) { post({ type: 'log', s: 'flash overlay not saved: ' + (err && err.message || err) }); }
  post({ type: 'rebooting', why, sectors });
  M = null; lastSeq = 0; lastReason = ''; lastNative = ''; usbUnlink = 0; aBuf = 0;
  setTimeout(() => boot({ cold: true, overlay }), 0);
}

async function boot(m) {
  try {
    const { cfg, base, files: fetched } = assets;
    // compiled once from the downloaded bytes; every (re)boot instantiates it from memory (no second fetch, no recompile)
    if (!assets.module) assets.module = await WebAssembly.compile(assets.wasm);
    const files = {};
    // cold boot (m.cold): no save state; the native CPU starts at the reset vector, with the previous session's flash overlay if there is one
    let args = cfg.args.slice();
    if (m.cold) {
      const i = args.indexOf('--load-state'); if (i >= 0) args.splice(i, 2);
      args = args.filter(a => a !== '--load-state-allow-extra-options');
      args.push('--native-cold-boot');
      if (m.overlay) { files['/data/nvram.cow'] = new Uint8Array(m.overlay); args.push('--nvram', '/data/nvram.cow'); }
    }
    for (const [dst, data] of Object.entries(fetched)) if (!(m.cold && dst === '/data/state.snap')) files[dst] = data;
    post({ type: 'progress', label: 'starting', got: 1, total: 1 });
    if (!self.MantaModule) importScripts(base + 'manta.js' + (cfg.versions && cfg.versions['manta.js'] ? '?v=' + encodeURIComponent(cfg.versions['manta.js']) : ''));
    const mod = await self.MantaModule({
      instantiateWasm: (imports, done) => { WebAssembly.instantiate(assets.module, imports).then(inst => done(inst), err => crashed('wasm instantiation failed: ' + err)); return {}; },
      print: s => { const r = /"reason":\s*"([^"]*)"/.exec(s); if (r) lastReason = r[1]; },   // the machine summary printed when the run ends
      printErr: s => { s = String(s); if (/NATIVE STOP|ERROR|unsupported|stopped/i.test(s)) lastNative = s.slice(0, 200); post({ type: 'log', s: s.slice(0, 300) }); },
      onAbort: what => crashed('the emulator aborted: ' + what),
    });
    for (const [dst, data] of Object.entries(files)) {
      const dir = dst.substring(0, dst.lastIndexOf('/'));
      if (dir) mod.FS.mkdirTree(dir);
      mod.FS.writeFile(dst, data);
    }
    mod.FS.chdir('/');
    const rc = mod.callMain(args);
    if (rc !== 0) throw new Error('the emulator refused to start (exit code ' + rc + ')');
    M = mod; stopped = false;
    post({ type: 'ready', dispatches: M._manta_dispatches(), cold: !!m.cold });
    loop();
  } catch (err) {
    post({ type: 'error', message: String(err && err.message || err) });
  }
}

self.onmessage = async e => {
  const m = e.data;
  if (m.type === 'key') { key(m.fn); return; }
  if (m.type === 'pause') { paused = !!m.on; return; }
  if (m.type === 'sound') { soundOn = !!m.on; aLast = 0; return; }
  if (m.type === 'usb') {
    if (!M || stopped) return;
    try { M.FS.mkdirTree('/data'); M.FS.writeFile('/data/usb.img', new Uint8Array(m.image)); key('usb-insert=/data/usb.img'); usbUnlink = 4; }
    catch (err) { post({ type: 'usb', state: 'failed', message: String(err && err.message || err) }); }
    return;
  }
  if (m.type === 'reboot-request') { if (M && !stopped) reboot('reboot requested'); return; }
  // EXPLORATORY generated HDMI/DVI input: {type:'hdmi', mode:'1920x1080@60'|'off', image: ArrayBuffer (32-bit BMP) | null = built-in picture}
  if (m.type === 'hdmi') {
    if (!M || stopped) return;
    try {
      if (m.mode !== 'off') {
        if (m.image) { M.FS.mkdirTree('/data'); M.FS.writeFile('/data/input.bmp', new Uint8Array(m.image)); key('input-picture=/data/input.bmp'); }
        else key('input-picture=');
      }
      key('hdmi-signal=' + m.mode);
    } catch (err) { post({ type: 'log', s: 'hdmi: ' + (err && err.message || err) }); }
    return;
  }
  // EXPLORATORY antenna: {type:'atv', stations:[{mhz, level, image: ArrayBuffer BMP | null}]} -> atv-stations=MHZ[=FILE][@LEVEL],...
  if (m.type === 'atv') {
    if (!M || stopped) return;
    try {
      M.FS.mkdirTree('/data'); const parts = [];
      m.stations.forEach((s, i) => {
        let item = String(s.mhz);
        if (s.image) { const f = '/data/atv' + i + '.bmp'; M.FS.writeFile(f, new Uint8Array(s.image)); item += '=' + f; }
        let ttx='';if(s.ttx){ttx='/data/atv'+i+'.ttx';M.FS.writeFile(ttx,new Uint8Array(s.ttx));}
        item += '@' + s.level;
        if (s.title || s.text || s.networkId || ttx) item += '|' + (s.title || '') + '|' + (s.text || '').split(/\r?\n/).slice(0, 18).join('~') + '|' + (s.networkId || 0) + (ttx?'|'+ttx:'');
        parts.push(item);
      });
      key('atv-stations=' + parts.join(','));
    } catch (err) { post({ type: 'log', s: 'atv: ' + (err && err.message || err) }); }
    return;
  }
  // EXPLORATORY DTV broadcast: {type:'dtv', ts: ArrayBuffer (built by live/dtvts.js), mhz} -> dtv-stations=MHZ|8|/data/dtv-user.ts
  if (m.type === 'dtv') {
    if (!M || stopped) return;
    try { M.FS.mkdirTree('/data'); M.FS.writeFile('/data/dtv-user.ts', new Uint8Array(m.ts)); key('dtv-stations=' + m.mhz + '|8|/data/dtv-user.ts'); }
    catch (err) { post({ type: 'log', s: 'dtv: ' + (err && err.message || err) }); }
    return;
  }
  if (m.type !== 'start' || M || assets) return;
  try {
    const base = m.base; if (m.reload) fetchMode = 'reload';
    const cfg = await (await fetch(base + 'config.json', { cache: 'no-store' })).json();
    const wasm = await fetchWithProgress(base + 'manta.wasm' + (cfg.versions && cfg.versions['manta.wasm'] ? '?v=' + encodeURIComponent(cfg.versions['manta.wasm']) : ''), 'emulator', cfg.sizes && cfg.sizes['manta.wasm']);
    const files = {};
    for (const [dst, src] of Object.entries(cfg.files)) {
      if (m.cold && dst === '/data/state.snap') continue;
      files[dst] = await fetchWithProgress(base + src, src.split('/').pop(), cfg.sizes && cfg.sizes[src]);
    }
    assets = { cfg, base, wasm, files };
    await boot(m);
  } catch (err) {
    post({ type: 'error', message: String(err && err.message || err) });
  }
};
