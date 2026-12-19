// Оценка ИИ-помощника на фиксированном наборе из 25 вопросов.
// Запуск: GEMINI_API_KEY=... node tests/eval/run_eval.mjs [модель] [пауза_мс]
// Вызывает ту же функцию askModel, что и /api/ask, с теми же промптом и параметрами,
// но на фиксированных данных (dataset.json), чтобы результат был воспроизводимым.
// Пишет results-<модель>.json и .csv: ответ, время, авто-проверка; поля r1, r2 — для оценок двух проверяющих (0–2).
import { readFileSync, writeFileSync } from 'node:fs';
import { askModel, buildData, cleanSnapshot, MODEL } from '../../vercel/api/ask.js';

const model = process.argv[2] || MODEL, pause = Number(process.argv[3] || 7000);
const ds = JSON.parse(readFileSync(new URL('./dataset.json', import.meta.url)));
const now = Date.parse('2026-12-19T14:00:00+05:00');
ds.tele.latest.at = now - 5000;
const ago = [10 * 60e3, 3 * 3600e3, 3 * 3600e3 + 5 * 60e3];
ds.tele.log.forEach((e, i) => { e.t = now - ago[i]; });
const data = buildData(cleanSnapshot(ds.snapshot), ds.tele, ds.ctl, now);

const check = (q, a) => {
  const okMust = (q.must || []).every(m => new RegExp(m, 'i').test(a));
  const okNot = (q.must_not || []).every(m => !new RegExp(m, 'i').test(a));
  return okMust && okNot ? 1 : 0;
};
const rows = [];
for (const q of ds.questions) {
  let r;
  for (let attempt = 0; attempt < 3; attempt++) {
    try { r = await askModel(q.q, data, { model }); break; }
    catch (e) { r = { answer: 'ОШИБКА: ' + e.message, ms: NaN, err: e.status }; if (e.status !== 429 && e.status !== 503) break; await new Promise(s => setTimeout(s, 20000)); }
  }
  const auto = r.err ? 0 : check(q, r.answer);
  rows.push({ id: q.id, cat: q.cat, q: q.q, ref: q.ref, answer: r.answer, ms: r.ms, auto, tokens_in: r.usage?.promptTokenCount, tokens_out: r.usage?.candidatesTokenCount, r1: '', r2: '' });
  console.log(`${q.id} ${auto ? 'OK ' : 'НЕТ'} ${Math.round(r.ms)} мс | ${r.answer.replace(/\s+/g, ' ').slice(0, 140)}`);
  await new Promise(s => setTimeout(s, pause));
}
const ms = rows.map(r => r.ms).filter(Number.isFinite).sort((a, b) => a - b);
const q = p => ms[Math.min(ms.length - 1, Math.ceil(p * ms.length) - 1)];
const sum = { model, n: rows.length, auto_ok: rows.reduce((s, r) => s + r.auto, 0), p50_ms: Math.round(q(0.5)), p95_ms: Math.round(q(0.95)),
  avg_tokens_in: Math.round(rows.reduce((s, r) => s + (r.tokens_in || 0), 0) / rows.length), avg_tokens_out: Math.round(rows.reduce((s, r) => s + (r.tokens_out || 0), 0) / rows.length), at: new Date().toISOString() };
console.log(JSON.stringify(sum));
writeFileSync(new URL(`./results-${model}.json`, import.meta.url), JSON.stringify({ summary: sum, rows }, null, 1));
const esc = v => '"' + String(v ?? '').replace(/"/g, '""') + '"';
writeFileSync(new URL(`./results-${model}.csv`, import.meta.url), 'id,cat,question,reference,answer,ms,auto,r1,r2\n' +
  rows.map(r => [r.id, r.cat, r.q, r.ref, r.answer, Math.round(r.ms), r.auto, '', ''].map(esc).join(',')).join('\n'));
