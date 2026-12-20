// SmartBin CRM: руководитель, водители и их урны.
// Авторизация: заголовок X-Auth = "m:<PIN руководителя>" или "d:<id водителя>:<код водителя>".
// GET  /api/crm          -> { role, me, drivers, bins, log }
// POST /api/crm {op,...} -> изменения (руководитель: всё; водитель: bin.collect, bin.note)
import { randomInt } from 'node:crypto';
import { getCache } from '@vercel/functions';
import { cors, body, num } from './_state.js';

const KEY = 'crm-v1';
let mem = null;
const COLORS = ['#63B0FF', '#7BE495', '#F2A93B', '#C792EA', '#FF8A65', '#4DD0E1', '#F06292', '#AED581'];
const KINDS = ['Двор', 'Остановка', 'Парк', 'ТРЦ', 'Школа', 'Рынок', 'Стенд'];

// Код водителя случайный: предсказуемых стартовых кодов нет ни в исходниках, ни после сброса базы.
const newCode = () => String(randomInt(100000, 1000000));

function seed() {
  const names = ['Ерлан С.', 'Айдос К.', 'Мурат Б.', 'Данияр Т.', 'Нуржан А.', 'Серик О.'];
  const plates = ['031 KMZ 02', '118 AST 02', '442 ECO 02', '507 KMZ 02', '720 ALA 02', '905 BIN 02'];
  return {
    drivers: names.map((n, i) => ({ id: 'd' + (i + 1), name: n, phone: '+7 701 ' + (100 + i * 37) + ' ' + (10 + i * 7) + ' ' + (20 + i * 3),
      plate: plates[i], code: newCode(), color: COLORS[i], active: true, created: Date.now() })),
    bins: {}, seq: { driver: 6, bin: 312 }, log: [{ t: Date.now(), who: 'система', text: 'Создана база: 6 водителей, 312 урн по районам' }]
  };
}
async function load() {
  try { const v = await getCache().get(KEY); if (v) return v; } catch (e) {}
  if (!mem) await save(seed());   // сохраняем сразу, чтобы коды совпадали у всех экземпляров функции
  return mem;
}
async function save(s) {
  mem = s;
  try { await getCache().set(KEY, s, { ttl: 365 * 24 * 3600, tags: ['crm'] }); } catch (e) {}
}
function who(req, s) {
  const a = String(req.headers['x-auth'] || '');
  if (a.startsWith('m:') && process.env.CONTROL_PIN && a.slice(2) === process.env.CONTROL_PIN) return { role: 'manager', name: 'Руководитель' };
  const m = a.match(/^d:([\w-]+):(\d{4,6})$/);
  if (m) { const d = s.drivers.find(x => x.id === m[1] && x.active !== false); if (d && d.code === m[2]) return { role: 'driver', id: d.id, name: d.name }; }
  return { role: 'guest' };
}
const str = (v, n) => String(v == null ? '' : v).trim().slice(0, n);
function log(s, me, text) { s.log.unshift({ t: Date.now(), who: me.name, text }); s.log = s.log.slice(0, 300); }
function pub(s, me) {
  const drivers = s.drivers.map(d => { const o = { ...d }; if (me.role !== 'manager') delete o.code; if (me.role === 'guest') delete o.phone; return o; });
  return { ok: true, role: me.role, me, drivers, bins: s.bins, seq: s.seq, log: me.role === 'manager' ? s.log.slice(0, 120) : [] };
}
function driverFields(b, cur) {
  const o = {};
  if (b.name !== undefined) { o.name = str(b.name, 40); if (!o.name) return { err: 'Укажите имя водителя' }; }
  if (b.phone !== undefined) o.phone = str(b.phone, 24);
  if (b.plate !== undefined) o.plate = str(b.plate, 16).toUpperCase();
  if (b.code !== undefined) { o.code = str(b.code, 6); if (!/^\d{4,6}$/.test(o.code)) return { err: 'Код водителя: 4–6 цифр' }; }
  if (b.color !== undefined) o.color = /^#[0-9a-f]{6}$/i.test(b.color) ? b.color : (cur && cur.color) || COLORS[0];
  if (b.active !== undefined) o.active = !!b.active;
  return { o };
}
function binFields(b, s) {
  const o = {};
  if (b.addr !== undefined) { o.addr = str(b.addr, 80); if (!o.addr) return { err: 'Укажите адрес' }; }
  if (b.d !== undefined) { o.d = Math.round(num(b.d, -1)); if (o.d < 0 || o.d > 7) return { err: 'Выберите район' }; }
  if (b.kind !== undefined) { o.kind = str(b.kind, 20); if (!KINDS.includes(o.kind)) o.kind = 'Двор'; }
  if (b.vol !== undefined) { o.vol = Math.round(num(b.vol, 240)); if (![10, 120, 240, 660, 1100].includes(o.vol)) o.vol = 240; }
  if (b.driver !== undefined) { o.driver = b.driver ? str(b.driver, 12) : null; if (o.driver && !s.drivers.some(d => d.id === o.driver)) return { err: 'Нет такого водителя' }; }
  if (b.note !== undefined) o.note = str(b.note, 200);
  if (b.x !== undefined && b.y !== undefined) { o.x = Math.max(20, Math.min(980, Math.round(num(b.x, 500)))); o.y = Math.max(20, Math.min(540, Math.round(num(b.y, 300)))); }
  return { o };
}
const binId = v => /^SB-\d{4}$/.test(String(v || '')) ? String(v) : null;

