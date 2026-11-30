# luil 설명서 인계 문서

2026-11-30, 사용자의 로컬 기계(macOS arm64)에서 한 작업까지 적었다. 앞선 클라우드 세션의 인계 문서는 `git log -- docs/manual/HANDOFF.md`로 본다(`212fa9b`).

## 0. 먼저 읽을 것

- **사용자에게는 언제나 한국어로 답한다.**
- **push하지 않는다. PR도 만들지 않고 제안하지도 않는다.** 사용자의 전역 지침이다. 로컬 커밋까지가 작업의 끝이다.
- 작업 가지는 `manual`이다(2026-12-01 사용자의 말 "manual로 바꿔"로 `claude/inspiring-heisenberg-i62hv9`에서 이름을 바꿨다. 사용자가 `manual`을 push했고 원격의 옛 이름 가지는 지웠다). 로컬에서는 worktree `.claude/worktrees/manual`에 꺼내 쓴다. 사용자의 주 체크아웃(`main`)은 건드리지 않는다.
- 글과 구조의 규칙은 `tools/AUTHORING.md`가 정본이다. 이 문서는 상태와 남은 일을 적는다.
- 시제품(앱 껍데기, 카탈로그, 상세 두 쪽)을 사용자에게 보였고 "네, 진행"이라는 답을 받았다. 그래서 카드 84장의 상세를 모두 썼다. 이어서 조리법을 가이드 160쪽으로 떼고 가족 문서 16개를 없앴다(이것도 "네, 진행"). 그 뒤 발견 목록을 다른 세션이 `main`에서 고쳤고, 설명서를 고쳐진 `main`에 맞췄다. 남은 일은 §4에 있다.
- 쓰다가 찾은 라이브러리 쪽 문제는 `docs/manual/FINDINGS.md`에 있다. 고친 것, 사용자가 정할 것(21건), 확인하지 못한 것으로 나눠 적었다.

## 1. 사용자의 말 (원문 그대로, 시간 순서)

1. 처음 요청(요약): luil 안내서를 만들어 달라. 처음에는 "대학 강의처럼"이라고 했다.
2. "대학 강의처럼이라고 했지만, 실제로는 라이브러리 반응형 설명서를 원하던 거야. 강의보다는 문서(document)에 더욱 초점을 맞춰 다듬어줘. 그리고 세부 내용들도 전부 잣0히 작성해줘. 예를 들어 트리 뷰를 어떻게 만드는지, 개념은 어떨게 되는지 같은 특정 기능들에 대한 세세한 물음이 가능하도록 잘 다듬어줘."
3. "다른 세션에서 이번에 확인한 버그들을 고쳐줘." 설명서를 쓰다가 찾은 라이브러리 버그를 다른 세션이 고쳤다.
4. "원격에 올리지는 마. 네 커밋 명의가 원격과 다르기 때문에 올리지 않는 게 맞아."
5. "main에 병합했어, 설명서 갱신해"
6. "뭔 소리야? 제발 한국어로 답변 좀 해."
7. "기술 가이드 문서가 아직 좀 불만인데... 유사한 다른 것들이 있는지 조사해줘."
8. "문서 작성의 전체적인 곤조는 `토스 테크니컬 라이팅 가이드`를 참고하면 좋겠어. 개별 UI에 대한 가이드는 Flutter처럼 카드에 미리보기 및 세부 내용으로 들어가는 형태가 좋겠고. 웹 UI라기보다는 앱 UI에 가까운 UX가 좋아보여."
9. (로컬 세션) "luil 기술 가이드 자료를 원격에서 작업하다가 로컬 머신에서 이어서 작업하려고 해. 다음을 읽고 잘 이어서 해 줘. 지금 브랜치를 건들진 말고 worktree 하나 잘 따서 진행해. 필요하다면 서브 에이전트를 적극적으로 써."
10. (로컬 세션, 선택지로 답함) 문체는 **해라체 유지**, 용어는 **업계 표기**(버튼·폰트·드래그·포커스), 카드 단위는 **부르는 이름 단위**, 미리보기는 **luil 실제 렌더링 실험부터**.
11. (시제품을 본 뒤 "이 방향으로 나머지 카드의 상세 문서를 써 나갈까요?"에) "네, 진행"
12. (상세를 다 쓴 뒤 "조리법을 가이드 문서로 떼고 가족 문서를 없애는 일을 이어서 할까요?"에) "네, 진행"
13. (에이전트 일곱이 사용 한도에 걸려 멈춘 뒤) "한도가 초기화되었어. 중단되었던 부분부터 이어서 진행해 줘."
14. ("새 구조의 설명서를 아티팩트에 어떻게 올릴까요?"에) "기존 주소에 덮기"
15. "하위 에이전트는 일 끝났으면 종료시켜."
16. "@docs/manual/FINDINGS.md 파일을 main 저장소에서 작업 진행해. main이 마무리되면 너도 고치는 게 맞을 것 같아. 새 세션으로 작업시키고, 해당 세션은 opus 5.5 high로 작업시켜."

