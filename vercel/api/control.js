// POST /api/control — команды и настройки с сайта (заголовок X-Control-Pin).
// {"cmd":"open"|"close"|"beep"}  или  {"settings":{"full_pct":95,"warn_pct":80,"open_sec":3,"sound":true}}
import { load, save, log, cors, body, num, expire, CMD_LABEL } from './_state.js';

export default async function handler(req, res) {
  cors(res);
  if (req.method === 'OPTIONS') return res.status(204).end();
  if (req.method !== 'POST') return res.status(405).json({ ok: false });
  const pin = process.env.CONTROL_PIN;
  if (!pin || String(req.headers['x-control-pin'] || '') !== pin) return res.status(401).json({ ok: false, error: 'Неверный PIN управления' });
  const b = body(req);
  if (!b) return res.status(400).json({ ok: false, error: 'json body expected' });
  const now = Date.now();
  const [s, t] = await Promise.all([load('ctl'), load('tele')]);
  expire(s, now);

  if (b.cmd) {
    if (!CMD_LABEL[b.cmd]) return res.status(400).json({ ok: false, error: 'unknown cmd' });
    const online = t.latest && now - t.latest.at < 120e3;
    const c = { id: ++s.seq, cmd: b.cmd, at: now, status: 'pending' };
    if (b.cmd === 'ota') {
      const url = String(b.url || '').trim();
      if (!/^https?:\/\/[^\s"]+\.bin(\?[^\s"]*)?$/i.test(url) || url.length > 300) return res.status(400).json({ ok: false, error: 'Нужна прямая ссылка на файл .bin' });
      c.url = url;
    }
    s.cmds.push(c);
    log(s, 'cmd', 'С сайта: ' + CMD_LABEL[b.cmd] + (online ? '' : ' (стенд не на связи, команда ждёт минуту)'), now);
    await save('ctl', s);
    return res.status(200).json({ ok: true, id: c.id, online: !!online });
  }

  if (b.settings && typeof b.settings === 'object') {
    const x = b.settings, cur = s.settings;
    const next = {
      full_pct: Math.round(Math.max(50, Math.min(100, num(x.full_pct, cur.full_pct)))),
      warn_pct: Math.round(Math.max(10, Math.min(99, num(x.warn_pct, cur.warn_pct)))),
      open_sec: Math.round(Math.max(1, Math.min(30, num(x.open_sec, cur.open_sec)))),
      sound: x.sound === undefined ? cur.sound : !!x.sound,
      lock_on: x.lock_on === undefined ? !!cur.lock_on : !!x.lock_on,
      lock_from: /^([01]\d|2[0-3]):[0-5]\d$/.test(x.lock_from || '') ? x.lock_from : (cur.lock_from || '23:00'),
      lock_to: /^([01]\d|2[0-3]):[0-5]\d$/.test(x.lock_to || '') ? x.lock_to : (cur.lock_to || '07:00')
    };
    if (next.warn_pct >= next.full_pct) return res.status(400).json({ ok: false, error: 'Порог «скоро» должен быть меньше порога «полная»' });
    s.settings = next; s.settingsVer++;
    log(s, 'cmd', 'С сайта: новые настройки (полная ' + next.full_pct + '%, скоро ' + next.warn_pct + '%, крышка ' + next.open_sec + ' с, звук ' + (next.sound ? 'вкл' : 'выкл') + ')', now);
    await save('ctl', s);
    return res.status(200).json({ ok: true, settings: next, settings_ver: s.settingsVer });
  }
  return res.status(400).json({ ok: false, error: 'cmd or settings expected' });
}
