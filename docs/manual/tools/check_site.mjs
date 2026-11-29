// 설명서 전체를 브라우저로 연다: 문서마다 데스크톱(1440)·휴대폰(390) × 밝게·어둡게 네 가지로 열어
// 콘솔 오류·가로 넘침·빈 코드 상자·글에 새어 나온 undefined/null/NaN을 보고, 모든 내부 링크의 파일과 #자리를 확인한다.
//
//   node docs/manual/tools/check_site.mjs
//
// highlight.js는 cdnjs에서 받지 못해도 된다(강조 없이 그린다). 내려받아 둔 판이 있으면 HLJS_DIR에 그 폴더
// (highlight.min.js와 languages/가 든 @highlightjs/cdn-assets 11.9.0)를 주면 그것으로 대신한다.
import { createRequire } from "module";
import path from "path";
import fs from "fs";
import { fileURLToPath, pathToFileURL } from "url";  // pathToFileURL: Windows 경로도 file:///C:/… 로 바르게 바꾼다
const require = createRequire(import.meta.url);
const { chromium } = require("playwright");
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const VEND = process.env.HLJS_DIR || "";
const pages = fs.readdirSync(ROOT).filter((f) => f.endsWith('.html')).sort();
(async () => {
  const proxy = process.env.HTTPS_PROXY || process.env.https_proxy;
  const browser = await chromium.launch(proxy ? { proxy: { server: proxy } } : {});
  const anchors = {};
  const report = [];
  for (const [w, scheme] of [[1440, 'light'], [390, 'dark'], [390, 'light'], [1440, 'dark']]) {
    const ctx = await browser.newContext({ viewport: { width: w, height: 900 }, colorScheme: scheme });
    for (const f of pages) {
      const p = await ctx.newPage();
      await p.route(/cdnjs\.cloudflare\.com\/ajax\/libs\/highlight\.js\/11\.9\.0\/(.*)$/, (route) => { const m = route.request().url().match(/highlight\.js\/11\.9\.0\/(.*)$/); const file = VEND ? path.join(VEND, m[1]) : ''; if (file && fs.existsSync(file)) route.fulfill({ status: 200, contentType: 'application/javascript', body: fs.readFileSync(file) }); else route.abort(); });
      const errs = [];
      // 웹 글꼴과 highlight.js는 받지 못해도 문서가 그려지므로 그 실패는 오류로 치지 않는다
      const optional = /fonts\.(googleapis|gstatic)\.com|cdnjs\.cloudflare\.com/;
      p.on('console', (m) => { if (m.type() === 'error' && !(/^Failed to load resource/.test(m.text()) && optional.test(m.location().url || ''))) errs.push('console: ' + m.text() + ' ' + (m.location().url || '').slice(0, 90)); });
      p.on('pageerror', (e) => errs.push('pageerror: ' + e.message));
      p.on('requestfailed', (r) => { if (!optional.test(r.url())) errs.push('requestfailed: ' + r.url().slice(0, 90)); });
      await p.goto(pathToFileURL(path.join(ROOT, f)).href, { waitUntil: 'load' }).catch((e) => errs.push('goto ' + e.message));
      await p.waitForTimeout(700);
      const info = await p.evaluate(() => ({
        sw: document.documentElement.scrollWidth, cw: document.documentElement.clientWidth,
        emptyCode: [...document.querySelectorAll('.code')].filter((c) => !c.querySelector('pre') || !c.querySelector('pre').textContent.trim()).length,
        codes: document.querySelectorAll('.code').length,
        ids: [...document.querySelectorAll('[id]')].map((e) => e.id),
        links: [...document.querySelectorAll('a[href]')].map((a) => a.getAttribute('href')),
        nullText: document.body.innerText.includes('undefined') ? 'has-undefined' : (/(^|\s)null(\s|$)/.test(document.body.innerText) ? 'has-null' : ''),
        nan: /\bNaN\b/.test(document.body.innerText),
      }));
      anchors[f] = anchors[f] || new Set(info.ids);
      report.push({ f, w, scheme, overflow: info.sw > info.cw ? info.sw : 0, emptyCode: info.emptyCode, codes: info.codes, errs, nullText: info.nullText, nan: info.nan, links: info.links });
      await p.close();
    }
    await ctx.close();
  }
  await browser.close();
  // 링크 점검 (api.html의 #주소는 요소 id가 아니라 기호 주소다 — 같은 규칙으로 만든 목록과 대조한다)
  const bad = [];
  const apiSrc = fs.readFileSync(path.join(ROOT, 'assets/api-index.js'), 'utf8');
  const API = JSON.parse(apiSrc.slice(apiSrc.indexOf('{'), apiSrc.lastIndexOf('}') + 1));
  const used = new Set();
  for (const [i, s] of API.symbols.entries()) {
    let base = s.q.replace(/^luil::/, '').replace(/::/g, '--').replace(/_/g, '-').replace(/[^A-Za-z0-9-]/g, '') || 'sym-' + i;
    let slug = base, k = 2;
    while (used.has(slug)) slug = base + '-' + k++;
    used.add(slug);
  }
  anchors['api.html'] = used;
  for (const r of report.filter((r) => r.w === 1440 && r.scheme === 'light')) {
    for (const href of r.links) {
      if (/^(https?:|mailto:)/.test(href)) continue;
      const [file, hash] = href.split('#');
      const target = file || r.f;
      if (file && !fs.existsSync(path.join(ROOT, file))) { bad.push(`${r.f}: 없는 파일 ${href}`); continue; }
      if (hash && anchors[target] && !anchors[target].has(hash)) bad.push(`${r.f}: 없는 자리 ${href}`);
    }
  }
  for (const r of report) {
    const flags = [];
    if (r.overflow) flags.push('overflow ' + r.overflow);
    if (r.emptyCode) flags.push('empty code ' + r.emptyCode);
    if (r.errs.length) flags.push('errors ' + JSON.stringify(r.errs.slice(0, 3)));
    if (r.nullText) flags.push(r.nullText);
    if (r.nan) flags.push('NaN');
    console.log(`${r.f.padEnd(20)} ${String(r.w).padEnd(5)} ${r.scheme.padEnd(5)} codes ${String(r.codes).padEnd(3)} ${flags.join(' | ') || 'ok'}`);
  }
  console.log('links checked:', report.filter((r) => r.w === 1440 && r.scheme === 'light').reduce((a, r) => a + r.links.length, 0), 'bad:', bad.length);
  bad.slice(0, 20).forEach((b) => console.log('  ' + b));
  // exit()는 아직 다 쓰지 못한 출력을 자를 수 있어 종료 코드만 정해 둔다
  process.exitCode = bad.length || report.some((r) => r.overflow || r.emptyCode || r.errs.length || r.nullText || r.nan) ? 1 : 0;
})();
