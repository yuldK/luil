"""설명서의 코드 발췌 줄 범위를 옛 커밋에서 새 커밋으로 옮긴다.

    python3 docs/manual/tools/remap_excerpts.py OLD NEW [--apply]   # 예: 563a855 origin/main

- data-src="path:a-b,c-d"의 범위와, 그 발췌를 쓰는 코드 읽기(.walk)의 data-lines를 옮긴다.
- 바뀐 줄과 겹치지 않는 범위는 diff의 줄 수 차이만큼 민다.
- 바뀐 줄과 겹치는 범위는 끝점만 옮기고(바뀐 덩어리 안이면 그 덩어리의 새 시작·끝으로) "검토"로 보고한다.
  내용이 달라졌으니 그 발췌의 범위와 둘레 글은 사람이 확인한다.
- 글로 적은 "파일:줄" 참조와 "N행"은 옮기지 않는다. 바뀐 파일 이름으로 문서를 찾아 따로 고친다.
"""
import glob, re, subprocess, sys

import os
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
MANUAL = os.path.join(ROOT, 'docs', 'manual')
OLD, NEW = sys.argv[1], sys.argv[2]
APPLY = '--apply' in sys.argv

_hunks = {}


def hunks(path):
    if path not in _hunks:
        out = subprocess.run(['git', '-C', ROOT, 'diff', '-U0', OLD, NEW, '--', path], capture_output=True, text=True).stdout
        hs = []
        for m in re.finditer(r'^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@', out, re.M):
            a = int(m.group(1)); b = int(m.group(2)) if m.group(2) is not None else 1
            c = int(m.group(3)); d = int(m.group(4)) if m.group(4) is not None else 1
            hs.append((a, b, c, d))
        _hunks[path] = hs
    return _hunks[path]


def shift_for(path, line):
    """옛 줄 line이 바뀌지 않았으면 새 줄 번호, 바뀌었으면 None."""
    delta = 0
    for a, b, c, d in hunks(path):
        if b > 0:
            if a <= line <= a + b - 1:
                return None
            if a + b - 1 < line:
                delta += d - b
        else:  # a줄 뒤에 끼움
            if a < line:
                delta += d
    return line + delta


def remap_range(path, s, e):
    """(새 s, 새 e, 겹침 여부)"""
    overlap = False
    for a, b, c, d in hunks(path):
        if b > 0 and not (a + b - 1 < s or a > e):
            overlap = True
        if b == 0 and s <= a < e:
            overlap = True
    if overlap:
        return map_edge(path, s, True), map_edge(path, e, False), True
    return shift_for(path, s), shift_for(path, e), False


def map_edge(path, line, start):
    """겹치는 범위의 끝점: 바뀌지 않은 줄이면 밀고, 바뀐 덩어리 안이면 그 덩어리의 새 시작·끝으로 붙인다."""
    n = shift_for(path, line)
    if n is not None:
        return n
    for a, b, c, d in hunks(path):
        if b > 0 and a <= line <= a + b - 1:
            if d == 0:
                return c + (1 if start else 0)
            return c if start else c + d - 1
    return line


def remap_spec(path, spec):
    parts, review = [], []
    for part in spec.split(','):
        if '-' in part:
            s, e = (int(x) for x in part.split('-'))
        else:
            s = e = int(part)
        ns, ne, ov = remap_range(path, s, e)
        if ov:
            review.append(f'{s}-{e}')
        parts.append(f'{ns}-{ne}' if ns != ne or '-' in part else f'{ns}')
    return ','.join(parts), review


def remap_lines_attr(path, spec):
    out, review = [], []
    for part in spec.split(','):
        if '-' in part:
            s, e = (int(x) for x in part.split('-'))
            ns, ne, ov = remap_range(path, s, e)
            if ov:
                review.append(part)
            out.append(f'{ns}-{ne}')
        else:
            s = int(part)
            ns, ne, ov = remap_range(path, s, s)
            if ov:
                review.append(part)
            out.append(f'{ns}')
    return ','.join(out), review


changed = set(subprocess.run(['git', '-C', ROOT, 'diff', '--name-only', OLD, NEW], capture_output=True, text=True).stdout.split())
total_moved = 0
reviews = []
for f in sorted(glob.glob(MANUAL + '/*.html')):
    s = open(f, encoding='utf-8', newline='').read()
    orig = s
    name = f.rsplit('/', 1)[1]

    # 코드 읽기: walk 블록 안의 첫 발췌 경로로 data-lines를 옮긴다
    def walk_sub(m):
        block = m.group(0)
        src = re.search(r'data-src="([^":]+):', block)
        if not src or src.group(1) not in changed:
            return block
        path = src.group(1)

        def lines_sub(mm):
            new, rv = remap_lines_attr(path, mm.group(1))
            if rv:
                reviews.append((name, 'walk data-lines', path, ','.join(rv)))
            return f'data-lines="{new}"'
        return re.sub(r'data-lines="([0-9,\-]+)"', lines_sub, block)
    s = re.sub(r'<div class="walk[^"]*".*?</ol>', walk_sub, s, flags=re.S)

    def src_sub(m):
        global total_moved
        path, spec = m.group(1), m.group(2)
        if path not in changed:
            return m.group(0)
        new, rv = remap_spec(path, spec)
        if rv:
            reviews.append((name, 'data-src', path, spec + '  (겹침: ' + ','.join(rv) + ')'))
        if new != spec:
            total_moved += 1
            print(f'{name}: {path}:{spec} -> {new}')
        return f'data-src="{path}:{new}"'
    s = re.sub(r'data-src="([^":]+):([0-9,\-]+)"', src_sub, s)

    if APPLY and s != orig:
        open(f, 'w', encoding='utf-8', newline='').write(s)

print(f'\n옮긴 발췌 {total_moved}개')
print('검토할 것:')
for r in reviews:
    print('  ', ' | '.join(r))
