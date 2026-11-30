#!/usr/bin/env python3
"""글로 적은 "파일:줄" 참조를 옛 커밋에서 새 커밋으로 옮긴다(remap_excerpts.py가 하지 않는 부분).

    python3 docs/manual/tools/remap_prose.py OLD NEW [--apply]

remap_excerpts.py 다음에 돌린다. 옮기지 못하는 것이 둘 있어 사람이 본다.
- 파일 이름 없이 적은 줄 번호(":1480-1482", "522행", "390-392줄"). 줄이 밀린 파일의 이름으로 문서를 찾아 고친다.
- 아래 "모호한 것"(같은 이름의 파일이 저장소에 여럿).

- 바뀐 줄과 겹치지 않는 참조는 줄 수 차이만큼 민다. 겹치면 끝점만 옮기고 "검토"로 보고한다.
- 경로 없이 파일 이름만 적은 참조는 저장소에 그 이름이 하나일 때만 옮긴다. 여럿이면 "모호"로 보고한다.
- data-src 값, 코드 상자(script type=text/plain), 자동 영역은 건드리지 않는다.
"""
import collections, glob, os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
MANUAL = os.path.join(ROOT, "docs", "manual")
OLD, NEW = sys.argv[1], sys.argv[2]
APPLY = "--apply" in sys.argv
git = lambda *a: subprocess.run(["git", "-C", ROOT, *a], capture_output=True, text=True).stdout
changed = [l for l in git("diff", "--name-only", OLD, NEW, "--", "include", "src", "examples", "tests", "docs", "cmake", "assets", "scripts", "CMakeLists.txt", "CMakePresets.json").split("\n") if l and not l.startswith("docs/manual/")]
allfiles = [l for l in git("ls-tree", "-r", "--name-only", OLD).split("\n") if l and not l.startswith("docs/manual/")]
by_base = collections.defaultdict(list)
for f in allfiles:
    by_base[os.path.basename(f)].append(f)
_h = {}


def hunks(path):
    if path not in _h:
        out = git("diff", "-U0", OLD, NEW, "--", path)
        _h[path] = [(int(m.group(1)), int(m.group(2)) if m.group(2) is not None else 1, int(m.group(3)), int(m.group(4)) if m.group(4) is not None else 1) for m in re.finditer(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@", out, re.M)]
    return _h[path]


def map_line(path, line, start):
    """(새 줄, 겹침)"""
    delta = 0
    for a, b, c, d in hunks(path):
        if b > 0:
            if a <= line <= a + b - 1:
                return (c if start else c + max(d, 1) - 1), True
            if a + b - 1 < line:
                delta += d - b
        elif a < line:
            delta += d
    return line + delta, False


REF = re.compile(r"(?<![\w/.-])((?:[\w.-]+/)*[\w.-]+\.(?:cpp|h|mm|md|cmake|json))((?:</code>)?):(\d+(?:[-–]\d+)?(?:,\s?\d+(?:[-–]\d+)?)*)(?![\d])")
SKIP = re.compile(r'(<script type="text/plain".*?</script>|data-src="[^"]*"|data-lines="[^"]*"|<!-- auto:headers.*?<!-- /auto:headers -->)', re.S)
review, amb, moved = [], collections.Counter(), 0
for f in sorted(glob.glob(os.path.join(MANUAL, "*.html"))):
    name = os.path.basename(f)
    s = open(f, encoding="utf-8", newline="").read()

    def sub(m):
        global moved
        p = m.group(1)
        if p in changed:
            path = p
        else:
            c = [x for x in by_base.get(os.path.basename(p), []) if x.endswith("/" + p) or x == p]
            if not c:
                return m.group(0)
            if not any(x in changed for x in c):
                return m.group(0)
            if len(c) > 1:
                amb[(name, m.group(0))] += 1
                return m.group(0)
            path = c[0]
        out, flag = [], False
        for part in re.split(r"(,\s?)", m.group(3)):
            if part.startswith(","):
                out.append(part)
                continue
            mm = re.fullmatch(r"(\d+)(?:([-–])(\d+))?", part)
            a, o1 = map_line(path, int(mm.group(1)), True)
            if mm.group(3):
                b, o2 = map_line(path, int(mm.group(3)), False)
                # 범위 안쪽에 바뀐 줄이 든 경우도 겹침이다
                o3 = any((bb > 0 and not (aa + bb - 1 < int(mm.group(1)) or aa > int(mm.group(3)))) or (bb == 0 and int(mm.group(1)) <= aa < int(mm.group(3))) for aa, bb, cc, dd in hunks(path))
                flag |= o1 or o2 or o3
                out.append(f"{a}{mm.group(2)}{b}")
            else:
                flag |= o1
                out.append(str(a))
        new = m.group(1) + m.group(2) + ":" + "".join(out)
        if flag:
            review.append(f"{name}: {m.group(0)} -> {new}")
        if new != m.group(0):
            moved += 1
        return new

    parts = SKIP.split(s)
    t = "".join(p if i % 2 else REF.sub(sub, p) for i, p in enumerate(parts))
    if t != s and APPLY:
        open(f, "w", encoding="utf-8", newline="").write(t)
print("옮긴 참조", moved, "/ 검토", len(review), "/ 모호", sum(amb.values()))
print("\n검토할 것:")
print("\n".join(review))
print("\n모호한 것:")
for (n, r), c in sorted(amb.items()):
    print(f"{n}: {r}")