## 2. 지금 상태

### 2.1 저장소와 가지

- 기준 커밋은 `DOCS.commit = 13f3b0c`(2026-12-01)다. 발췌 줄 번호와 GitHub 링크가 이 커밋을 가리킨다.
- `13f3b0c`는 사용자가 GitHub `main`에 올렸다(2026-12-01 `git ls-remote`로 확인, 해시 그대로). 설명서의 "원문 보기" 링크가 열린다.
- 이 가지는 `main`(`13f3b0c`)을 합쳤다. 가지가 `main` 위에 더한 것은 `docs/manual/` 아래뿐이다.
- 미리보기 도구가 빌려 쓰는 Skia와 nlohmann_json은 주 체크아웃(`/Users/lusain/work/luil`)의 `third_party/`에 있다.

### 2.2 이번에 한 일

- **기준선:** 이 맥에서 점검 다섯 가지가 모두 통과했다. 리눅스 컨테이너 때와 다른 결과는 없었다.
- **앱 껍데기:** `assets/manual.js`와 `manual.css`가 모든 문서에 내비게이션 레일(960px 미만은 아래 탭 바), 앱 바와 "뒤로", 검색 팔레트(`/`, Ctrl+K), 목록 창(1200px 미만은 시트)을 세운다. 여러 HTML을 그대로 둔 MPA다. 문서 사이 전환은 문서 간 View Transitions로 하고, 지원하지 않는 브라우저는 그냥 넘어간다.
- **목록 화면:** `components.html`(카탈로그), `guides.html`(가이드 목록), `concepts.html`, `app.html`. 뒤의 둘은 손으로 쓴 목록이다. 레일은 홈·컴포넌트·가이드·개념·플랫폼·API 여섯 자리다.
- **카탈로그:** `tools/catalog.json`이 정본이고 카드는 84장이다. `tools/gen_catalog.py`가 `assets/catalog.js`를 만든다. 분류는 14개다.
- **미리보기:** `tools/preview/`의 실행 파일이 luil의 실제 그리기로 카드 76장(PNG 154장, 3.6 MB)을 뽑았다. 창과 GPU를 쓰지 않는다. 8장(shortcut, popup, file-dialog, system-notification, window, tray-icon, taskbar, global-hotkey)은 OS가 그리거나 그림이 없는 규약이라 뺐다.
- **컴포넌트 상세:** 카드 84장 모두에 상세가 있다. 파일은 83개다(`c-<id>.html`. 아이콘 버튼은 `c-button.html#usage-icon`). 새 틀(AUTHORING §2.3)로 썼고 탭마다 주소가 있다. 실습은 상세의 개요 탭에 실었다(옛 가족 문서의 실습 자산을 그대로 쓴다).
  - 한 묶음(카드 2~4장)에 에이전트 하나를 붙여 26묶음으로 나눠 썼다. 묶음 지침은 `build/manual-work/DETAIL_BRIEF.md`에 있다(git이 무시하는 폴더다. 다시 쓸 일이 있으면 AUTHORING §2.3을 본다).
  - 상세를 쓰며 가족 문서와 코드를 대조했다. 라이브러리 쪽에서 볼 것은 `FINDINGS.md`에 있다.
