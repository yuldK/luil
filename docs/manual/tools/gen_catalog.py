#!/usr/bin/env python3
"""컴포넌트 카탈로그의 데이터 파일을 만든다.

    python3 docs/manual/tools/gen_catalog.py            # assets/catalog.js를 쓴다
    python3 docs/manual/tools/gen_catalog.py --check    # 쓰지 않고, 정본과 어긋난 것이 있으면 실패한다

정본은 tools/catalog.json이다(카드 한 장 = 사용자가 부르는 이름 하나). 여기에 파일 상태에서 알 수 있는 두 가지를 붙인다.

    detail   c-<id>.html이 있으면 그 파일. 카드는 상세로 간다. 상세가 없는 카드만 page#anchor(다른 문서의 절)로 간다.
             다른 카드의 상세가 함께 다루는 카드는 catalog.json에 "detail": "c-button.html#usage-icon"처럼 직접 적는다.
    preview  assets/previews/<id>-light.png와 -dark.png가 둘 다 있으면 true. 없으면 카드는 형식 이름만 보인다.

상세 파일(c-<id>.html)이 있는 카드는 assets/manual.js의 DOCS에 있는 "catalog:pages" 표지 사이에도 한 줄씩 적는다.
검색 색인(gen_search.py)과 관련 헤더(gen_pages.py)가 그 줄로 상세 문서를 안다.

가이드(조리법)의 정본은 tools/guides.json이다. 가이드 하나가 g-<id>.html 한 쪽이다. 카드와 같이 assets/catalog.js의
guides에 싣고, 파일이 있는 가이드는 DOCS의 "guides:pages" 표지 사이에 적는다.

확인하는 것(가이드): id 중복, 없는 분류, 없는 카드, 없는 파일(g-<id>.html), guides.json에 없는 g-*.html,
절의 차례(goal·before·steps·check·next), <h1>과 title이 같은지.

확인하는 것: id 중복, 없는 분류, 없는 of, 없는 헤더·문서·절, include/에 없는 형식 이름, 카드에도 skipped에도 없는 요소 헤더.
"""
import html
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MANUAL = HERE.parent
ROOT = MANUAL.parent.parent
KEEP = ("id", "name", "category", "types", "summary", "kind", "of", "page", "anchor", "aliases")


def problems(cat):
    out = []
    cats = {c["id"] for c in cat["categories"]}
    ids = [c["id"] for c in cat["cards"]]
    for i in sorted({i for i in ids if ids.count(i) > 1}):
        out.append(f"id가 겹친다: {i}")
    anchors = {}
    for c in cat["cards"]:
        cid = c["id"]
        if not re.fullmatch(r"[a-z0-9]+(-[a-z0-9]+)*", cid):
            out.append(f"{cid}: id는 영문 소문자·숫자·하이픈만 쓴다")
        if c["category"] not in cats:
            out.append(f"{cid}: 없는 분류 {c['category']}")
        if c.get("of") and c["of"] not in ids:
            out.append(f"{cid}: of가 가리키는 카드가 없다 ({c['of']})")
        for h in c.get("headers", []):
            if not (ROOT / h).is_file():
                out.append(f"{cid}: 없는 헤더 {h}")
        if not c.get("page"):
            if not c.get("detail") and not (MANUAL / f"c-{cid}.html").is_file():
                out.append(f"{cid}: 상세(c-{cid}.html)도 detail도 page도 없다")
            continue
        page = MANUAL / c["page"]
        if not page.is_file():
            out.append(f"{cid}: 없는 문서 {c['page']}")
        elif c.get("anchor"):
            if c["page"] not in anchors:
                anchors[c["page"]] = set(re.findall(r'\bid="([^"]+)"', page.read_text(encoding="utf-8")))
            if c["anchor"] not in anchors[c["page"]]:
                out.append(f"{cid}: {c['page']}에 #{c['anchor']} 절이 없다")
    # 형식 이름은 include/ 아래에 낱말로 있어야 한다 (git grep 한 번으로 모아 본다)
    names = sorted({t for c in cat["cards"] for t in c.get("types", [])})
    if names:
        found = set()
        text = subprocess.run(["git", "-C", str(ROOT), "grep", "-ohwE", "|".join(map(re.escape, names)), "--", "include"], capture_output=True, text=True).stdout
        found.update(text.split())
        for c in cat["cards"]:
            for t in c.get("types", []):
                if t not in found:
                    out.append(f"{c['id']}: include/에 없는 이름 {t}")
    for c in cat["cards"]:
        if c.get("detail"):
            f, _, h = c["detail"].partition("#")
            if not (MANUAL / f).is_file():
                out.append(f"{c['id']}: 없는 상세 {f}")
            elif h and h not in set(re.findall(r'\bid="([^"]+)"', (MANUAL / f).read_text(encoding="utf-8"))):
                out.append(f"{c['id']}: {f}에 #{h} 자리가 없다")
    covered = {h for c in cat["cards"] for h in c.get("headers", [])} | {s["header"] for s in cat.get("skipped", [])}
    for h in sorted(p.relative_to(ROOT).as_posix() for p in (ROOT / "include" / "luil" / "ui").glob("*_element.h")):
        if h not in covered:
            out.append(f"카드에도 skipped에도 없는 요소 헤더: {h}")
    return out


