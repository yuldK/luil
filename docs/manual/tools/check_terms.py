#!/usr/bin/env python3
"""설명서 글에 쓰지 않기로 한 옛말이 남았는지 본다 (AUTHORING.md §5.3).

    python3 docs/manual/tools/check_terms.py [page.html ...]

뜻이 하나뿐이라 기계로 가를 수 있는 낱말만 본다. 문맥을 봐야 하는 낱말(목록, 표, 배치, 글, 그림 …)은 사람이 본다.
원문 발췌(data-src 블록)와 머리말(data-prelude), <code>, gen_pages.py가 헤더 주석에서 만든 "관련 헤더" 칸은 보지 않는다.
luil 소스의 주석은 옛말을 쓰기 때문이다.
"""
import re
import sys
from pathlib import Path

MANUAL = Path(__file__).resolve().parent.parent
BANNED = {
    "단추": "버튼", "초점": "포커스", "글꼴": "폰트", "사건": "이벤트", "끌기": "드래그", "끌어 놓기": "드래그 앤 드롭",
    "대화 상자": "다이얼로그", "메시지 상자": "메시지 박스", "몸짓": "제스처", "풍선": "툴팁/티칭 팁", "손잡이": "핸들", "덮개": "오버레이",
    "탭 막대": "탭 바", "메뉴 막대": "메뉴 바", "도구 막대": "툴바", "스크롤 막대": "스크롤바", "제목 막대": "타이틀 바", "정보 막대": "인포 바",
}
RX = re.compile("|".join(sorted(map(re.escape, BANNED), key=len, reverse=True)))
HOLES = [
    re.compile(r'<div class="code[^"]*"[^>]*\bdata-src="[^>]*>\s*<script type="text/plain">.*?</script>', re.S),
    re.compile(r'<script type="text/plain"[^>]*data-prelude[^>]*>.*?</script>', re.S),
    re.compile(r"<code\b[^>]*>.*?</code>", re.S),
    re.compile(r"<!-- auto:headers\b.*?<!-- /auto:headers -->", re.S),
]


def blank(m):
    return re.sub(r"[^\n]", " ", m.group(0))


def main():
    files = [Path(a) for a in sys.argv[1:]] or sorted(MANUAL.glob("*.html"))
    total = 0
    for f in files:
        text = f.read_text(encoding="utf-8")
        for h in HOLES:
            text = h.sub(blank, text)
        for no, line in enumerate(text.split("\n"), 1):
            for m in RX.finditer(line):
                total += 1
                print(f"{f.name}:{no}: {m.group(0)} → {BANNED[m.group(0)]}  …{line[max(0, m.start() - 16):m.end() + 12].strip()}…")
    print(f"검사한 문서 {len(files)}개, 옛말 {total}곳")
    sys.exit(1 if total else 0)


if __name__ == "__main__":
    main()