- **가이드:** 가족 문서 16개의 "만들기" 절(`build-…`) 164자리를 가이드 160쪽(`g-<묶음>-<이름>.html`)으로 옮겼다. 틀은 AUTHORING §2.4(만들 것, 준비할 것, 단계, 결과 확인, 다음에 볼 것)다. 정본 목록은 `tools/guides.json`이고 `gen_catalog.py`가 `assets/catalog.js`와 `manual.js`의 차례에 싣는다.
  - 24묶음으로 나눠 에이전트가 썼다. 원재료(가족 문서의 절)를 코드와 다시 대조했고, 달랐던 곳은 코드대로 썼다. 어느 가이드도 예제 앱을 실제로 돌려 보지는 않았다. 가이드마다 "결과 확인"에 무엇을 코드와 테스트로만 확인했는지 적혀 있다.
  - 절 머리뿐이던 `containers.html#build-stack`·`#build-forms`·`#build-screens`·`#build-dock` 넷은 가이드가 되지 않고 그 아래 h3들이 가이드가 됐다.
- **가족 문서 없애기:** 없애기 전에 가족 문서 16개의 조리법 밖 내용(개요·개념·실습·설정·이벤트·키보드·플랫폼·함정·질문)을 항목 단위로 상세와 대조했다(에이전트 18). 대부분 이미 상세에 있었고, 빠진 것(문서마다 3~17건)은 코드에서 다시 확인해 상세에 채웠다. 그 뒤 다른 문서의 링크 468개를 가이드와 상세의 탭으로 옮기고 16개를 지웠다.
  - 상세의 "관련" 탭에 있던 조리법 목록은 자동 목록(`<!-- auto:guides -->`)으로 바꿨다. `gen_pages.py`가 `guides.json`의 `cards`로 채운다.
  - `manifest.json`의 헤더 배정과 기능 지도(`assets/atlas.js`)의 문서 id도 상세(`c-<id>`)로 옮겼다. `catalog.json` 카드의 `page`·`anchor`는 가족 문서를 가리키던 74장에서 뗐다.
  - 앱·플랫폼 문서 다섯(`window`, `services`, `theming`, `accessibility`, `i18n`)과 개념 문서는 그대로다. 이 문서들은 아직 "만들기" 절을 안에 품고 있다.
- **용어:** 설명서 전체를 AUTHORING §5.3의 표로 옮겼다. `tools/check_terms.py`가 기계로 가를 수 있는 옛말이 0곳임을 확인한다. 문맥을 봐야 하는 낱말은 묶음별로 사람이(에이전트가) 읽고 옮겼다.
- **main의 고침에 맞추기(2026-11-30~12-01):** 발견 목록 86항목을 다른 세션이 `main`에서 고쳤다(`103a58d..c7fce9d`). 그 `main`을 합치고 설명서를 맞췄다. 맞추다가 새로 보인 여섯 건도 같은 세션이 고쳤고(`c7fce9d..13f3b0c`), 그것까지 들였다.
  - 기계로 옮긴 것: 발췌 줄 범위(`remap_excerpts.py`), 글 속 "파일:줄" 참조 156곳(`remap_prose.py`), API 색인(기호 5,583개), 검색 색인, 저장소 수치. 미리보기 그림은 다시 뽑았고 달라진 것이 없었다.
  - 손으로 고친 것: 바뀐 줄과 겹친 발췌 108곳의 둘레 글, "주석은 X라고 적지만 코드는 Y다" 같은 서술, 바뀐 동작과 고쳐진 예제를 따라가는 글. 후보 문서 203개를 에이전트 여덟이 나눠 보고 101개를 고쳤다.
  - 파일 이름 없이 적은 줄 번호(":1480-1482", "522행")는 도구가 옮기지 못한다. 에이전트가 맡은 문서에서 고쳤고, 남은 세 곳은 관리자가 따로 훑어 고쳤다.