export default async function handler(req, res) {
  cors(res);
  res.setHeader('Access-Control-Allow-Headers', 'Content-Type, X-Auth');
  if (req.method === 'OPTIONS') return res.status(204).end();
  const s = await load();
  const me = who(req, s);
  if (req.method === 'GET') return res.status(200).json(pub(s, me));
  if (req.method !== 'POST') return res.status(405).json({ ok: false });
  const b = body(req) || {};
  const op = String(b.op || '');
  if (op === 'login') return me.role === 'guest' ? res.status(401).json({ ok: false, error: 'Неверный код' }) : res.status(200).json(pub(s, me));
  if (me.role === 'guest') return res.status(401).json({ ok: false, error: 'Войдите как руководитель или водитель' });
  const isM = me.role === 'manager';
  const fail = (e, c) => res.status(c || 400).json({ ok: false, error: e });

  if (op === 'bin.collect' || op === 'bin.note') {
    const id = binId(b.id); if (!id) return fail('Нет такой урны');
    const cur = s.bins[id] || {};
    if (!isM && cur.driver !== undefined && cur.driver !== me.id && !b.mine) return fail('Это не ваша урна', 403);
    if (op === 'bin.collect') { s.bins[id] = { ...cur, lastDone: Date.now() }; log(s, me, 'Вывез урну ' + id); }
    else { s.bins[id] = { ...cur, note: str(b.note, 200) }; log(s, me, 'Заметка к ' + id + ': ' + str(b.note, 60)); }
    await save(s); return res.status(200).json(pub(s, me));
  }
  if (!isM) return fail('Это может только руководитель', 403);

  if (op === 'driver.create') {
    const f = driverFields({ code: newCode(), color: COLORS[s.seq.driver % COLORS.length], ...b }); if (f.err) return fail(f.err);
    if (!f.o.name) return fail('Укажите имя водителя');
    const d = { id: 'd' + (++s.seq.driver), phone: '', plate: '', active: true, created: Date.now(), ...f.o };
    s.drivers.push(d); log(s, me, 'Добавил водителя ' + d.name + (d.plate ? ' (' + d.plate + ')' : ''));
  } else if (op === 'driver.update') {
    const d = s.drivers.find(x => x.id === b.id); if (!d) return fail('Нет такого водителя');
    const f = driverFields(b, d); if (f.err) return fail(f.err);
    Object.assign(d, f.o); log(s, me, 'Изменил водителя ' + d.name);
  } else if (op === 'driver.delete') {
    const i = s.drivers.findIndex(x => x.id === b.id); if (i < 0) return fail('Нет такого водителя');
    const d = s.drivers[i]; s.drivers.splice(i, 1);
    // урны удалённого водителя остаются без водителя
    for (const id of Object.keys(s.bins)) if (s.bins[id].driver === d.id) s.bins[id].driver = null;
    s.orphan = s.orphan || []; s.orphan.push(d.id);
    log(s, me, 'Удалил водителя ' + d.name);
  } else if (op === 'bin.create') {
    const f = binFields(b, s); if (f.err) return fail(f.err);
    if (!f.o.addr) return fail('Укажите адрес'); if (f.o.d === undefined) return fail('Выберите район');
    const id = 'SB-' + String(++s.seq.bin).padStart(4, '0');
    s.bins[id] = { created: Date.now(), kind: 'Двор', vol: 240, driver: null, ...f.o };
    log(s, me, 'Добавил урну ' + id + ', ' + f.o.addr);
    await save(s); return res.status(200).json({ ...pub(s, me), created: id });
  } else if (op === 'bin.update') {
    const id = binId(b.id); if (!id) return fail('Нет такой урны');
    const f = binFields(b, s); if (f.err) return fail(f.err);
    s.bins[id] = { ...(s.bins[id] || {}), ...f.o, deleted: false }; log(s, me, 'Изменил урну ' + id);
  } else if (op === 'bin.delete') {
    const ids = (Array.isArray(b.ids) ? b.ids : [b.id]).map(binId).filter(Boolean).filter(x => x !== 'SB-0001');
    if (!ids.length) return fail('Стенд SB-0001 удалить нельзя');
    ids.forEach(id => { s.bins[id] = { ...(s.bins[id] || {}), deleted: true }; });
    log(s, me, 'Удалил ' + (ids.length === 1 ? 'урну ' + ids[0] : ids.length + ' урн'));
  } else if (op === 'bin.assign') {
    const ids = (Array.isArray(b.ids) ? b.ids : [b.id]).map(binId).filter(Boolean).slice(0, 400);
    const dr = b.driver ? s.drivers.find(x => x.id === b.driver) : null;
    if (b.driver && !dr) return fail('Нет такого водителя');
    ids.forEach(id => { s.bins[id] = { ...(s.bins[id] || {}), driver: dr ? dr.id : null }; });
    log(s, me, (ids.length === 1 ? 'Урна ' + ids[0] : ids.length + ' урн') + (dr ? ' → ' + dr.name : ': без водителя'));
  } else if (op === 'reset') {
    const n = seed(); Object.assign(s, n); log(s, me, 'Сбросил базу к начальной');
  } else return fail('Неизвестное действие');
  await save(s);
  return res.status(200).json(pub(s, me));
}
