// Замер времени ответа SmartBin. Запуск (Node 18+):
//   node tests/loadtest.mjs https://smartbin-azure.vercel.app/api/live 200 10
// аргументы: URL, число запросов (>= 50), число параллельных запросов.
// Печатает p50/p95/max и долю ошибок, сохраняет все замеры в loadtest-<время>.csv
import { writeFileSync } from 'node:fs';

const [url = 'https://smartbin-azure.vercel.app/api/live', nArg = '200', cArg = '10'] = process.argv.slice(2);
const N = Math.max(50, Number(nArg) || 200), C = Math.max(1, Number(cArg) || 10);
const rows = [];
let next = 0;

async function worker() {
  while (next < N) {
    const i = next++;
    const t0 = performance.now();
    let status = 0;
    try {
      const r = await fetch(url, { cache: 'no-store' });
      await r.arrayBuffer();
      status = r.status;
    } catch (e) { status = -1; }
    rows.push({ i, ms: performance.now() - t0, status, at: new Date().toISOString() });
  }
}

const started = new Date();
await Promise.all(Array.from({ length: C }, worker));
const ok = rows.filter(r => r.status >= 200 && r.status < 400).map(r => r.ms).sort((a, b) => a - b);
const q = p => ok.length ? ok[Math.min(ok.length - 1, Math.ceil(p * ok.length) - 1)] : NaN;
const f = v => v.toFixed(0) + ' мс';
console.log(`URL: ${url}\nЗапросов: ${N}, параллельно: ${C}, начало: ${started.toISOString()}`);
console.log(`Успешных: ${ok.length}/${N} (ошибок ${((1 - ok.length / N) * 100).toFixed(1)}%)`);
console.log(`p50: ${f(q(0.5))}   p95: ${f(q(0.95))}   max: ${f(ok[ok.length - 1] || NaN)}   min: ${f(ok[0] || NaN)}`);
const file = `loadtest-${started.toISOString().replace(/[:.]/g, '-')}.csv`;
writeFileSync(file, 'i,ms,status,at\n' + rows.sort((a, b) => a.i - b.i).map(r => `${r.i},${r.ms.toFixed(1)},${r.status},${r.at}`).join('\n'));
console.log('Все замеры: ' + file);