- **작성 규칙:** `tools/AUTHORING.md`에 문서 유형(§2.2), 상세의 틀(§2.3), 가이드의 틀(§2.4), 카탈로그와 미리보기(§4.1), 글의 구조·문장·용어(§5)를 적었다.

### 2.3 점검 결과 (2026-12-01, macOS, 기준 `13f3b0c`)

| 점검 | 결과 |
|---|---|
| `fill_excerpts.py --check` | 바뀔 것 없음 |
| `check_ids.py` | 문서 266개, 문제 0 |
| `check_samples.py` | 손 예제 247개 모두 컴파일 (Apple clang의 `g++`, `-fsyntax-only`) |
| `check_coverage.py --strict` | 헤더 149개 모두 배정 |
| `check_terms.py` | 문서 267개, 옛말 0곳 |
| `gen_catalog.py --check` | 카드 84장, 상세 84장, 가이드 160개, 문제 0, 생성물이 정본과 같음 |
| `check_site.mjs` | 267쪽 × 4가지 = 1,068건 모두 ok, 내부 링크 26,402개 중 깨진 것 0 |

`check_site.mjs`는 highlight.js를 받지 못하는 상태(CDN 없이)로 돌렸다. 전체를 도는 데 30분쯤 걸린다.

### 2.4 아티팩트

- https://claude.ai/artifact/BFPma9o77TFAwHJh5bTZyc 에 가이드 구조를 덮어 올렸다(2026-11-30, 9판). 사용자가 "기존 주소에 덮기"를 골랐다. 비공개이고 공유는 사용자가 정한다.
- **올라가 있는 9판은 `103a58d` 기준이다.** `13f3b0c`에 맞춘 뒤의 설명서는 아직 올리지 않았다. `main`이 GitHub에 올라갔으므로 이제 다시 올릴 수 있다(사용자에게 묻는다).
- 올리는 법: `make_publish.py`가 `index.html`과 `publish_files_1.json`·`publish_files_2.json`(한 번에 255개까지라 나눈다)을 낸다. 첫 묶음을 홈과 함께 올리고, 둘째 묶음은 같은 주소에 files만 더해 올린다. 문서를 지웠으면 그 경로를 `null`로 넘겨 지운다. 다른 대화에서 올릴 때는 먼저 그 아티팩트를 읽어야 한다.
- 파일이 많아 자동 미리보기 그림은 생기지 않는다. 필요하면 Share 메뉴에서 정한다.

### 2.5 홈페이지 임베드

