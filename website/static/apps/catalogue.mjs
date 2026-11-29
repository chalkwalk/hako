// SPDX-License-Identifier: MIT
// The Apps page's logic, apart from the page so node can test it (tests/host/catalogue.py): what a
// catalogue installs and in what order, the checks made before anything is sent, and the launcher's
// SysEx (sdk/appsysex.h) over a link: { send(bytes), reply(ms) -> Promise<[cmd, ...payload] | null> }.
//
// A catalogue (JSON, at a URL):
//   { "name": "Shuttle", "version": "1.0", "folder": "SHUTTLE", "app": "SHUTTLE.APP",
//     "files": [{ "path": "SHUTTLE/MODULES/ACID.MOD", "url": "...", "size": N, "sha256": "..." }, ...],
//     "bytes": TOTAL, "needs_files": false, "about": "one line" }
// The app is one of the files, at FOLDER/APP; every file is inside FOLDER/.

export const NEEDS = "needs Chrome or Edge, over https, with the unit's launcher menu showing";

const HEAD = [0xF0, 0x7D, 0x45, 0x4C, 0x5A];
const PING = 1, BEGIN = 2, DATA = 3, RUN = 4, MENU = 5, FILE = 6, WRITE = 7, FREE = 9, FILE_LONG = 10;
const ACK = 0x40, HELLO = 0x41, R_FREE = 0x42, NAK = 0x7F, CHUNK = 512;

// as the launcher's asx_path_ok (sdk/appsysex.h) and `hako install`; 128: ASX_PATH_MAX (FILE_LONG)
const PATH_OK = /^([A-Z0-9_-]{1,8}\.APP|[A-Z0-9_-]{1,8}(\/[A-Z0-9_-]{1,8})*\/[A-Z0-9_-]{1,15}\.[A-Z0-9_-]{1,3})$/;
export const pathOk = p => typeof p === 'string' && p.length <= 128 && PATH_OK.test(p);
// launcher 7's rule, which FILE carries (path[32]); a longer or deeper path goes as FILE_LONG (launcher 8)
export const fitsFile = p => p.length <= 32 && p.split('/').length <= 3;

