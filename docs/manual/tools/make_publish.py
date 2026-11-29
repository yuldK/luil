"""설명서를 Claude 아티팩트로 올릴 준비: 홈 문서를 껍데기 없이 벗기고, 나머지 문서·자산의 files 지도를 만든다.

    python3 docs/manual/tools/make_publish.py <출력 폴더>

<출력 폴더>/index.html(아티팩트의 본 페이지)과 <출력 폴더>/publish_files.json(아티팩트 도구의 files 인자)을 쓴다.
파일이 240개를 넘으면 publish_files_1.json, publish_files_2.json …으로도 나눠 쓴다(한 번에 255개까지만 올릴 수 있다).
아티팩트는 본 페이지를 껍데기(doctype·html·head·body)로 감싸므로 홈에서 그것을 벗긴다. 나머지 문서는 files로 그대로 간다.
"""
import glob, json, os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
if len(sys.argv) < 2:
    sys.exit('출력 폴더를 준다: python3 docs/manual/tools/make_publish.py <출력 폴더>')
SP = os.path.abspath(sys.argv[1])

src = open(os.path.join(ROOT, 'index.html'), encoding='utf-8').read()
out = src
for pat in [r'<!doctype html>\s*', r'<html[^>]*>\s*', r'<head>\s*', r'<meta charset="utf-8">\s*',
            r'<meta name="viewport"[^>]*>\s*', r'</head>\s*', r'<body[^>]*>\s*', r'\s*</body>', r'\s*</html>\s*$']:
    out, n = re.subn(pat, '', out, count=1, flags=re.I)
    if n != 1:
        sys.exit(f'홈 문서에서 {pat!r} 를 찾지 못했다')
theme = '<script>try{var t=localStorage.getItem("luil-manual:theme")'
if out.count(theme) != 1:
    sys.exit('테마 스크립트를 찾지 못했다')
out = out.replace(theme, '<script>document.documentElement.lang="ko";try{var t=localStorage.getItem("luil-manual:theme")')
if '\ufffd' in out:
    sys.exit('U+FFFD 문자가 들어 있다')
os.makedirs(SP, exist_ok=True)
open(os.path.join(SP, 'index.html'), 'w', encoding='utf-8').write(out.rstrip() + '\n')

files = {}
for p in sorted(glob.glob(ROOT + '/*.html')):
    name = os.path.basename(p)
    if name != 'index.html':
        files[name] = p
for p in sorted(glob.glob(ROOT + '/assets/*')):
    if p.endswith(('.js', '.css')):
        files['assets/' + os.path.basename(p)] = p
# 미리보기 그림(luil이 그린 PNG). 카탈로그 카드와 컴포넌트 상세가 쓴다.
for p in sorted(glob.glob(ROOT + '/assets/previews/*.png')):
    files['assets/previews/' + os.path.basename(p)] = p
bad = [k for k, v in files.items() if not v.endswith('.png') and '\ufffd' in open(v, encoding='utf-8').read()]
if bad:
    sys.exit(f'U+FFFD 문자가 들어 있는 파일: {bad}')
json.dump(files, open(os.path.join(SP, 'publish_files.json'), 'w'), ensure_ascii=False, indent=1)
# 한 번에 올릴 수 있는 파일은 255개까지다. 넘으면 나눠 올릴 수 있게 묶음 파일도 쓴다.
# 첫 묶음은 홈과 함께 올리고, 나머지는 같은 주소에 files만 더해 올린다(올린 파일은 남는다).
LIMIT = 240
names = list(files)
chunks = [names[i:i + LIMIT] for i in range(0, len(names), LIMIT)]
if len(chunks) > 1:
    for n, chunk in enumerate(chunks, 1):
        json.dump({k: files[k] for k in chunk}, open(os.path.join(SP, f'publish_files_{n}.json'), 'w'), ensure_ascii=False, indent=1)
size = sum(os.path.getsize(v) for v in files.values()) + len(out.encode())
print(f'홈 {len(out.encode()):,} B, 파일 {len(files)}개, 합 {size/1e6:.2f} MB' + (f', 묶음 {len(chunks)}개(publish_files_1.json …)' if len(chunks) > 1 else ''))