- 사용자의 말: "작업이 마무리되면 홈페이지에 luil 설명서를 임배드 해 줘." (2026-12-01)
- Lusain 홈페이지(`homepage-post` 스킬)에 글 `luil-manual`을 **초안**으로 올렸다(프로젝트 `luil`, 공개 범위 "링크가 있는 사람"). 발행은 사용자가 검토 화면에서 한다. 글 원본은 `~/.lusain-homepage/posts/2026/2026-12-01-luil-manual/`(저장소 밖)이다.
- 홈페이지의 임베드는 `sandbox="allow-scripts"` iframe이고, 글 하나에 파일 200개·요청 40MB까지이며, 다른 사이트의 파일(CDN·웹 폰트)을 막는다. 설명서는 파일이 473개라 `tools/make_embed.py`가 묶는다: 문서 267개를 `p/NN.js` 32개에, 미리보기 154장을 data URI로 `p/pvN.js` 8개에 담고, `index.html` 껍데기가 history.state의 문서 id로 그 HTML을 `document.write`한다. 결과는 파일 94개, 25.8MB다.
- 구문 강조는 `--hljs`로 준 highlight.js 묶음을 함께 싣는다. 이번에는 `~/work/cyella/assets/diff-viewer/vendor/highlight.min.js`(11.11.1, cpp·cmake·powershell 포함)를 썼다. Google Fonts는 빼서 대체 폰트로 보인다. kotlin 예제 하나는 강조 없이 보인다.
- 다시 올리는 법: `python3 docs/manual/tools/make_embed.py ~/.lusain-homepage/posts/2026/2026-12-01-luil-manual/manual --hljs <highlight.min.js>` 다음 `node <homepage-post>/scripts/homepage-post.mjs post <그 글의 index.md> --json`. 같은 slug라 같은 글을 고친다.
- 확인한 것: 로컬 정적 서버에서(최상위 창, sandbox 아님) 홈·카탈로그·상세가 그려지고, 링크 이동, `#자리`(탭 선택과 스크롤), 뒤로·앞으로, 주소의 쿼리 유지, 미리보기, 구문 강조가 된다. **확인하지 못한 것:** 출처 없는 sandbox에서의 동작(localStorage 대체물, pushState·reload). 앱의 브라우저 창이 sandbox 문서를 열지 않았고, 홈페이지 검토 화면은 로그인이 필요했다.
- 사용자가 초안을 보고 "임배드로는 한계가 있네"라고 했다. 그래서 GitHub Pages로 옮긴다(§2.6). 홈페이지 글은 초안으로 남아 있고, 어떻게 할지(지우기, Pages 링크 글로 바꾸기)는 사용자가 정한다.

### 2.6 GitHub Pages

- 사용자의 말: ("GitHub wiki 같은 걸로 올릴 수 있을까?"에 Wiki는 스크립트가 빠져 맞지 않고 Pages가 맞다고 답한 뒤) "응, 만들어"
- 사용자의 말: "꼭 main이어야 해? 설명서 브랜치는 아예 따로 가고 싶은데" — 그래서 설명서 가지에서 올린다. `main`에 합치지 않는다.
- `.github/workflows/manual-pages.yml`이 설명서 가지(`manual`)에 `docs/manual/**`나 이 파일이 바뀌어 push되면 `docs/manual/`에서 `tools/`와 `*.md`를 뺀 471개(24MB)를 그대로 Pages에 올린다. 빌드는 없다. 주소는 https://yuldk.github.io/luil/ 이 된다.
- 사용자가 할 일: 이 가지를 push하고, Settings → Pages의 Source를 "GitHub Actions"로 두고, Settings → Environments → github-pages의 Deployment branches에 이 가지를 더한다(기본으로 기본 가지만 받는다). 손으로 돌리기(workflow_dispatch)는 기본 가지에 없는 워크플로라 단추가 생기지 않으므로 넣지 않았다.
- 가지 이름을 바꾸면 워크플로의 `branches`도 같이 고친다.
- 액션 판은 2026-12-01에 확인한 최신 메이저다(checkout v7, configure-pages v6, upload-pages-artifact v5, deploy-pages v5). 2026-12-01 사용자가 Pages를 켜고 첫 실행(run 46473136443)을 다시 돌려 배포에 성공했다(23초). https://yuldk.github.io/luil/ 에서 상세 문서의 #자리, 구문 강조, 미리보기, 웹 폰트가 모두 되는 것을 브라우저로 확인했다. `*.md`는 올라가지 않는다(404).

## 3. 도구

`tools/AUTHORING.md` §6에 쓰임이 있다. 이번에 더한 것만 적는다.

