"""설명서를 Lusain 홈페이지 글의 목업 임베드(```embed```)로 넣을 수 있게 묶는다.

    python3 docs/manual/tools/make_embed.py <출력 폴더> [--hljs <highlight.min.js>]

홈페이지의 임베드는 `sandbox="allow-scripts"` iframe이고(출처가 없어 localStorage가 막힌다), 글 하나에 파일 200개·
요청 40MB까지 받으며, 다른 사이트의 파일(CDN·웹 폰트)을 막는다. 설명서는 HTML 문서만 260개가 넘으므로 그대로는 들어가지 않는다.
그래서 이렇게 바꾼다. 원본 문서는 건드리지 않고 <출력 폴더>에만 쓴다.

- 문서: 모든 HTML을 문자열로 `p/NN.js` 묶음 몇십 개에 담는다. `index.html`은 껍데기다. history.state에 적힌 문서(없으면 홈)의
  묶음을 불러 그 HTML을 `document.write`로 그대로 흘려 넣는다. 문서는 원래 자리(같은 폴더)에 있는 것처럼 상대 경로로 자산을 부른다.
- 문서 사이 이동: 같은 폴더의 `*.html`로 가는 링크를 가로채 history.pushState로 문서 id를 적고 다시 싣는다.
  주소는 `index.html`(홈페이지가 붙인 쿼리 그대로)과 문서 안의 #자리만 바뀐다. 뒤로·앞으로는 state를 보고 다시 싣는다.
- 저장: localStorage가 막혀 있으면 window.name에 담는 대체물로 바꾼다. 테마 선택이 문서를 옮겨도 남는다.
- 미리보기 그림 154장은 data URI로 `p/pvN.js` 몇 개에 담고, 문서가 쓰는 그림의 묶음만 부른다.
- highlight.js는 CDN 대신 `assets/highlight.min.js`를 쓴다(--hljs로 준 파일. cmake·powershell이 든 묶음이면 언어 파일이 필요 없다).
  주지 않으면 구문 강조 없이 보인다. Google Fonts 링크는 뺀다(막히므로). 글꼴은 manual.css의 대체 글꼴로 보인다.
- 원문 보기(GitHub) 링크는 target=_blank라 sandbox가 새 창을 막는다. 임베드의 "새 창"으로 열면 될 수도 있다(홈페이지가 정한다).
"""
import argparse, base64, glob, json, os, re, shutil, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
ap = argparse.ArgumentParser()
ap.add_argument('out')
ap.add_argument('--hljs', help='CDN 대신 쓸 highlight.min.js (cpp·cmake·powershell·json·bash가 들어 있어야 한다)')
ap.add_argument('--chunk-kb', type=int, default=400, help='문서 묶음 하나의 크기 상한(KB)')
args = ap.parse_args()
OUT = os.path.abspath(args.out)
if os.path.exists(OUT):
    if not os.path.isdir(OUT) or (os.listdir(OUT) and not os.path.exists(os.path.join(OUT, 'p', 'map.js'))):
        sys.exit(f'{OUT}은 이 도구가 만든 폴더가 아니다. 빈 폴더나 새 경로를 준다')
    shutil.rmtree(OUT)
os.makedirs(os.path.join(OUT, 'p'))
os.makedirs(os.path.join(OUT, 'assets'))

HLJS_CDN = 'https://cdnjs.cloudflare.com/ajax/libs/highlight.js/11.9.0/'
FONT_LINK = re.compile(r'[ \t]*<link[^>]*https://fonts\.(?:googleapis|gstatic)\.com[^>]*>\s*\n?', re.I)
HLJS_MAIN = re.compile(r'<script src="' + re.escape(HLJS_CDN) + r'highlight\.min\.js"></script>')
HLJS_LANG = re.compile(r'[ \t]*<script src="' + re.escape(HLJS_CDN) + r'languages/[a-z0-9-]+\.min\.js"></script>\s*\n?')
PREVIEW_ATTR = re.compile(r'data-preview="([a-z0-9-]+)"')

