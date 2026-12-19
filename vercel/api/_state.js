// Общее состояние стенда SB-0001: телеметрия, история, команды, настройки, журнал.
import { getCache } from '@vercel/functions';

// Два ключа, чтобы запись телеметрии платой не затирала команды с сайта и наоборот.
const TKEY = 'sb0001-tele-v3', CKEY = 'sb0001-ctl-v3';
const mem = {};

export const DEFAULT_SETTINGS = { full_pct: 95, warn_pct: 80, open_sec: 3, sound: true, lock_on: false, lock_from: '23:00', lock_to: '07:00' };

const FRESH = {
  tele: () => ({ latest: null, hist: [], device: { settings: null, settingsVer: 0, stats: null }, log: [] }),
  ctl: () => ({ cmds: [], settings: { ...DEFAULT_SETTINGS }, settingsVer: 1, log: [], seq: 0 })
};
const KEYS = { tele: TKEY, ctl: CKEY };

export async function load(part) {
  try { const v = await getCache().get(KEYS[part]); if (v) return v; } catch (e) {}
  return mem[part] || FRESH[part]();
}

export async function save(part, s) {
  mem[part] = s;
  try { await getCache().set(KEYS[part], s, { ttl: 14 * 24 * 3600, tags: ['sb0001'] }); } catch (e) {}
}

export function log(s, type, text, t) {
  s.log.unshift({ t: t || Date.now(), type, text });
  if (s.log.length > 120) s.log.length = 120;
}

export function cors(res) {
  res.setHeader('Access-Control-Allow-Origin', '*');
  res.setHeader('Access-Control-Allow-Headers', 'Content-Type, X-Device-Key, X-Control-Pin');
  res.setHeader('Cache-Control', 'no-store');
}

export function body(req) {
  let b = req.body;
  if (typeof b === 'string') { try { b = JSON.parse(b); } catch (e) { b = null; } }
  return b && typeof b === 'object' ? b : null;
}

export const num = (v, d) => { const n = Number(v); return Number.isFinite(n) ? n : d; };

export const CMD_LABEL = { open: 'открыть крышку', close: 'закрыть крышку', beep: 'подать сигнал',
  service_on: 'включить вынос мусора', service_off: 'выключить вынос мусора', selftest: 'тест датчиков',
  reboot: 'перезагрузить плату', ota: 'обновить прошивку' };

// команды старше минуты считаем просроченными
export function expire(s, now) {
  let changed = false;
  for (const c of s.cmds) if ((c.status === 'pending' || c.status === 'sent') && now - c.at > 60e3) {
    c.status = 'expired'; changed = true;
    log(s, 'cmd', 'Плата не ответила на команду «' + (CMD_LABEL[c.cmd] || c.cmd) + '»', now);
  }
  s.cmds = s.cmds.slice(-30);
  return changed;
}

export function mergedLog(t, c) { return t.log.concat(c.log).sort((a, b) => b.t - a.t).slice(0, 60); }