| 도구 | 하는 일 |
|---|---|
| `tools/gen_catalog.py` | `catalog.json`과 `guides.json` 검증(없는 헤더·문서·절·형식 이름·카드·파일)과 `assets/catalog.js` 생성. `manual.js`의 차례(`catalog:pages`, `guides:pages`)도 맞춘다. `--check`는 쓰지 않고 어긋남만 본다. |
| `tools/gen_pages.py` | "관련 헤더" 칸에 더해, 상세의 "관련" 탭에 그 카드를 쓰는 가이드 목록(`auto:guides`)을 채운다. |
| `tools/remap_prose.py` | 글로 적은 "파일:줄" 참조를 새 커밋으로 옮긴다. `remap_excerpts.py` 다음에 돌린다. |
| `tools/make_embed.py` | 설명서를 홈페이지 글의 목업 임베드로 넣을 묶음으로 만든다(§2.5). 원본은 건드리지 않는다. |
| `tools/check_terms.py` | 쓰지 않기로 한 옛말이 본문에 남았는지 본다. 발췌와 `<code>`는 보지 않는다. |
| `tools/preview/` | 미리보기 그림을 뽑는 C++ 실행 파일. 빌드와 실행은 그 폴더의 `README.md`에 있다. |

준비물(이 맥 기준): Python 3.10 이상, C++20 컴파일러, Node 18 이상과 playwright 1.63.0(저장소 밖에 깔고 `NODE_PATH`로 가리킨다), 미리보기 도구에는 CMake·Ninja·Skia mac-arm64 패키지가 더 든다.
`gen_api.py`는 이 맥에서 Homebrew의 `llvm@22`로 돌렸다. 파이썬 바인딩과 libclang이 그 안에 있고, 표준 헤더를 찾게 인자를 더 준다.

```
PYTHONPATH=/opt/homebrew/opt/llvm@22/lib/python3.15/site-packages python3 docs/manual/tools/gen_api.py \
  --libclang /opt/homebrew/opt/llvm@22/lib/libclang.dylib \
  --clang-arg=-isysroot --clang-arg=$(xcrun --show-sdk-path) \
  --clang-arg=-resource-dir --clang-arg=/opt/homebrew/opt/llvm@22/lib/clang/22
```

clang 18(리눅스)로 만들던 때와 견주면 기호 수는 같고, 선언 문자열에 `[[nodiscard]]`가 함께 실리는 것만 다르다(692곳). `subset_icons.py`(fonttools)는 돌리지 않았다. 아이콘 글리프가 바뀌지 않았다.

저장소의 스타일 검사(`pwsh -NoProfile -File scripts/check_source_style.ps1`)는 `.md`·`.json`·`.cpp`·`.h`·`CMakeLists.txt`의 작업 파일이 CRLF인지 본다.
맥에서 새로 쓴 파일은 LF라서 걸린다. 커밋 전에 CRLF로 바꾼다(저장소에는 정규화되어 들어가므로 내용은 같다). 이 맥에서는 `.gitattributes` 한 줄만 남는데, 이번 작업 전부터 그랬다.

기준 커밋을 옮기는 순서: main을 들이고, `remap_excerpts.py OLD NEW --apply` → `fill_excerpts.py` → `remap_prose.py OLD NEW --apply` → `DOCS.commit`·`commitShort`·`commitDate`와 홈의 표기 고치기 → `repo_stats.py NEW`로 본문 수치(홈, 개요, 테스트, 플랫폼 문서) 고치기 → `gen_api.py`(헤더가 바뀌었으면) → `gen_catalog.py` → `gen_pages.py` → `gen_search.py` → 미리보기 다시 뽑기 → 두 remap 도구가 "검토"로 보고한 발췌와 참조, 파일 이름 없이 적은 줄 번호, 낡은 서술을 손으로 고치기 → 점검 전부.

## 4. 남은 일

사용자가 정한다. 아래는 제안이다.

