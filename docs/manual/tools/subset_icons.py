"""설명서가 쓰는 Codicon 글리프를 모아 부분 집합 woff2를 만들고 manual.css의 @font-face에 넣는다.

    pip install fonttools brotli
    python3 docs/manual/tools/subset_icons.py

새 글리프(&#xEA..; 같은 코드포인트)를 문서에 쓰면 이것을 다시 돌린다. 안 그러면 그 아이콘이 빈칸으로 보인다.
"""
import os, tempfile
import base64, glob, re, sys
from fontTools import subset
from fontTools.ttLib import TTFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
SRC = os.path.abspath(os.path.join(ROOT, '..', '..', 'assets', 'codicons', 'codicon.ttf'))
used = set()
pats = [r'&#x(E[0-9A-Fa-f]{3});', r'icon\(\s*["\'](E[0-9A-Fa-f]{3})["\']', r'\\(E[0-9A-Fa-f]{3})\b', r'data-icon="(E[0-9A-Fa-f]{3})"', r'"(E[0-9A-Fa-f]{3})"']
files = glob.glob(ROOT + '/*.html') + glob.glob(ROOT + '/assets/*.js') + [ROOT + '/assets/manual.css']
for f in files:
    s = open(f, encoding='utf-8').read()
    if f.endswith('manual.css'):
        s = re.sub(r'url\("data:font/woff2;base64,[^"]*"\)', '', s)
    for p in pats:
        for m in re.finditer(p, s):
            used.add(int(m.group(1), 16))
font = TTFont(SRC, recalcTimestamp=False)  # 같은 글리프면 같은 바이트가 나오도록 원본의 시각을 그대로 둔다
cmap = font.getBestCmap()
missing = sorted(c for c in used if c not in cmap)
used = sorted(c for c in used if c in cmap)
opts = subset.Options()
opts.flavor = 'woff2'
opts.layout_features = []
opts.name_IDs = ['*']
opts.notdef_outline = True
sub = subset.Subsetter(opts)
sub.populate(unicodes=used)
sub.subset(font)
font.flavor = 'woff2'
out = os.path.join(tempfile.mkdtemp(), 'codicon-subset.woff2')
font.save(out)
b64 = base64.b64encode(open(out, 'rb').read()).decode()
css = open(ROOT + '/assets/manual.css', encoding='utf-8').read()
css, n = re.subn(r'url\("data:font/woff2;base64,[^"]*"\)', 'url("data:font/woff2;base64,' + b64 + '")', css)
assert n == 1
css = re.sub(r'(/\* ---------- Codicons \(Microsoft, CC BY 4.0\) — 이 )[^*]*?(개 글리프만 남긴 부분 집합 ---------- \*/)', lambda m: m.group(1) + f'설명서가 쓰는 {len(used)}' + m.group(2), css)
open(ROOT + '/assets/manual.css', 'w', encoding='utf-8').write(css)
print(len(used), 'glyphs', len(b64), 'b64 bytes', 'missing in font:', [hex(c) for c in missing])
