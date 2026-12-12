// Converts the visitor's own picture / video / sound into the MPEG-TS clip the EXPLORATORY DTV input broadcasts (MPEG-2 video 720x576@25 +
// MP2 audio, PIDs 0x100/0x101 like tools/make_dtv_ts.py expects), entirely in the browser with ffmpeg.wasm (LGPL/GPL core, loaded on first use
// from jsDelivr, ~32 MB, cached by the browser). Nothing leaves the visitor's computer. This is a host-side helper: it only prepares the aerial
// content; the TV firmware still decodes the tables and routes the streams itself.
// In: {video: {name, type, data: ArrayBuffer} | null, audio: {name, type, data} | null, seconds}   Out: progress {pct, text}, done {ts: ArrayBuffer, seconds}, error {message}
const CORE = 'https://cdn.jsdelivr.net/npm/@ffmpeg/core@0.12.10/dist/umd/';
let core = null;
const post = (m, t) => self.postMessage(m, t || []);

async function load() {
  if (core) return core;
  post({ type: 'progress', pct: 0, text: 'Downloading the converter (about 32 MB, once)…' });
  importScripts(self.CORE_URL || CORE + 'ffmpeg-core.js');
  core = await createFFmpegCore({ locateFile: p => (self.CORE_URL ? self.CORE_URL.replace(/[^/]*$/, '') : CORE) + p });
  return core;
}

const isImage = f => /^image\//.test(f.type) || /\.(png|jpe?g|gif|webp|bmp)$/i.test(f.name);
const ext = n => (/\.([a-z0-9]{1,5})$/i.exec(n) || [, 'bin'])[1].toLowerCase();

self.onmessage = async e => {
  const { video, audio } = e.data;
  const limit = Math.max(2, Math.min(120, +e.data.seconds || 30));
  try {
    const c = await load();
    let duration = 0, log = [];
    c.setLogger(l => {
      log.push(l.message); if (log.length > 60) log.shift();
      const d = /Duration: (\d+):(\d+):([\d.]+)/.exec(l.message); if (d && !duration) duration = +d[1] * 3600 + +d[2] * 60 + +d[3];
    });
    c.setProgress(({ time }) => { const t = time / 1e6, total = Math.min(limit, duration || limit); if (t > 0) post({ type: 'progress', pct: Math.min(99, Math.round(100 * t / total)), text: 'Converting… ' + Math.min(99, Math.round(100 * t / total)) + '%' }); });
    const args = ['-hide_banner'], files = [];
    let vIn = -1, aIn = -1, n = 0;
    if (video) {
      const name = 'v.' + ext(video.name); c.FS.writeFile(name, new Uint8Array(video.data)); files.push(name);
      if (isImage(video)) args.push('-loop', '1', '-framerate', '25', '-i', name); else args.push('-i', name);
      vIn = n++;
    }
    if (audio) { const name = 'a.' + ext(audio.name); c.FS.writeFile(name, new Uint8Array(audio.data)); files.push(name); args.push('-i', name); aIn = n++; }
    if (vIn < 0) { args.push('-f', 'lavfi', '-i', 'color=c=black:s=720x576:r=25'); vIn = n++; }
    const stillPicture = !video || isImage(video);
    let silent = -1;
    if (aIn < 0 && stillPicture) { args.push('-f', 'lavfi', '-i', 'anullsrc=r=48000:cl=stereo'); silent = n++; }
    args.push('-map', vIn + ':v:0');
    if (aIn >= 0) args.push('-map', aIn + ':a:0');
    else if (silent >= 0) args.push('-map', silent + ':a:0');
    else args.push('-map', vIn + ':a:0?');   // the video's own sound, if it has one
    // a still picture with a sound file lasts as long as the sound; a still picture alone gets 10 s; everything is capped at `limit`
    const t = stillPicture && aIn < 0 ? Math.min(10, limit) : limit;
    args.push('-t', String(t));
    if (stillPicture && aIn >= 0) args.push('-shortest');
    args.push('-vf', 'scale=720:576:force_original_aspect_ratio=decrease,pad=720:576:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=25,format=yuv420p',
      '-c:v', 'mpeg2video', '-b:v', '1200k', '-maxrate', '1800k', '-bufsize', '1835k', '-g', '12', '-bf', '2', '-aspect', '4:3',
      '-c:a', 'mp2', '-b:a', '128k', '-ar', '48000', '-ac', '2',
      '-f', 'mpegts', '-mpegts_service_id', '1', '-mpegts_start_pid', '256', 'out.ts');
    post({ type: 'progress', pct: 0, text: 'Converting…' });
    const rc = c.exec(...args);
    let out = null; try { out = c.FS.readFile('out.ts'); } catch (_) {}
    for (const f of files.concat(['out.ts'])) { try { c.FS.unlink(f); } catch (_) {} }
    c.reset && c.reset();
    if (rc !== 0 || !out || out.length < 188 * 10) throw new Error('ffmpeg could not convert it: ' + (log.filter(l => /error|invalid|could not|no such|unsupported/i.test(l)).slice(-2).join(' / ') || 'exit code ' + rc));
    const ts = out.slice().buffer;
    post({ type: 'done', ts, seconds: Math.round(Math.min(t, duration || t)) }, [ts]);
  } catch (err) {
    post({ type: 'error', message: String(err && err.message || err) });
  }
};