1. **가이드를 실제로 돌려 확인하기.** 가이드 160쪽의 "결과 확인"은 코드와 테스트를 읽어 쓴 것이다. 예제 앱(`examples/demo`, `widgets`, `mobile_demo`)을 띄워 따라 해 본 사람은 없다. Windows 데모가 주라서 이 맥에서는 돌리지 못했다.
2. **상세의 사용 예와 가이드의 겹침 줄이기.** 몇몇 상세의 "사용 예" 탭이 가이드와 거의 같은 코드를 싣는다(`c-zoom-view`, `c-scroll-view`, `c-splitter`, `c-sidebar`, `c-dock`, `c-pager`). 상세에는 가장 짧은 예만 남기고 긴 것은 가이드로 링크하면 한쪽만 고쳐지는 일이 줄어든다.
3. **앱·플랫폼 문서의 조리법도 가이드로 떼기.** `window`, `services`, `theming`, `accessibility`, `i18n`에는 아직 `build-…` 절이 있다. 같은 방식으로 뗄 수 있다. 개념 문서의 `build-…` 절도 마찬가지다.
4. **유형별 필수 요소 점검.** 가이드(학습)의 절 차례와 제목은 `gen_catalog.py`가 본다. 상세(참조)의 필수 탭(개요·사용 예·설정)이 있는지는 아직 기계로 보지 않는다. `gen_catalog.py`에 같은 식으로 더하면 된다.
   - 같이 손볼 것: 상세마다 `<style>`에 따로 둔 `.fix`(문제 해결의 `dl`), `.t-wide`(5열 표), `.loop`와 실습 스타일을 `manual.css`나 실습 자산으로 올린다. 같은 스타일이 여러 문서에 복사되어 있다.
   - `assets/pickers-lab.js`의 setup이 달력과 색 변환기를 묶어 둔다. `c-calendar.html`이 색 부분을 CSS로 숨겨 쓴다. 둘로 나누면 깔끔하다.
   - 미리보기 그림이 없는 카드 8장은 OS가 그리는 서비스다. 실제 화면을 찍어 넣을지는 사용자가 정한다.
   - 가이드의 "만들 것"에 결과 그림이 있는 쪽은 적다. 카드 미리보기와 결과가 같을 때만 그림을 넣었기 때문이다. 미리보기 도구로 가이드 결과를 뽑으면 채울 수 있다.
5. **실습 대조기.** 실습 모형(`*model.js`)을 원본 C++과 견주던 대조기는 클라우드 컨테이너와 함께 사라졌다. 미리보기 도구처럼 실제 빌드에 링크하는 대조 도구를 `tools/` 아래에 지으면 다시 견줄 수 있다. `tools/preview/CMakeLists.txt`가 저장소를 고치지 않고 `luil_core`에 링크하는 본보기다.

## 5. 사용자에게 알릴 것, 물을 것

### 5.1 물을 것

- `FINDINGS.md` §1의 21건을 어떻게 할지(선택지와 권하는 쪽이 적혀 있다).
- `main`을 GitHub에 올렸는지. 올렸으면 기준 커밋 해시를 확인하고 아티팩트를 다시 올린다.
- 용어표(AUTHORING §5.3)에서 뒤집을 줄이 있는가. 사용자가 고른 것은 "업계 표기"라는 원칙과 본보기 넷(버튼·폰트·드래그·포커스)이고, 리스트·테이블·레이아웃·텍스트·이미지·라이트/다크·그룹·레이어 같은 줄은 그 원칙을 넓혀 적용한 것이다.

### 5.2 판단해서 정한 것 (뒤집을 수 있다)

- 시트·핸들을 손에서 놓는 동작은 "드롭"이 아니라 "놓기"로 뒀다(`motion.html`, 시트 상세와 가이드). 드래그 앤 드롭의 놓기만 "드롭"이다.
- 버튼 이름은 "텍스트 버튼"(`text_button_element`)과 "스플릿 버튼"으로 통일했다. "글자 버튼", "분할 버튼"은 쓰지 않는다.
- 다른 가이드를 가리키는 링크 글자는 그 가이드의 제목으로 맞췄다(한 번 쓰는 스크립트로 290곳쯤). 문장 안에서 그 물건 자체를 말하는 링크(조사가 붙은 것)는 그대로 뒀다.
- 동사 "배치하다"는 "레이아웃한다"를 만들지 않고 풀어 썼다("레이아웃을 마친", "arrange를 부른다", "둔다").
- 값으로서의 빈 문자열은 "빈 문자열", 화면에 보이는 것은 "빈 텍스트"다.
- 라이브러리의 실제 기본 문구를 따옴표로 인용한 곳은 원문 그대로 뒀다: "밝게"·"어둡게"(`theme_picker`), "패널 묶음"(dock). 라이브러리 문구를 바꾸면 이 인용도 따라간다.
- 원문 발췌(luil 소스) 안의 옛말(단추, 초점 등)은 그대로다. 소스 주석이 그렇게 쓰기 때문이다.

