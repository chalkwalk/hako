// SPDX-License-Identifier: MIT
// The Apps page's logic (website/static/apps/catalogue.mjs) under node, against a launcher made
// here that speaks sdk/appsysex.h: a catalogue's install list (the app first), paths the launcher
// would refuse caught before anything is sent, the free space checked, a sha256 that differs
// stopping the install, and the message for a browser that can't reach the unit.
//
//     node tests/host/catalogue_test.mjs '<paths.c cases as JSON>'
import { createHash } from 'node:crypto';
import * as C from '../../website/static/apps/catalogue.mjs';

let bad = 0, n = 0;
function check(ok, what) {
  n++;
  if (!ok) { bad++; console.log('FAIL catalogue:', what); }
}
async function throwsWith(f, text) {
  try { await f(); } catch (e) { return e.message.includes(text) ? true : e.message; }
  return 'no error';
}

const sha = b => createHash('sha256').update(b).digest('hex');
const bytes = (s, len) => new Uint8Array(Buffer.from(s.repeat(Math.ceil(len / s.length)).slice(0, len)));
const files = {
  'https://x/SHUTTLE.APP': bytes('app', 1500),
  'https://x/ACID.MOD': bytes('acid', 700),
  'https://x/GM.FNT': bytes('font', 1100),
};
const entry = (path, url) => ({ path, url, size: files[url].length, sha256: sha(files[url]) });
const good = () => ({
  name: 'Shuttle', version: '1.0', folder: 'SHUTTLE', app: 'SHUTTLE.APP',
  files: [entry('SHUTTLE/MODULES/ACID.MOD', 'https://x/ACID.MOD'), entry('SHUTTLE/SHUTTLE.APP', 'https://x/SHUTTLE.APP'),
          entry('SHUTTLE/GM.FNT', 'https://x/GM.FNT')],
  bytes: 3300,
});
const fetcher = async url => {
  if (!files[url]) throw new Error(url + ': 404');
  return files[url];
};

// A launcher: the messages of sdk/appsysex.h, the disk a map of path -> bytes.
function decode7(d) {
  const out = [];
  for (let i = 0; i < d.length; i += 8) {
    const top = d[i];
    for (let k = 1; k < 8 && i + k < d.length; k++) out.push(d[i + k] | ((top >> (k - 1)) & 1) << 7);
  }
  return new Uint8Array(out);
}
function launcher({ version = 'launcher 8', freeKB = 100000 } = {}) {
  const disk = new Map(), sent = [];
  let file = null, data = [], ran = null, queue = [];
  const reply = (cmd, payload = []) => queue.push([cmd, ...payload]);
  const ack = seq => reply(0x40, [seq & 0x7F, seq >> 7 & 0x7F]);
  const le = (b, o) => b[o] | b[o + 1] << 8 | b[o + 2] << 16 | b[o + 3] << 24;
  const link = {
    send(m) {
      sent.push(m);
      const cmd = m[5], body = m.slice(6, -1);
      if (cmd === 1) reply(0x41, [...Buffer.from(version)]);
      else if (cmd === 9 && version >= 'launcher 8') reply(0x42, [...Buffer.from(String(freeKB))]);
      else if (cmd === 6) {
        const f = decode7(body);
        const path = Buffer.from(f.subarray(0, 32)).toString().replace(/\0.*$/, '');
        if (!C.pathOk(path)) return reply(0x7F, [9, ...Buffer.from('bad file name or size')]);
        file = { path, size: le(f, 32) }, data = [];
        ack(0);
      } else if (cmd === 2) { file = null, data = [], ran = decode7(body); ack(0); }
      else if (cmd === 3) { data.push(...decode7(body.slice(2))); ack(body[0] | body[1] << 7); }
      else if (cmd === 7) {
        const p = file.path.includes('/') ? file.path : file.path.replace('.APP', '') + '/' + file.path;
        disk.set(p, new Uint8Array(data));
        ack(0);
      } else if (cmd === 4) { ran = { header: ran, block: new Uint8Array(data) }; ack(0); }
      else reply(0x7F, [8, ...Buffer.from('unknown command')]);
    },
    async reply() { return queue.shift() || null; },
  };
  return { link, disk, sent, ran: () => ran };
}

const cases = JSON.parse(process.argv[2] || '[]');

// the install list: the app first, as the launcher's NAME.APP; then the files in order
const p = C.plan(good());
check(p.map(s => s.path).join(' ') === 'SHUTTLE.APP SHUTTLE/MODULES/ACID.MOD SHUTTLE/GM.FNT',
      'the install list, the app first: ' + p.map(s => s.path).join(' '));
check(p[0].url === 'https://x/SHUTTLE.APP' && p[0].size === 1500, 'the app keeps its url and size');