export function crc32(data) {
  let c, crc = 0xFFFFFFFF;
  for (const b of data) {
    c = (crc ^ b) & 0xFF;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    crc = (crc >>> 8) ^ c;
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

export function encode7(data) {
  const out = [];
  for (let i = 0; i < data.length; i += 7) {
    const g = data.subarray(i, i + 7);
    let top = 0;
    g.forEach((b, k) => { top |= (b >> 7) << k; });
    out.push(top);
    g.forEach(b => out.push(b & 0x7F));
  }
  return out;
}

const le32 = v => [v & 255, v >>> 8 & 255, v >>> 16 & 255, v >>> 24 & 255];
export const message = (cmd, payload = []) => [...HEAD, cmd, ...payload, 0xF7];
const text = r => String.fromCharCode(...r);

// The install list: the files in the catalogue's order, then the app last (as the launcher's
// NAME.APP, which it puts in NAME/), so an install cut short leaves no app in the menu without its
// files. Throws, naming the path, on anything the launcher would
// refuse, so nothing is sent for a catalogue that can't be installed whole.
export function plan(cat) {
  const folder = cat.folder;
  if (!/^[A-Z0-9_-]{1,8}$/.test(folder || '')) throw new Error(`the folder ${folder}: 1-8 of A-Z 0-9 _ -`);
  if (cat.app !== folder + '.APP') throw new Error(`the app ${cat.app}: it must be ${folder}.APP`);
  const app = (cat.files || []).find(f => f.path === folder + '/' + cat.app);
  if (!app) throw new Error(`the app ${cat.app}: not among the files as ${folder}/${cat.app}`);
  const rest = cat.files.filter(f => f !== app);
  for (const f of rest)
    if (!pathOk(f.path) || !f.path.startsWith(folder + '/'))
      throw new Error(`${f.path}: not a path the launcher takes in ${folder}/`);
  return [...rest, { ...app, path: cat.app }];
}

const bytesOf = cat => cat.bytes ?? cat.files.reduce((s, f) => s + f.size, 0);

// null, or why the files won't fit in freeKB
export function roomProblem(cat, freeKB) {
  const need = Math.ceil(bytesOf(cat) / 1024);
  return need > freeKB ? `not enough room on the unit's disk: ${freeKB} KB free, ${need} KB needed` : null;
}

// { access } or { problem: NEEDS }: Web MIDI with SysEx, on a secure page (localhost counts)
export async function midiAccess(nav, loc) {
  const secure = loc.protocol === 'https:' || ['localhost', '127.0.0.1', '[::1]'].includes(loc.hostname);
  if (!secure || !nav || !nav.requestMIDIAccess) return { problem: NEEDS };
  try {
    return { access: await nav.requestMIDIAccess({ sysex: true }) };
  } catch (e) {
    return { problem: NEEDS };
  }
}

async function sha256hex(data) {
  const h = new Uint8Array(await crypto.subtle.digest('SHA-256', data));
  return [...h].map(b => b.toString(16).padStart(2, '0')).join('');
}

// Every file fetched and checked against the catalogue before any is sent.
async function fetchAll(steps, fetch) {
  const out = [];
  for (const s of steps) {
    const data = await fetch(s.url);
    if (data.length !== s.size || (await sha256hex(data)) !== s.sha256)
      throw new Error(`${s.path}: the download differs from the catalogue (size or sha256); nothing installed`);
    out.push(data);
  }
  return out;
}

// One message, its ACK waited for (three tries); a NAK throws with the launcher's reason.
async function exchange(link, m, seq, timeout = 2000) {
  for (let attempt = 0; attempt < 3; attempt++) {
    link.send(m);
    const r = await link.reply(timeout);
    if (!r) continue;
    if (r[0] === NAK) throw new Error('the launcher refused: ' + text(r.slice(2)) + ' (code ' + r[1] + ')');
    if (r[0] === ACK && (r[1] | r[2] << 7) === seq) return;
  }
  throw new Error('no answer from the launcher');
}

async function hello(link) {
  for (let i = 0; i < 3; i++) {
    link.send(message(PING));
    const r = await link.reply(1000);
    if (r && r[0] === HELLO) return text(r.slice(1));
  }
  throw new Error('no answer: ' + NEEDS);
}

// The launcher's menu answering (an app using reload.h is asked to go there; the page reopens
// the port as the launcher comes back on USB, which is why reopen is the caller's).
export async function launcher(link, reopen, log = () => {}) {
  let who = await hello(link);
  if (who.startsWith('launcher')) return { link, who };
  link.send(message(MENU));
  const r = await link.reply(2000);
  if (!r || r[0] !== ACK) throw new Error('the app did not go to the menu: ' + NEEDS);
  log('to the launcher\'s menu ...');
  for (let i = 0; i < 40; i++) {
    await new Promise(res => setTimeout(res, 500));
    const l = reopen ? reopen() : link;
    if (l) try { who = await hello(l); if (who.startsWith('launcher')) return { link: l, who }; } catch (e) { /* not yet */ }
  }
  throw new Error('the launcher did not come back on USB');
}

const version = who => parseInt((who.match(/launcher (\d+)/) || [])[1] || '0', 10);

// FREE [path]: [KB free, the cluster in bytes, the bytes path takes now]
async function free(link, path = '') {
  link.send(message(FREE, [...new TextEncoder().encode(path)]));
  const r = await link.reply(3000);
  if (r && r[0] === NAK) throw new Error('the launcher refused: ' + text(r.slice(2)));
  if (!r || r[0] !== R_FREE) throw new Error('no answer to the free space question');
  return text(r.slice(1)).split(' ').map(v => parseInt(v, 10));
}

const onDisk = path => path.includes('/') ? path : path.replace(/\.APP$/, '') + '/' + path;

// The bytes the steps need on the disk: each file in whole clusters, less what the files they
// replace take now (given back as each is written again).
async function needed(link, steps, cluster) {
  let need = 0;
  for (const f of steps)
    need += Math.ceil(f.size / cluster) * cluster - ((await free(link, onDisk(f.path)))[2] || 0);
  return Math.max(0, need);
}

async function sendFile(link, path, data, progress) {
  const p = new TextEncoder().encode(path), sums = [...le32(data.length), ...le32(crc32(data))];
  if (fitsFile(path)) {
    const info = new Uint8Array(40);
    info.set(p), info.set(sums, 32);
    await exchange(link, message(FILE, encode7(info)), 0);
  } else
    await exchange(link, message(FILE_LONG, encode7(Uint8Array.from([...sums, ...p]))), 0);
  for (let seq = 0, off = 0; off < data.length; seq++, off += CHUNK) {
    await exchange(link, message(DATA, [seq & 0x7F, seq >> 7 & 0x7F, ...encode7(data.subarray(off, off + CHUNK))]), seq);
    progress(off + CHUNK);
  }
  await exchange(link, message(WRITE), 0, 10000);   // writing the flash takes a while
}

// Install the catalogue's steps (all of them, or those given) on the unit's disk.
async function installSteps(cat, steps, { link, fetch, log = () => {}, progress = () => {}, reopen }) {
  let data = await fetchAll(steps, fetch);
  const l = await launcher(link, reopen, log);
  if (version(l.who) < 8) {                 // launcher 7: two folders deep at most, in 32 bytes
    const deep = steps.filter(f => !fitsFile(f.path)).map(f => f.path);
    if (deep.length) {
      log(`${l.who} writes files two folders deep and 32 bytes long at most: left out ${deep.join(', ')} (a newer Hako takes them)`);
      data = data.filter((d, i) => !deep.includes(steps[i].path));
      steps = steps.filter(f => !deep.includes(f.path));
    }
  }
  if (version(l.who) >= 8) {
    const [kb, cluster = 512] = await free(l.link);     // (512: an early launcher 8 gave KB alone)
    const problem = roomProblem({ bytes: await needed(l.link, steps, cluster) }, kb);
    if (problem) throw new Error(problem);
  } else
    log(`${l.who} can't say how much room the disk has; installing anyway (a newer Hako can)`);
  const total = data.reduce((s, d) => s + d.length, 0);
  let done = 0;
  for (let i = 0; i < steps.length; i++) {
    log(`installing ${steps[i].path} (${Math.ceil(data[i].length / 1024)} KB)`);
    await sendFile(l.link, steps[i].path, data[i], k => progress(Math.min(done + k, done + data[i].length) / total));
    done += data[i].length;
  }
  return l;
}

// Install: every file, each checked, then the app as FOLDER/FOLDER.APP.
export async function install(cat, opts) {
  const steps = plan(cat);
  await installSteps(cat, steps, opts);
  (opts.log || (() => {}))(`installed ${cat.name}: it is in the launcher's menu as ${cat.folder}`);
}

// An LZ4 block (lz4.org's block format, as sdk/lz4.h and tools/hako/lz4.py): exactly size bytes, or
// throws; the same checks as theirs.
export function lz4Decode(s, size) {
  const out = new Uint8Array(size);
  let i = 0, o = 0;
  const more = n => { for (let b = 255; b === 255; n += b) { if (i >= s.length) throw new Error('lz4: cut off in a length'); b = s[i++]; } return n; };
  while (i < s.length) {
    const t = s[i++];
    const lit = (t >> 4) === 15 ? more(15) : t >> 4;
    if (lit > s.length - i || o + lit > size) throw new Error('lz4: literals past the end');
    out.set(s.subarray(i, i + lit), o), i += lit, o += lit;
    if (i === s.length) break;
    if (s.length - i < 2) throw new Error('lz4: cut off in an offset');
    const off = s[i] | s[i + 1] << 8;
    i += 2;
    if (off === 0 || off > o) throw new Error('lz4: an offset before the start');
    const m = ((t & 15) === 15 ? more(15) : t & 15) + 4;
    if (o + m > size) throw new Error('lz4: a match past the end');
    for (let k = 0; k < m; k++, o++) out[o] = out[o - off];
  }
  if (o !== size) throw new Error('lz4: the block is not the size the header gives');
  return out;
}

// An app file as a RAM run takes it: format 1. Format 2 (hako pack --lz4, as apps are kept on the
// disk) unpacked: the header the same but its format, and +0x18 (the packed length) cleared.
export function appForRam(app, name = 'the app') {
  if (app.length < 32 || text(app.subarray(0, 4)) !== 'eapp') throw new Error(`${name}: not an app (hako pack)`);
  const le = o => (app[o] | app[o + 1] << 8 | app[o + 2] << 16 | app[o + 3] << 24) >>> 0;
  if (le(4) === 1) return app;
  if (le(4) !== 2 || 32 + le(24) > app.length) throw new Error(`${name}: an app format this page doesn't know`);
  const block = lz4Decode(app.subarray(32, 32 + le(24)), le(12));
  const out = new Uint8Array(32 + block.length);
  out.set(app.subarray(0, 32)), out.set(block, 32);
  out[4] = 1, out.fill(0, 24, 28);
  return out;
}

// Try it: the app from RAM, the disk untouched; unless the app needs its files there
// (needs_files), which are installed first.
export async function tryIt(cat, opts) {
  const log = opts.log || (() => {});
  const steps = plan(cat);
  const app = appForRam((await fetchAll(steps.slice(-1), opts.fetch))[0], cat.app);  // before anything is sent
  let link = opts.link;
  if (cat.needs_files && steps.length > 1) {
    log(`${cat.name} needs its files on the unit's disk: installing them first, the app runs from RAM`);
    link = (await installSteps(cat, steps.slice(0, -1), opts)).link;
  }
  const l = await launcher(link, opts.reopen, log);
  const block = app.subarray(32);
  await exchange(l.link, message(BEGIN, encode7(app.subarray(0, 32))), 0);
  for (let seq = 0, off = 0; off < block.length; seq++, off += CHUNK)
    await exchange(l.link, message(DATA, [seq & 0x7F, seq >> 7 & 0x7F, ...encode7(block.subarray(off, off + CHUNK))]), seq);
  await exchange(l.link, message(RUN), 0);
  log(`${cat.name} is starting, from RAM`);
}