### 5.3 쓰다가 찾은 것

`docs/manual/FINDINGS.md`에 있다. 86항목 가운데 고칠 수 있는 것은 `main`에서 고쳐졌고, 사용자가 정할 21건과 확인하지 못한 것이 남았다.

## 6. 일하면서 배운 것

- **여럿이 한 worktree에서 일할 때는 파일을 나눠 준다.** 많을 때는 에이전트 마흔둘이 같은 폴더에서 동시에 일했다. 묶음마다 파일을 정해 주고 공용 파일(`manual.js`, `manual.css`, `tools/`)은 관리자만 고쳤다. 남의 파일에서 고칠 것을 찾으면 직접 고치지 않고 담당에게 알렸다.
- **낱말 일괄 치환은 동음이의어를 조심한다.** "끌 수 없다"(끄다)가 "드래그할 수 없다"로 바뀐 곳이 열댓 군데 나왔다. 모두 되돌렸다. 일괄 치환 뒤에는 바뀐 줄을 원문과 맞대어 읽는다.
- **조사는 받침을 따른다.** 단추→버튼, 초점→포커스처럼 받침이 달라지면 은/는, 이/가, 을/를, 와/과, 로/으로가 함께 바뀐다. 한 번 쓰고 버린 변환 스크립트가 이것을 맡았다.
- **스크래치패드는 재부팅하면 사라진다.** playwright를 거기에 깔았다가 한 번 잃었다. 오래 둘 것은 저장소 안에 둔다.
- **파일 이름 규칙을 먼저 정하면 링크를 기계로 옮길 수 있다.** 가이드 파일을 `g-<가족>-<절 id에서 build-를 뗀 것>.html`로 정해 두어서, 아직 없는 가이드로도 서로 링크를 걸 수 있었고 옛 링크 400여 개가 규칙만으로 옮겨졌다. 규칙 밖의 자리(개요·함정 등)는 대조한 쪽이 "자리 지도"를 써서 넘겼다.
- **에이전트가 한도에 걸려 멈추면 새로 띄우지 않고 이어 보낸다.** 멈춘 에이전트에 메시지를 보내면 기록을 이어 받아 남은 것만 한다. 일곱이 그렇게 1~3분 만에 끝났다.
- **링크 글자를 제목으로 일괄 맞출 때는 조사가 붙은 링크를 뺀다.** "라디오 그룹을 쓴다"의 링크를 "라디오 그룹 만들기를 쓴다"로 바꾸면 뜻이 틀어진다.
- zsh는 변수를 낱말로 나누지 않는다. 파일 목록을 변수에 담아 `cat $F` 하면 한 덩어리로 넘어간다.

## 부록. 쪽 목록 (267쪽)

- **홈과 시작:** index, overview, start
- **목록 화면:** components(카탈로그), guides(가이드 목록), concepts, app
- **핵심 개념(11):** threads, messaging, ui-tree, layout, input, rendering, text, motion, undo, platforms, testing
- **컴포넌트 상세(83):** `c-<카드 id>.html`. 목록은 `tools/catalog.json`이 정본이다.
- **가이드(160):** `g-<묶음>-<이름>.html`. 목록은 `tools/guides.json`이 정본이다. 묶음은 containers(19), scrolling(12), buttons(13), choices(12), values(9), pickers(11), text-display(5), text-input(6), lists(11), table(13), tabs(8), menus(10), popups(9), dialogs(6), notifications(5), media(11)다.
- **앱과 플랫폼(5):** window, services, theming, accessibility, i18n
- **레퍼런스:** api
