// POST /api/live  — плата SB-0001 присылает состояние (заголовок X-Device-Key),
//                   в ответ получает команды и новые настройки.
// GET  /api/live  — сайт читает состояние, историю, настройки, команды и журнал.
import { load, save, log, cors, body, num, expire, mergedLog, CMD_LABEL } from './_state.js';

const bool = v => v === true || v === 1 || v === 'true';

export default async function handler(req, res) {
  cors(res);
  if (req.method === 'OPTIONS') return res.status(204).end();
  const now = Date.now();
  const [s, c] = await Promise.all([load('tele'), load('ctl')]);
  let ctlChanged = expire(c, now);

  if (req.method === 'POST') {
    const want = process.env.DEVICE_KEY;
    if (!want || req.headers['x-device-key'] !== want) return res.status(401).json({ ok: false, error: 'bad device key' });
    const b = body(req);
    if (!b) return res.status(400).json({ ok: false, error: 'json body expected' });

    const prev = s.latest;
    const pkt = {
      device: 'SB-0001',
      fill: Math.max(0, Math.min(100, Math.round(num(b.fill, 0)))),
      distance: num(b.distance, -1),
      sensor_ok: b.sensor_ok === undefined ? num(b.distance, -1) > 0 : bool(b.sensor_ok),
      fire: bool(b.fire), flame: Math.round(num(b.flame, 0)),
      door: bool(b.door), full: bool(b.full), warn: bool(b.warn),
      service: bool(b.service), locked: bool(b.locked), fw: String(b.fw || '').slice(0, 24), clock: String(b.clock || '').slice(0, 5),
      rssi: Math.round(num(b.rssi, 0)), uptime: Math.round(num(b.uptime, 0)), at: now
    };

    if (!prev || now - prev.at > 120e3) log(s, 'on', 'Стенд на связи', now);
    if (prev) {
      if (!prev.fire && pkt.fire) log(s, 'fire', 'ОГОНЬ в урне! Крышка заблокирована, SOS', now);
      if (prev.fire && !pkt.fire) log(s, 'fireout', 'Огонь пропал', now);
      if (!prev.full && pkt.full) log(s, 'full', 'Урна полная: ' + pkt.fill + '%', now);
      if (prev.full && !pkt.full) log(s, 'done', 'Урна снова не полная: ' + pkt.fill + '%', now);
      if (!prev.door && pkt.door) log(s, 'door', 'Крышка открылась', now);
      if (prev.uptime && pkt.uptime && pkt.uptime < prev.uptime) log(s, 'info', 'Плата перезагрузилась' + (pkt.fw ? ', прошивка ' + pkt.fw : ''), now);
      if (!prev.service && pkt.service) log(s, 'info', 'Режим «Вынос мусора»: крышка держится открытой', now);
      if (prev.service && !pkt.service) log(s, 'done', 'Вынос мусора закончен', now);
      if (!prev.locked && pkt.locked) log(s, 'info', 'Ночная блокировка: крышка не открывается', now);
      if (prev.locked && !pkt.locked) log(s, 'info', 'Ночная блокировка снята', now);
    }

    // подтверждения команд
    if (Array.isArray(b.ack)) for (const a of b.ack) {
      const k = c.cmds.find(x => x.id === Number(a && a.id));
      if (!k || k.status === 'done' || k.status === 'failed') continue;
      k.status = a.ok === false ? 'failed' : 'done'; k.msg = String(a.msg || '').slice(0, 160); k.doneAt = now; ctlChanged = true;
      log(s, 'cmd', (k.status === 'done' ? 'Плата выполнила: ' : 'Плата не выполнила: ') + (CMD_LABEL[k.cmd] || k.cmd) + (k.msg ? ' (' + k.msg + ')' : ''), now);
    }

    // настройки и статистика платы
    if (b.settings && typeof b.settings === 'object') s.device.settings = {
      full_pct: num(b.settings.full_pct, null), warn_pct: num(b.settings.warn_pct, null),
      open_sec: num(b.settings.open_sec, null), sound: b.settings.sound === undefined ? null : bool(b.settings.sound),
      lock_on: b.settings.lock_on === undefined ? null : bool(b.settings.lock_on),
      lock_from: b.settings.lock_from ? String(b.settings.lock_from).slice(0, 5) : null, lock_to: b.settings.lock_to ? String(b.settings.lock_to).slice(0, 5) : null };
    const dv = num(b.settings_ver, 0);
    if (dv && dv !== s.device.settingsVer && dv === c.settingsVer) log(s, 'cmd', 'Плата применила новые настройки', now);
    s.device.settingsVer = dv;
    if (b.stats && typeof b.stats === 'object') s.device.stats = {
      opens: num(b.stats.opens, 0), fires: num(b.stats.fires, 0), fulls: num(b.stats.fulls, 0), blocked: num(b.stats.blocked, 0), empties: num(b.stats.empties, 0) };

    s.latest = pkt;
    s.hist = s.hist.filter(h => now - h[0] < 2 * 3600e3);
    const last = s.hist[s.hist.length - 1];
    if (!last || now - last[0] > 25e3 || last[1] !== pkt.fill || pkt.fire !== !!last[2]) s.hist.push([now, pkt.fill, pkt.fire ? 1 : 0]);
    s.hist = s.hist.slice(-500);

    const out = c.cmds.filter(k => k.status === 'pending' || k.status === 'sent');
    out.forEach(k => { if (k.status !== 'sent') { k.status = 'sent'; ctlChanged = true; } });
    await save('tele', s);
    if (ctlChanged) {
      // перечитываем команды прямо перед записью, чтобы не потерять только что нажатые на сайте
      const c2 = await load('ctl');
      for (const k of c.cmds) { const x = c2.cmds.find(y => y.id === k.id); if (x) Object.assign(x, { status: k.status, msg: k.msg, doneAt: k.doneAt }); }
      for (const e of c.log) if (!c2.log.some(y => y.t === e.t && y.text === e.text)) c2.log.push(e);
      c2.log.sort((a, b) => b.t - a.t); c2.log = c2.log.slice(0, 120);
      await save('ctl', c2);
    }
    const resp = { ok: true, at: now, cmds: out.map(k => k.url ? { id: k.id, cmd: k.cmd, url: k.url } : { id: k.id, cmd: k.cmd }), settings_ver: c.settingsVer };
    if (dv !== c.settingsVer) resp.settings = c.settings;
    return res.status(200).json(resp);
  }

  if (req.method === 'GET') {
    res.setHeader('Cache-Control', 'no-store');
    const L = s.latest || {};
    return res.status(200).json({ ok: !!s.latest, age_s: s.latest ? Math.round((now - L.at) / 1000) : null, ...L,
      hist: s.hist, settings: c.settings, settings_ver: c.settingsVer, device: s.device, cmds: c.cmds.slice(-10).reverse(), log: mergedLog(s, c) });
  }
  return res.status(405).json({ ok: false });
}
