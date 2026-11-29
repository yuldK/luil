# 설명서 문서 쓰는 법

luil 설명서(`docs/manual/`)의 문서를 더하거나 고칠 때 지키는 규칙이다. 대상 독자는 luil로 앱을 만드는 C++ 개발자다.
독자가 "트리 뷰를 어떻게 만드나", "펼침 상태는 누가 들고 있나" 같은 구체적인 물음의 답을 찾을 수 있어야 한다.

설명서는 세 가지 방향을 따른다(2026-11-29에 정했다).

- **글:** 토스 테크니컬 라이팅 가이드(https://technical-writing.dev)의 원칙을 따른다. 문서마다 유형을 정하고(§2.2), 유형의 필수 요소를 채우고, 문장을 다듬는다(§5). 가이드는 CC BY-NC-SA 4.0이라 문장을 옮겨 오지 않고 원칙만 따른다.
- **컴포넌트:** 카탈로그(`components.html`)의 미리보기 카드에서 상세(`c-<id>.html`)로 들어간다(§2.3, §4.1).
- **UX:** 웹 문서보다 앱에 가깝다. 내비게이션 레일(좁은 화면은 아래 탭 바), 앱 바와 "뒤로", 검색 팔레트, 목록 화면에서 상세로 들어가는 짜임이다. 껍데기는 `assets/manual.js`가 모든 문서에 똑같이 세운다.

카드 84장에는 모두 상세가 있다. 가족 문서(`lists.html` 등 컴포넌트 여럿을 한 문서에 담은 옛 문서)는 조리법("만들기" 절)을 품고 있어 아직 남아 있고, 상세가 그 절로 링크한다. 가족 문서는 §2.4의 옛 차례를 따른다. 조리법을 학습 유형 문서로 떼어 내면 가족 문서를 없앤다.

## 1. 정확성 규칙 (가장 먼저)

- **헤더와 소스가 정본이다.** 설계 문서(`docs/*.md`)와 코드가 다르면 코드를 따르고, 다른 점을 문서의 "함정"이나 주석에 적는다.
- **지어낸 API를 쓰지 않는다.** 본문의 `<code>` 안 이름은 `tools/check_ids.py`가 저장소에서 찾는다.
  앱 쪽 예시 이름(앱 함수, 가상의 intent)은 `<code class="free">`로 표시한다.
- **선언은 원문으로 보인다.** 설정 구조체·열거형·함수 선언은 손으로 옮기지 않고 `data-src` 발췌로 싣는다(아래 3.1).
- **예제 코드의 출처.** 먼저 `examples/`·`tests/`에서 발췌한다. 이 둘은 빌드되고 도는 코드다.
  저장소에 예제가 없을 때만 손으로 쓰고, 그 예제는 `data-compile`로 표시해 `tools/check_samples.py`가 컴파일하게 한다.
- **확인하지 못한 동작은 단정하지 않는다.** "코드에서 확인할 수 없다"고 적는다. 플랫폼에서 직접 돌려 보지 않은 것은 그렇다고 쓴다.
- 줄 번호는 `assets/manual.js`의 `DOCS.commit` 기준이다.

## 2. 문서의 짜임

### 2.1 파일 머리

```html
<!doctype html>
<html lang="ko">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<meta name="claude:viewport-fit-sides" content="cover">
<title>{제목} · luil 설명서</title>
<meta name="description" content="luil 설명서 — {한 문장}">
(글꼴 link 셋과 assets/manual.css, 테마 스크립트 — 기존 문서에서 그대로 옮긴다)
<style> /* 이 문서만의 실습 스타일. 색은 manual.css의 토큰(var(--…))만 쓴다 */ </style>
</head>
<body data-page="{manual.js DOCS의 id}">
<header class="topbar"></header>
<div class="doc-shell">
  <nav class="sitenav" aria-label="문서 목록"></nav>
  <main class="doc-main">
    <header class="doc-head">
      <div class="crumbs" data-auto></div>
      <h1>{제목}</h1>
      <p class="summary">{이 문서가 답하는 것, 두세 문장}</p>
      <div class="head-cols">
        <dl class="meta">
          <div><dt>관련 소스</dt><dd><code>list_element.h</code>·…</dd></div>
          <div><dt>실습</dt><dd>{실습 이름}</dd></div>
          <div><dt>먼저 읽기</dt><dd><a class="xref" href="ui-tree.html">불변 UI tree</a> · …</dd></div>
        </dl>
        <div class="goals">
          <h2><i class="ci" aria-hidden="true">&#xEB20;</i>이 문서를 읽으면</h2>
          <ol><li>…</li></ol>
        </div>
      </div>
    </header>
    <div class="doc-body">
      <section class="sec" id="…"> … </section>
      …
    </div>
    <nav class="pager" data-auto aria-label="앞뒤 문서"></nav>
  </main>
</div>
<footer class="site-foot"></footer>
<script src="https://cdnjs.cloudflare.com/ajax/libs/highlight.js/11.9.0/highlight.min.js"></script>
<script src="assets/manual.js"></script>
<script> /* 실습 스크립트 */ </script>
</body>
</html>
```

새 문서는 `assets/manual.js`의 `DOCS.sections`에 한 줄이 있어야 목록 창·앞뒤 문서·검색에 잡힌다. 줄의 꼴은
`{ id: "…", file: "…", title: "…" }` 그대로 둔다(`gen_search.py`가 이 꼴로 읽는다).
`tools/manifest.json`의 `headers` 표가 그 문서 id를 가리키는 헤더들이 이 문서가 설명해야 할 범위다.

껍데기(`header.topbar`, `nav.sitenav`, 레일)는 비워 두면 `manual.js`가 채운다. 레일의 다섯 자리는 홈·컴포넌트·개념·플랫폼·API이고,
문서가 어느 자리에 속하는지는 `DOCS.sections`의 `rail`이 정한다. 앱 바의 "뒤로"는 그 자리의 목록 화면(`DOCS.hubs`)으로 간다.
목록 화면 가운데 `concepts.html`과 `app.html`은 손으로 쓴 목록이다. 문서를 더하거나 제목을 바꾸면 여기의 줄도 고친다.

### 2.2 문서 유형

문서를 쓰기 전에 독자가 무엇을 하러 왔는지로 유형을 하나 정한다. 유형마다 빠뜨리면 안 되는 것이 있다.
한 문서에는 한 유형만 담는다. 두 유형이 섞이면 나눈다.

| 유형 | 독자가 하려는 일 | 빠뜨리면 안 되는 것 | 설명서에서 |
|---|---|---|---|
| 참조 | 쓰는 중에 정확한 사실을 찾는다 | 개요, 설정(속성과 옵션), 선언 원문, 사용 예 | 컴포넌트 상세 `c-*.html`(§2.3), API 찾아보기 |
| 학습 | 처음부터 따라 해서 하나를 만든다 | 목표, 준비할 것, 단계, 결과 확인 | 설치와 첫 앱, "○○ 만들기" 조리법 |
| 문제 해결 | 막힌 것을 푼다 | 문제 상황, 원인, 해결 방법, 확인 방법 | 상세의 "문제 해결" 탭, 자주 묻는 질문 |
| 설명 | 왜 이렇게 생겼는지 이해한다 | 개념, 생겨난 배경, 활용 | 핵심 개념 문서, luil 개요 |

조리법은 지금 가족 문서의 "만들기" 절(`lists.html#build-tree` 등)에 있다. 상세는 조리법을 길게 품지 않고 링크한다.

### 2.3 컴포넌트 상세 (`c-<id>.html`)

카드 한 장에 상세 하나다. `<id>`는 `tools/catalog.json`의 카드 id와 같다. 참조 유형이므로 독자는 필요한 칸만 열어 본다.
본문은 `<div class="doc-body" data-tabs>`이고, 바로 아래의 `<section class="sec" id="…" data-tab="탭 이름">` 하나가 탭 한 칸이 된다.
탭마다 주소(`#id`)가 있어 링크와 검색 결과가 그 칸을 바로 연다. 스크립트 없이는 모든 절이 차례로 보인다.

머리:

```html
<header class="doc-head c-head">
  <div class="crumbs" data-auto></div>
  <figure class="c-preview"><img data-preview="{카드 id}" alt="{그림이 보여 주는 것}" width="320" height="180"></figure>
  <div class="c-title">
    <h1>{카드 이름}</h1>
    <p class="summary">{무엇이고 독자가 무엇을 얻나, 두 문장}</p>
    <p class="c-types"><code>{대표 형식}</code> …</p>
  </div>
</header>
```

탭은 아래 차례와 id를 지킨다. 해당하는 내용이 없는 칸은 만들지 않는다(빈 칸을 두지 않는다).

| 탭 | id | 담는 것 |
|---|---|---|
| 개요 | `overview` | 언제 쓰나. 비슷한 컴포넌트와 고르는 기준(표). 상태는 누가 드는가. 실습이 있으면 여기에 둔다. |
| 사용 예 | `usage` | 가장 짧은 완성 예 하나를 먼저. 그다음 흔한 변형을 `<h3>`으로 서너 개. 조리법은 링크한다. |
| 설정 | `config` | 설정 구조체 원문 발췌와 필드 표(이름·기본값·뜻·주의). |
| 이벤트 | `events` | 무엇을 하면 어떤 메시지가 어느 스레드로 가나. 앱이 할 일. |
| 키보드·접근성 | `keyboard` | 키 표(소스 줄 근거), 포커스, 보조 기술이 읽는 역할·상태. |
| 플랫폼 | `platforms` | 터치·모바일·OS별로 다른 것. 같으면 "같다"고 적는다. |
| 문제 해결 | `troubleshooting` | 조용히 틀리는 자리를 "문제 상황 → 해결 → 확인"으로. 그 뒤에 자주 묻는 질문(`details.faq`). |
| 관련 | `related` | 관련 컴포넌트, 조리법, 개념 문서. |
| 관련 헤더 | `headers` | `tools/gen_pages.py`가 자동으로 넣는다. 손으로 쓰지 않는다. |

- `id`에 `settings`, `sidebar`, `downloads`, `customize`, `upgrade`, `comment-…`는 쓰지 않는다(아티팩트 예약어). 그래서 설정 탭이 `config`다.
- 접힌 칸은 높이만 접히고 폭은 살아 있다. 실습은 평소처럼 폭을 재면 된다.
- 상세에는 앞뒤 문서(`nav.pager`)를 두지 않는다. 카탈로그에서 들어오는 화면이라 읽는 순서가 없다.
- `doc-body`의 끝에 빈 표지 `<!-- auto:headers --><!-- /auto:headers -->`를 둔다. `gen_pages.py`가 그 자리에 "관련 헤더" 칸을 넣는다.
- 한 상세가 카드 둘을 다루면(버튼과 아이콘 버튼) 다른 카드는 `catalog.json`에 `"detail": "c-button.html#usage-icon"`처럼 적어 그 자리로 잇는다.
- 상세를 새로 만들면 `gen_catalog.py` → `gen_pages.py` → `gen_search.py`를 돌린다. `gen_catalog.py`가 카드를 상세로 잇고 `manual.js`의 `DOCS`(`catalog:pages` 표지 사이)에 한 줄을 적는다. `gen_pages.py`는 카드의 `headers`로 "관련 헤더" 칸을 채운다. 손으로 등록할 것은 없다.
- 바탕 카드와 모드 카드(체크박스와 토글 스위치, 리스트와 트리 뷰)는 같은 내용을 되풀이하지 않는다. 모드의 상세는 그 모드에서 달라지는 것만 쓰고, 머리에 `<p class="c-of">`로 바탕을 가리키고, 공통 설정은 바탕의 `#config`로 링크한다.
- 다른 상세의 문서 안 자리로 링크할 때는 탭 id(`#usage`, `#config` 등)만 쓴다. 그 밖의 자리는 그 문서가 고치면 깨진다.
- 실습은 가족 문서의 것을 다시 쓸 수 있다. 마크업과 한 줄 초기화만 가져오고 자산 js는 `<script src>`로 같이 쓴다. 자산을 고칠 때는 그것을 쓰는 문서를 모두 본다(`grep -l '자산이름' docs/manual/*.html`).

### 2.4 가족 문서의 조각 차례 (옮기는 중)

가족 문서(`buttons.html`, `lists.html` 등 컴포넌트 여럿을 한 문서에 담은 것)는 아래 차례를 따른다. 상세로 다 옮기면 이 절은 없앤다.

조각마다 `<section class="sec" id="영문-이름">`이고 머리는 `<header class="sec-head"><h2>…</h2><p class="lede">한 문장</p></header>`다.
id는 영문 소문자·숫자·하이픈만 쓴다. `sidebar`, `settings`, `downloads`, `comment-…`는 쓰지 않는다(아티팩트 예약어).

1. **개요** (`overview`) — 무엇이고 언제 쓰나. 비슷한 요소와 고르는 기준(표).
2. **개념** (`concepts`) — 상태는 누가 들고 무엇이 메시지로 오가나. 그림(SVG)이나 흐름도가 잘 맞는다.
3. **만들기** (`build-…` 여럿) — 단계별 조리법. 조각마다 한 가지 일: "평평한 목록", "트리 뷰", "여러 개 선택"….
   코드 → 설명 → 결과. 앱 상태 구조체, frame을 짓는 함수, `handle`의 갈래를 모두 보인다.
4. **설정 레퍼런스** (`config`) — 구조체 원문 발췌(`data-src`)와 필드 표(이름·기본값·뜻·주의).
5. **사건과 메시지** (`messages`) — 무엇을 누르면 어떤 메시지가 어느 스레드로 가나. 앱이 할 일.
6. **키보드와 접근성** (`keyboard`) — 키 표(소스 줄 근거), 보조 기술이 읽는 역할·상태.
7. **플랫폼 차이** (`platforms`) — 터치·모바일·OS별로 다른 것. 같은 것도 "같다"고 적는다.
8. **함정** (`pitfalls`) — 조용히 틀리는 자리. 코드·문서의 경고를 근거로.
9. **자주 묻는 질문** (`faq`, `data-toc="자주 묻는 질문"`) — 개발자가 실제로 물을 법한 질문 10개 이상.
   개념 문서는 이 뒤에 **사례로 확인하기**(`data-toc="사례로 확인하기" data-kind="case"`)를 둘 수 있다. 입력과 상태를 하나 정해 두고 luil이 무엇을 하는지 따라간 결과다. 질문이 아니므로 `gen_search.py`는 이 절의 `details.faq`를 "사례"로 색인하고 검색에서 질문보다 낮게 친다.
10. **이 문서가 다루는 헤더** — `tools/gen_pages.py`가 자동으로 넣는다. 손으로 쓰지 않는다.

개념 문서(스레드, tree…)는 이 차례를 따르지 않아도 되지만 끝의 질문과 헤더 영역은 같다.

## 3. 부품

### 3.1 원문 발췌

```html
<div class="code" data-lang="cpp" data-src="include/luil/ui/list_element.h:21-36"><script type="text/plain">
</script></div>
```
`python3 docs/manual/tools/fill_excerpts.py`가 원문 줄을 채우고 `data-path`·`data-start`를 단다.
여러 범위는 `path:a-b,c-d`. 머리의 경로가 GitHub의 그 줄로 이어진다.

### 3.2 손으로 쓴 예제 (컴파일 확인)

```html
<div class="code" data-lang="cpp" data-label="앱 상태와 frame" data-compile="pre-lists"><script type="text/plain">
… 예제 …
</script></div>
<script type="text/plain" id="pre-lists" data-prelude>
#include "luil/ui/list_element.h"
namespace sample { /*SAMPLE*/ }
</script>
```
머리말(prelude)은 화면에 보이지 않는다. `/*SAMPLE*/` 자리에 예제가 들어가 `g++ -std=c++20 -fsyntax-only`로 컴파일된다.
`data-compile="tu"`면 예제 자체가 완전한 번역 단위다. 화면에는 "컴파일 확인" 표지가 붙는다.

### 3.3 코드 읽기 (줄 단위 해설)

```html
<div class="walk side">
  <div class="code" data-lang="cpp" data-src="…"><script type="text/plain"></script></div>
  <ol class="walk-steps-src">
    <li data-lines="21-24" data-title="단계 이름">설명</li>
  </ol>
</div>
```

### 3.4 그 밖의 부품

| 부품 | 표기 |
|---|---|
| 본문 | `<div class="prose"><p>…</p></div>` |
| 알림 판 | `<div class="callout key\|warn\|think"><i class="ci" aria-hidden="true">&#xEA61;</i><div><span class="ttl">제목</span>본문</div></div>` (`key`=핵심, `warn`=주의, 없음=참고) |
| 표 | `<div class="table-wrap"><table class="t"><thead>…</thead><tbody>…</tbody></table></div>` |
| 탭 | `<div class="tabs"><section data-tab="Windows">…</section>…</div>` |
| 실습 창 | `<div class="lw" data-title="이름" data-surface="대응하는 luil 형식" data-reset id="…"><div class="lw-body">…</div><div class="lw-foot">설명</div></div>` — 처음 상태로 돌리는 단추를 누르면 `lw-reset` 사건이 온다 |
| 판 | `<div class="panel"><h4>…</h4><p>…</p></div>` |
| 요약 | `<ol class="recap"><li>…</li></ol>` |
| 질문 | `<div class="faq-list"><details class="faq"><summary>질문</summary><div class="faq-a"><p class="faq-short">짧은 답</p><p>근거와 설명</p></div></details></div>` |
| 문서 링크 | `<a class="xref" href="ui-tree.html#s5">hit test</a>` |
| 용어 풍선 | `<span class="term" data-term="MPSC" data-tip="설명">MPSC</span>` |
| 아이콘 | Codicon 글리프 `<i class="ci" aria-hidden="true">&#xEB20;</i>`. 이모지는 쓰지 않는다 |

실습 스크립트는 `window.LU`의 `el`, `svg`, `icon`, `flow`, `sourceUrl`, `onTheme`, `reduced`, `store`를 쓴다.
색은 CSS 토큰으로만 칠하고(`var(--accent)` 따위), `onTheme`으로 테마가 바뀔 때 다시 그린다.
움직임은 `LU.reduced()`가 참이면 줄인다. 키보드로 다룰 수 있어야 하고, 390px 폭에서 가로로 넘치지 않아야 한다.

## 4. 카탈로그, 미리보기, 실습

### 4.1 카탈로그와 미리보기 그림

- 카드의 정본은 `tools/catalog.json`이다. 카드 한 장은 헤더 하나가 아니라 **사용자가 부르는 이름** 하나다. 트리 뷰처럼 다른 요소의 모드나 속성이어도 따로 찾는 이름이면 카드가 된다(`kind`, `of`).
- `python3 docs/manual/tools/gen_catalog.py`가 `assets/catalog.js`를 만든다. 카드에 `c-<id>.html`이 있으면 상세로, 없으면 `page#anchor`로 잇는다.
- 미리보기는 luil이 실제로 그린 그림이다. `tools/preview/`의 실행 파일이 카드마다 요소를 지어 밝은·어두운 테마로 그리고
  `assets/previews/<id>-light.png`, `<id>-dark.png`를 쓴다. 창과 GPU는 쓰지 않는다. 빌드와 실행은 `tools/preview/README.md`에 있다.
- 그림은 손으로 고치지 않는다. 카드 함수(`tools/preview/preview.cpp`)를 고치고 다시 뽑는다. 같은 소스면 같은 바이트가 나온다.
- 문서에서는 `<img data-preview="{id}">`만 쓴다. `manual.js`가 지금 테마에 맞는 파일을 건다.

### 4.2 실습(인터랙티브 재현)

- luil의 동작을 브라우저로 옮긴 것이다. 규칙마다 소스 줄 근거가 있어야 하고, 근거가 없는 동작은 넣지 않는다.
- 실습 아래(`lw-foot`)에 "무엇을 옮겼고 무엇은 옮기지 않았나"를 적는다. 그림은 luil의 실제 렌더링이 아니라 재현이다.
- 실습이 내는 메시지를 기록 창에 보이면 좋다: 사용자가 누른 것 → element가 낸 메시지 → 앱이 바꾼 상태.

## 5. 글

쓴 뒤에는 유형(§2.2) → 구조 → 문장 순서로 세 번 본다.

### 5.1 구조

- 한 문서, 한 탭, 한 절은 한 가지만 다룬다. 제목이 `<h4>`까지 내려가면 나눈다.
- 독자가 얻는 것을 먼저 쓴다. 준비물과 설정 같은 비용은 그 뒤다. 사용 예는 완성된 코드가 먼저고 설명이 뒤다.
- 제목은 핵심 낱말을 담아 30자 안으로 쓰고, 같은 층의 제목은 꼴을 맞춘다("○○ 만들기", "○○ 다루기").
- 같은 종류의 문서는 같은 차례로 쓴다(§2.3의 탭 차례). 독자가 어디에 무엇이 있을지 미리 안다.
- 이유를 생략하지 않는다. "이렇게 한다" 뒤에 왜 그런지가 한 문장 따라온다.

### 5.2 문장

- 평서형(해라체): "~다", "~한다". 독자를 부르지 않는다.
- 주어를 분명히 쓴다. 누가 하는지(앱, luil, input thread)가 문장에 보여야 한다.
- 문장은 짧게. 한 문단에 한 생각. 빼도 뜻이 같은 말은 뺀다.
- 모호한 명사보다 동사와 숫자로 쓴다. 숫자에는 단위(논리 픽셀, ms)와 근거를 붙인다.
- 번역투와 필요 없는 한자어를 피한다("~에 의해", "~를 통해", "수행한다").
- 영어 형식 이름은 `<code>`로 쓴다.

### 5.3 용어

같은 개념에는 같은 말을 쓴다. 업계에서 흔히 쓰는 표기를 따른다. 라이브러리 주석과 커밋 메시지의 말(단추, 초점 등)과 달라도 설명서는 아래 표를 따른다.
옛말은 검색 별칭(`manual.js`의 `SEARCH_ALIASES`)으로만 남긴다.

| 쓰는 말 | 쓰지 않는 말 | 비고 |
|---|---|---|
| 버튼 | 단추 | |
| 포커스 | 초점 | |
| 폰트 | 글꼴 | |
| 드래그, 드래그 앤 드롭, 드롭 | 끌기, 끌어 놓기, 놓기 | 동사는 "드래그한다", "드롭한다" |
| 호버 | 떠 있음 | "마우스를 올리면"으로 풀어 써도 된다 |
| 이벤트 | 사건 | |
| 테스트 | 시험 | |
| 툴팁, 티칭 팁 | 풍선, 도움말 풍선, 안내 풍선 | 호버 도움말은 툴팁, teaching tip은 티칭 팁 |
| 메뉴 바, 탭 바, 툴바, 상태 바, 타이틀 바, 스크롤바, 프로그레스 바 | ○○ 막대 | |
| 다이얼로그, 메시지 박스 | 대화 상자, 메시지 상자 | |
| 데이트 피커, 타임 피커, 컬러 피커 | 날짜·시간·색 고르기 | |
| 리스트, 테이블 | 목록, 표 | 컴포넌트를 가리킬 때만. 일반적인 나열은 "목록", 문서의 표는 "표" |
| 레이아웃 | 배치 | 컴포넌트를 놓는 일과 그 결과 |
| 텍스트 | 글 | 화면에 그리는 문자열. 문서의 글은 "글" |
| 이미지 | 그림 | 컴포넌트와 파일. 문서의 도해는 "그림" |
| 라이트 테마, 다크 테마 | 밝게, 어둡게 | |
| 애니메이션 | 움직임 | OS 설정 이름 "움직임 줄이기"는 그대로 |
| 비디오, 웹뷰 | 영상, 웹 | 컴포넌트 이름일 때 |
| 그룹, 레이어, 제스처, 오버레이, 핸들 | 묶음, 겹, 몸짓, 덮개, 손잡이 | |
| 목차, 순서 | 차례 | 문서의 것은 목차, 일의 것은 순서 |

그대로 두는 말: 창, 누르다·눌림, 선택, 테두리, 모서리, 여백, 간격, 실행 취소, 붙여넣기, 실습, 발췌.

## 6. 다 쓴 뒤 돌리는 것

문서 하나를 쓸 때는 그 문서만 넘긴다 (여럿이 함께 쓸 때 서로의 파일을 덮지 않는다).

```bash
python3 docs/manual/tools/fill_excerpts.py docs/manual/lists.html          # 발췌 채우기
python3 docs/manual/tools/gen_pages.py docs/manual/lists.html              # 관련 헤더 영역
python3 docs/manual/tools/fill_excerpts.py --check docs/manual/lists.html  # 발췌 = 원문
python3 docs/manual/tools/check_ids.py docs/manual/lists.html              # 지어낸 이름 없음
python3 docs/manual/tools/check_samples.py docs/manual/lists.html          # 손으로 쓴 예제가 컴파일됨
python3 docs/manual/tools/check_terms.py docs/manual/lists.html            # 쓰지 않기로 한 옛말이 없음 (§5.3)
node docs/manual/tools/check_page.mjs docs/manual/lists.html               # 브라우저 네 가지: 오류·넘침·빈 코드
```

설명서 전체를 손볼 때(관리자):

```bash
python3 docs/manual/tools/gen_api.py        # API가 바뀌었으면 (libclang 필요) → assets/api-index.js
python3 docs/manual/tools/gen_pages.py      # 모든 문서의 관련 헤더 영역
python3 docs/manual/tools/gen_search.py     # 검색 색인·문서 지도
python3 docs/manual/tools/gen_catalog.py    # 카탈로그 카드 (catalog.json·상세·미리보기가 바뀌었으면) → assets/catalog.js
python3 docs/manual/tools/check_coverage.py # 헤더마다 문서
```

설명서 전체를 한 번에 점검하거나, 기준 커밋을 옮기거나, 아티팩트로 올릴 때:

```bash
node docs/manual/tools/check_site.mjs                    # 모든 문서 × 네 가지 + 내부 링크와 #자리 전부 (HLJS_DIR는 선택)
python3 docs/manual/tools/remap_excerpts.py OLD NEW      # 발췌 줄 범위를 옛 커밋에서 새 커밋으로 (보고만; --apply로 적용)
python3 docs/manual/tools/repo_stats.py COMMIT           # 그 커밋의 소스 줄 수 같은 수치 (본문 수치를 고칠 때)
python3 docs/manual/tools/subset_icons.py                # 새 Codicon 글리프를 쓴 뒤: manual.css의 부분 집합 글꼴을 다시 짓는다
python3 docs/manual/tools/make_publish.py OUT_DIR        # 아티팩트로 올릴 index.html과 files 지도(publish_files.json)
```

기준 커밋을 옮기는 순서와 아티팩트를 올리는 순서는 `docs/manual/HANDOFF.md` §3.4·§3.5에 있다.

## 7. 본보기

컴포넌트 상세의 본보기는 `c-button.html`(독립 요소), `c-tree-view.html`(다른 요소의 모드, 실습 포함), `c-file-dialog.html`(플랫폼 서비스)이다. 탭 차례, 칸마다의 길이, 사용 예의 꼴을 그대로 따른다.

`lists.html`(목록과 트리 뷰)이 가족 문서의 본보기다. 조각 차례, 발췌와 손 예제의 비율, 표의 모양,
함정(`ol.recap`)과 질문(`details.faq`)의 글투를 그대로 따른다. 실습은 `assets/lists-lab.js`처럼 문서 이름의
`assets/<문서>-lab.js` 하나에 두고, 원본 함수를 옮겼으면 `assets/treemodel.js`처럼 따로 떼어 원본과 대조할 수 있게 한다.

여럿이 나눠 쓸 때 공용 파일(`assets/manual.css`, `assets/manual.js`, `tools/*`, `manifest.json`, 다른 문서)은
고치지 않는다. 문서만의 스타일은 그 문서의 `<style>`에 둔다. 차례(`DOCS`)와 manifest는 관리자가 맞춘다.