# ---------- 문서 ----------
pages = {}
for p in sorted(glob.glob(ROOT + '/*.html')):
    name = os.path.basename(p)[:-5]
    html = open(p, encoding='utf-8').read()
    html = FONT_LINK.sub('', html)
    if args.hljs:
        html = HLJS_MAIN.sub('<script src="assets/highlight.min.js"></script>', html)
        html = HLJS_LANG.sub('', html)
    else:
        html = HLJS_MAIN.sub('', html)
        html = HLJS_LANG.sub('', html)
    if 'cdnjs.cloudflare.com' in html or 'fonts.googleapis' in html:
        sys.exit(f'{name}.html: 바꾸지 못한 바깥 주소가 남았다')
    pages[name] = html
if 'index' not in pages:
    sys.exit('홈(index.html)이 없다')

# ---------- 미리보기 그림 ----------
previews = {}
for p in sorted(glob.glob(ROOT + '/assets/previews/*.png')):
    key = os.path.basename(p)[:-4]
    previews[key] = 'data:image/png;base64,' + base64.b64encode(open(p, 'rb').read()).decode()
ids = sorted({re.sub(r'-(light|dark)$', '', k) for k in previews})
PV_CHUNKS = 8
pv_of = {pid: i * PV_CHUNKS // len(ids) for i, pid in enumerate(ids)}
for n in range(PV_CHUNKS):
    part = {k: v for k, v in previews.items() if pv_of[re.sub(r'-(light|dark)$', '', k)] == n}
    open(os.path.join(OUT, 'p', f'pv{n}.js'), 'w', encoding='utf-8').write(
        'Object.assign(window.LUIL_PREVIEWS=window.LUIL_PREVIEWS||{},' + json.dumps(part, separators=(',', ':')) + ');\n')

# 카탈로그(components.html의 [data-catalog])는 카드마다 그림을 그리므로 모두 부른다.
page_pv = {}
for name, html in pages.items():
    if 'data-catalog' in html:
        page_pv[name] = list(range(PV_CHUNKS))
    else:
        page_pv[name] = sorted({pv_of[i] for i in PREVIEW_ATTR.findall(html) if i in pv_of})

# ---------- 문서 묶음 ----------
limit = args.chunk_kb * 1024
chunks, cur, cur_size = [], [], 0
for name in pages:
    size = len(pages[name].encode())
    if cur and cur_size + size > limit:
        chunks.append(cur)
        cur, cur_size = [], 0
    cur.append(name)
    cur_size += size
if cur:
    chunks.append(cur)
page_chunk = {}
for n, names in enumerate(chunks):
    for name in names:
        page_chunk[name] = n
    body = ',\n'.join(json.dumps(name) + ':' + json.dumps(pages[name], ensure_ascii=False) for name in names)
    open(os.path.join(OUT, 'p', f'{n:02d}.js'), 'w', encoding='utf-8').write(
        'Object.assign(window.LUIL_PAGES=window.LUIL_PAGES||{},{\n' + body + '\n});\n')
open(os.path.join(OUT, 'p', 'map.js'), 'w', encoding='utf-8').write(
    'window.LUIL_PACK=' + json.dumps({'page': page_chunk, 'pv': {k: v for k, v in page_pv.items() if v}},
                                      separators=(',', ':')) + ';\n')

# ---------- 자산 ----------
def patch_manual_js(src):
    reps = [
        # 검색 팔레트의 Enter는 링크를 누르지 않고 주소를 바꾼다. 껍데기의 이동으로 돌린다.
        ('        location.href = href;\n', '        if (!(window.LUIL_NAV && window.LUIL_NAV(href))) location.href = href;\n'),
        # 미리보기 그림은 data URI 묶음에서 찾는다.
        ('    return "assets/previews/" + id + "-" + effectiveTheme() + ".png";\n',
         '    const key = id + "-" + effectiveTheme();\n'
         '    return (window.LUIL_PREVIEWS && window.LUIL_PREVIEWS[key]) || "assets/previews/" + key + ".png";\n'),
        # 강조 언어 파일은 CDN에서 받을 수 없다. 묶음에 없는 언어는 강조 없이 둔다.
        ('    if (!/^[a-z0-9-]+$/.test(lang)) return;\n', '    if (!/^[a-z0-9-]+$/.test(lang) || window.LUIL_PACK) return;\n'),
    ]
    for old, new in reps:
        if src.count(old) != 1:
            sys.exit(f'manual.js에서 고칠 자리를 찾지 못했다: {old.strip()!r}')
        src = src.replace(old, new)
    return src

for p in sorted(glob.glob(ROOT + '/assets/*')):
    if not p.endswith(('.js', '.css')):
        continue
    dst = os.path.join(OUT, 'assets', os.path.basename(p))
    if os.path.basename(p) == 'manual.js':
        open(dst, 'w', encoding='utf-8').write(patch_manual_js(open(p, encoding='utf-8').read()))
    else:
        shutil.copyfile(p, dst)
if args.hljs:
    shutil.copyfile(args.hljs, os.path.join(OUT, 'assets', 'highlight.min.js'))
    lic = os.path.join(os.path.dirname(os.path.abspath(args.hljs)), 'highlight.js-LICENSE.txt')
    if os.path.exists(lic):
        shutil.copyfile(lic, os.path.join(OUT, 'assets', 'highlight.js-LICENSE.txt'))

# ---------- 껍데기 ----------
SHELL = r'''<!doctype html>
<meta charset="utf-8">
<script>
// luil 설명서 임베드 껍데기 — tools/make_embed.py가 만든다. 문서는 p/*.js 묶음에 있다.
(function () {
  // 출처 없는 sandbox에서는 localStorage가 막힌다. window.name에 담는 대체물로 바꿔 문서를 옮겨도 설정이 남게 한다.
  try { window.localStorage.getItem("luil-manual:probe"); } catch (e) {
    var data = {};
    try { if (window.name.indexOf("luil:") === 0) data = JSON.parse(window.name.slice(5)) || {}; } catch (_) {}
    var save = function () { try { window.name = "luil:" + JSON.stringify(data); } catch (_) {} };
    var mem = {
      getItem: function (k) { return Object.prototype.hasOwnProperty.call(data, k) ? data[k] : null; },
      setItem: function (k, v) { data[k] = String(v); save(); },
      removeItem: function (k) { delete data[k]; save(); },
      clear: function () { data = {}; save(); },
      key: function (i) { var ks = Object.keys(data); return i < ks.length ? ks[i] : null; },
      get length() { return Object.keys(data).length; }
    };
    try { Object.defineProperty(window, "localStorage", { value: mem, configurable: true }); } catch (_) {}
  }
})();
</script>
<script src="p/map.js"></script>
<script>
(function () {
  var PACK = window.LUIL_PACK;
  var st = history.state;
  var page = st && st.luilPage && Object.prototype.hasOwnProperty.call(PACK.page, st.luilPage) ? st.luilPage : "index";
  window.LUIL_CURRENT = page;

  // 문서의 스크립트가 history.replaceState·pushState를 불러도 문서 id가 state에 남게 한다.
  var replace = history.replaceState.bind(history), push = history.pushState.bind(history);
  var withPage = function (s, p) {
    var o = {};
    if (s && typeof s === "object") for (var k in s) o[k] = s[k];
    o.luilPage = p || page;
    return o;
  };
  history.replaceState = function (s, t, u) { return u === undefined ? replace(withPage(s), t) : replace(withPage(s), t, u); };
  history.pushState = function (s, t, u) { return u === undefined ? push(withPage(s), t) : push(withPage(s), t, u); };
  if (!st || st.luilPage !== page) replace(withPage(st), "");
  // 문서 안의 #링크가 만든 항목(state 없음)에만 이 문서의 id를 적는다. 뒤로·앞으로로 다른 문서의 항목에 왔을 때는
  // 그 id를 덮어쓰지 않는다(popstate가 다시 싣는다).
  addEventListener("hashchange", function () {
    if (!history.state || !history.state.luilPage) replace(withPage(history.state), "");
  });
  addEventListener("popstate", function (e) {
    if (e.state && e.state.luilPage && e.state.luilPage !== page) location.reload();
  });

  var base = location.href.split("#")[0].split("?")[0];
  base = base.slice(0, base.lastIndexOf("/") + 1);
  // 같은 폴더의 *.html이면 그 문서로 옮기고 true를 낸다.
  window.LUIL_NAV = function (href) {
    var u;
    try { u = new URL(href, location.href); } catch (e) { return false; }
    var path = u.href.split("#")[0].split("?")[0];
    if (path.indexOf(base) !== 0) return false;
    var m = /^([a-z0-9_-]+)\.html$/i.exec(path.slice(base.length));
    if (!m || !Object.prototype.hasOwnProperty.call(PACK.page, m[1])) return false;
    var here = location.href.split("#")[0];
    if (m[1] === page) {
      if (u.hash) location.hash = u.hash; else scrollTo(0, 0);
      return true;
    }
    push({ luilPage: m[1], fresh: true }, "", here + u.hash);
    scrollTo(0, 0);
    location.reload();
    return true;
  };
  addEventListener("click", function (e) {
    if (e.defaultPrevented || e.button !== 0 || e.metaKey || e.ctrlKey || e.shiftKey || e.altKey) return;
    var a = e.target && e.target.closest ? e.target.closest("a[href]") : null;
    if (!a || (a.target && a.target !== "_self") || a.hasAttribute("download")) return;
    if (window.LUIL_NAV(a.href)) e.preventDefault();
  });

  // 새로 연 문서는 맨 위나 #자리에서 시작한다(다시 싣기가 앞 문서의 스크롤을 되살리지 않게).
  if (st && st.fresh) {
    history.scrollRestoration = "manual";
    replace(withPage(null), "");
    addEventListener("load", function () {
      // 브라우저의 스크롤 되살리기는 load 뒤에 온다. 그 뒤에 자리를 잡고, 나중에 이 항목으로 돌아올 때를 위해 auto로 되돌린다.
      setTimeout(function () {
        var id = decodeURIComponent(location.hash.slice(1));
        var t = id && document.getElementById(id);
        if (t) t.scrollIntoView(); else scrollTo(0, 0);
        history.scrollRestoration = "auto";
      }, 50);
    });
  }

  document.write('<script src="p/' + ("0" + PACK.page[page]).slice(-2) + '.js"><\/script>');
  (PACK.pv[page] || []).forEach(function (n) { document.write('<script src="p/pv' + n + '.js"><\/script>'); });
})();
</script>
<script>document.write(window.LUIL_PAGES[window.LUIL_CURRENT]);</script>
'''
open(os.path.join(OUT, 'index.html'), 'w', encoding='utf-8').write(SHELL)

files = [os.path.join(d, f) for d, _, fs in os.walk(OUT) for f in fs]
total = sum(os.path.getsize(f) for f in files)
big = max(files, key=os.path.getsize)
print(f'문서 {len(pages)}개 → 묶음 {len(chunks)}개, 미리보기 {len(previews)}장 → 묶음 {PV_CHUNKS}개')
print(f'파일 {len(files)}개, 합 {total / 1e6:.2f} MB, 가장 큰 파일 {os.path.relpath(big, OUT)} {os.path.getsize(big) / 1e6:.2f} MB')
if len(files) > 200 or total > 39 * 1024 * 1024:
    sys.exit('홈페이지 임베드 한도(파일 200개, 요청 약 39MB)를 넘는다')