// every path the launcher refuses, refused here before anything is sent (tests/host/paths.c)
check(cases.length >= 20, 'the launcher\'s path cases read: ' + cases.length);
for (const [c, ok] of cases) {
  if (c.endsWith('.APP') && !c.includes('/')) continue;           // (the app's name: its own check)
  const path = c;
  const cat = good();                                             // as an app SYNTH's catalogue
  cat.folder = 'SYNTH', cat.app = 'SYNTH.APP';
  cat.files.forEach(f => { f.path = f.path.replace('SHUTTLE/SHUTTLE.APP', 'SYNTH/SYNTH.APP').replace('SHUTTLE/', 'SYNTH/'); });
  cat.files[0].path = path;
  const u = launcher();
  const r = await throwsWith(() => C.install(cat, { link: u.link, fetch: fetcher }), path);
  check(ok ? r !== true : r === true && u.sent.length === 0, `${path}: ${ok ? 'taken' : 'refused before sending'} (${r})`);
}
for (const app of ['LONGNAME9.APP', 'synth.app', 'APP.BIN', 'OTHER.APP']) {
  const cat = good();
  cat.app = app;
  check((await throwsWith(() => C.plan(cat), app)) === true, `the app ${app} refused`);
}
{
  const cat = good();
  cat.files[0].path = 'OTHER/X.MOD';
  check((await throwsWith(() => C.plan(cat), 'OTHER/X.MOD')) === true, 'a file outside the app\'s folder refused');
}

// the free space: refused before a byte is written, saying how much
{
  const u = launcher({ freeKB: 2 });
  const r = await throwsWith(() => C.install(good(), { link: u.link, fetch: fetcher }),
                             'not enough room on the unit\'s disk: 2 KB free, 4 KB needed');
  check(r === true && u.disk.size === 0 && !u.sent.some(m => m[5] === 6), 'too little room: refused, nothing written (' + r + ')');
  check(C.roomProblem(good(), 4) === null, 'room enough: no problem');
}

// a sha256 that differs: the install stops, nothing written
{
  const cat = good();
  cat.files[2].sha256 = '0'.repeat(64);
  const u = launcher();
  const r = await throwsWith(() => C.install(cat, { link: u.link, fetch: fetcher }), 'SHUTTLE/GM.FNT');
  check(r === true && u.disk.size === 0, 'a sha256 that differs stops the install, nothing written (' + r + ')');
}

// a good install: each file on the disk as the catalogue has it, the app in its folder
{
  const u = launcher();
  const said = [];
  await C.install(good(), { link: u.link, fetch: fetcher, log: s => said.push(s) });
  check(u.disk.size === 3 && sha(u.disk.get('SHUTTLE/SHUTTLE.APP')) === good().files[1].sha256
        && sha(u.disk.get('SHUTTLE/GM.FNT')) === good().files[2].sha256, 'installed: ' + [...u.disk.keys()].join(' '));
}

// launcher 7 can't say how much room there is: the install goes on and says so
{
  const u = launcher({ version: 'launcher 7' });
  const said = [];
  await C.install(good(), { link: u.link, fetch: fetcher, log: s => said.push(s) });
  check(u.disk.size === 3 && said.some(s => s.includes('launcher 7')), 'launcher 7: installed, the room unchecked said: ' + said.join(' | '));
}

// Try it: from RAM; a catalogue that needs its files has them installed first
{
  const app = new Uint8Array(32 + 600);
  app.set(Buffer.from('eapp'), 0);
  files['https://x/HELLO.APP'] = app;
  const cat = { name: 'Hello', folder: 'HELLO', app: 'HELLO.APP', files: [entry('HELLO/HELLO.APP', 'https://x/HELLO.APP')], bytes: app.length };
  let u = launcher();
  await C.tryIt(cat, { link: u.link, fetch: fetcher });
  check(u.ran() && u.ran().block.length === 600 && u.disk.size === 0, 'Try it: run from RAM, the disk untouched');
  const needs = good();
  needs.needs_files = true;
  files['https://x/SHUTTLE.APP'] = app;
  needs.files[1] = entry('SHUTTLE/SHUTTLE.APP', 'https://x/SHUTTLE.APP');
  u = launcher();
  const said = [];
  await C.tryIt(needs, { link: u.link, fetch: fetcher, log: s => said.push(s) });
  check(u.ran() && [...u.disk.keys()].sort().join(' ') === 'SHUTTLE/GM.FNT SHUTTLE/MODULES/ACID.MOD'
        && said.some(s => /files/.test(s)), 'Try it, needs its files: they first, said; the app from RAM: ' + [...u.disk.keys()]);
}

// the browser: no Web MIDI, SysEx refused, or not a secure page: the one message
const secure = { protocol: 'https:', hostname: 'hako.example' };
const yes = { requestMIDIAccess: async () => ({ outputs: new Map(), inputs: new Map() }) };
check((await C.midiAccess({}, secure)).problem === C.NEEDS, 'no navigator.requestMIDIAccess: ' + C.NEEDS);
check((await C.midiAccess({ requestMIDIAccess: async () => { throw new Error('denied'); } }, secure)).problem === C.NEEDS,
      'SysEx refused: the message');
check((await C.midiAccess(yes, { protocol: 'http:', hostname: 'hako.example' })).problem === C.NEEDS, 'http: the message');
check((await C.midiAccess(yes, { protocol: 'http:', hostname: 'localhost' })).access, 'localhost counts as secure');
check((await C.midiAccess(yes, secure)).access, 'https with Web MIDI: access');
check(C.NEEDS === "needs Chrome or Edge, over https, with the unit's launcher menu showing", 'the message\'s words');

console.log(`${bad ? 'FAIL' : 'ok'} catalogue_test.mjs: ${n} checks`);
process.exit(bad ? 1 : 0);