def build(cat, guides=()):
    cards = []
    for c in cat["cards"]:
        row = {k: c[k] for k in KEEP if c.get(k) not in (None, "", [])}
        if c.get("detail"):
            row["detail"] = c["detail"]
        elif (MANUAL / f"c-{c['id']}.html").is_file():
            row["detail"] = f"c-{c['id']}.html"
        if all((MANUAL / "assets" / "previews" / f"{c['id']}-{t}.png").is_file() for t in ("light", "dark")):
            row["preview"] = True
        cards.append(row)
    payload = {"categories": cat["categories"], "cards": cards}
    if guides:
        payload["guides"] = [{k: g[k] for k in ("id", "title", "summary", "category", "cards") if g.get(k) not in (None, "", [])} for g in guides]
    return "/* tools/gen_catalog.py가 tools/catalog.json에서 만든다. 손으로 고치지 않는다. */\nwindow.LUIL_CATALOG = " + json.dumps(payload, ensure_ascii=False, separators=(",", ":")) + ";\n"


def load_guides():
    path = HERE / "guides.json"
    return json.loads(path.read_text(encoding="utf-8"))["guides"] if path.is_file() else []


def guide_problems(cat, guides):
    out = []
    cats = {c["id"] for c in cat["categories"]}
    cards = {c["id"] for c in cat["cards"]}
    ids = [g["id"] for g in guides]
    for i in sorted({i for i in ids if ids.count(i) > 1}):
        out.append(f"가이드 id가 겹친다: {i}")
    for g in guides:
        if not re.fullmatch(r"[a-z0-9]+(-[a-z0-9]+)*", g["id"]):
            out.append(f"가이드 {g['id']}: id는 영문 소문자·숫자·하이픈만 쓴다")
        if g["category"] not in cats:
            out.append(f"가이드 {g['id']}: 없는 분류 {g['category']}")
        for c in g.get("cards", []):
            if c not in cards:
                out.append(f"가이드 {g['id']}: 없는 카드 {c}")
        page = MANUAL / f"g-{g['id']}.html"
        if not page.is_file():
            out.append(f"가이드 {g['id']}: g-{g['id']}.html이 없다")
            continue
        # 학습 유형의 틀(AUTHORING §2.4): 절의 차례와 제목이 목록과 같은지 본다
        text = page.read_text(encoding="utf-8")
        if re.findall(r'<section class="sec" id="([a-z0-9-]+)"', text) != ["goal", "before", "steps", "check", "next"]:
            out.append(f"가이드 {g['id']}: 절이 goal·before·steps·check·next 차례가 아니다")
        h1 = re.search(r"<h1>(.*?)</h1>", text, re.S)
        if not h1 or html.unescape(re.sub(r"<[^>]+>", "", h1.group(1))).strip() != g["title"]:
            out.append(f"가이드 {g['id']}: <h1>이 guides.json의 title과 다르다")
    for f in sorted(MANUAL.glob("g-*.html")):
        if f.stem[2:] not in ids:
            out.append(f"guides.json에 없는 가이드 파일: {f.name}")
    return out


def guide_rows(guides):
    return [f'          {{ id: "g-{g["id"]}", file: "g-{g["id"]}.html", title: "{g["title"]}" }},' for g in guides if (MANUAL / f"g-{g['id']}.html").is_file()]


def sync_block(js, marker, rows):
    """manual.js에서 marker 표지 사이를 rows로 바꾼 글을 돌려준다. 표지가 없으면 None."""
    m = re.search(r"(          // " + marker + r"[^\n]*\n)(.*?)(          // /" + marker + r")", js, re.S)
    if not m:
        return None
    return js[: m.start(2)] + "".join(r + "\n" for r in rows) + js[m.end(2) :]


def docs_block(cat):
    """manual.js의 DOCS에 넣을 상세 문서 줄. 카탈로그의 카드 순서를 따른다."""
    rows = []
    for c in cat["cards"]:
        if (MANUAL / f"c-{c['id']}.html").is_file():
            rows.append(f'          {{ id: "c-{c["id"]}", file: "c-{c["id"]}.html", title: "{c["name"]}" }},')
    return rows


def sync_docs(cat, guides, write):
    path = MANUAL / "assets" / "manual.js"
    js = path.read_text(encoding="utf-8")
    new = sync_block(js, "catalog:pages", docs_block(cat))
    if new is None:
        return "manual.js에서 catalog:pages 표지를 찾지 못했다"
    new2 = sync_block(new, "guides:pages", guide_rows(guides))
    if new2 is None:
        return "manual.js에서 guides:pages 표지를 찾지 못했다"
    if new2 == js:
        return ""
    if write:
        path.write_text(new2, encoding="utf-8", newline="\n")
        return ""
    return "manual.js의 DOCS에 상세·가이드 문서 줄이 어긋났다. gen_catalog.py를 다시 돌린다."


def main():
    cat = json.loads((HERE / "catalog.json").read_text(encoding="utf-8"))
    guides = load_guides()
    bad = problems(cat) + guide_problems(cat, guides)
    for b in bad:
        print("문제:", b)
    text = build(cat, guides)
    out = MANUAL / "assets" / "catalog.js"
    if "--check" in sys.argv:
        stale = not out.is_file() or out.read_text(encoding="utf-8") != text
        if stale:
            print("assets/catalog.js가 정본과 다르다. gen_catalog.py를 다시 돌린다.")
        docs = sync_docs(cat, guides, False)
        if docs:
            print(docs)
        sys.exit(1 if bad or stale or docs else 0)
    out.write_text(text, encoding="utf-8", newline="\n")
    docs = sync_docs(cat, guides, True)
    if docs:
        print("문제:", docs)
        bad.append(docs)
    n = len(cat["cards"])
    print(f"카드 {n}장, 상세 {sum('\"detail\"' in json.dumps(c) for c in json.loads(text[text.index('{'):text.rindex('}') + 1])['cards'])}장, 미리보기 {text.count('\"preview\":true')}장, 가이드 {len(guides)}개, 문제 {len(bad)}개")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
