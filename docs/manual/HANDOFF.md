# luil 설명서 인계 문서

2026-11-29, 클라우드 세션에서 다음 세션(사용자의 로컬 기계)으로 넘긴다.

## 0. 먼저 읽을 것

- **사용자에게는 언제나 한국어로 답한다.** 영어로 보고했더니 "뭔 소리야? 제발 한국어로 답변 좀 해."라는 답이 돌아왔다.
- 작업 가지는 `claude/inspiring-heisenberg-i62hv9`다. 원격에 올라가 있고, `main`(`103a58d`) 위에 문서 커밋만 쌓여 있다.
- 이 기계에서는 아무것도 고치기 전에 **§3.3의 점검을 한 번 돌려 기준선을 잡는다.** 지금까지 모든 점검은 리눅스 컨테이너에서만 돌았다.
- 사용자가 정한 새 방향은 §1에 원문 그대로 있다. 토스 테크니컬 라이팅 가이드, Flutter처럼 카드 미리보기에서 들어가는 컴포넌트 안내, 웹보다 앱에 가까운 UX다.
- §4는 **제안이고 아직 승인받지 않았다.** 사용자가 정해야 할 것은 §5에 모았다. 시제품을 만들기 전에 먼저 묻는다.
- 결정이 나오기 전까지는 §1의 방향이 `tools/AUTHORING.md`의 §2.2(조각 차례)와 §5(글)보다 앞선다. AUTHORING의 §1(정확성 규칙)과 §6(점검)은 그대로 지킨다.

## 1. 사용자의 말 (원문 그대로)

시간 순서다. 오타도 원문대로 둔다.

1. 처음 요청(요약): luil 안내서를 만들어 달라. 처음에는 "대학 강의처럼"이라고 했다.
2. "대학 강의처럼이라고 했지만, 실제로는 라이브러리 반응형 설명서를 원하던 거야. 강의보다는 문서(document)에 더욱 초점을 맞춰 다듬어줘. 그리고 세부 내용들도 전부 잣0히 작성해줘. 예를 들어 트리 뷰를 어떻게 만드는지, 개념은 어떨게 되는지 같은 특정 기능들에 대한 세세한 물음이 가능하도록 잘 다듬어줘."
3. "다른 세션에서 이번에 확인한 버그들을 고쳐줘." 설명서를 쓰다가 찾은 라이브러리 버그를 다른 세션이 고쳤다.
4. 사용자가 그 수정 세션에 직접 한 말: "원격에 올리지는 마. 네 커밋 명의가 원격과 다르기 때문에 올리지 않는 게 맞아." 이 세션 밖에서 한 말이라 정확한 시점은 모른다.
5. "로컬에 작업 완료됐던데 갱신해."
6. 이 세션이 수정을 어떻게 들일지 물었을 때 사용자는 "main에 넣은 뒤 맞춤"을 골랐다. 수정을 main에 넣은 뒤 설명서를 맞춘다는 뜻이다.
7. "main에 병합했어, 설명서 갱신해"
8. "뭔 소리야? 제발 한국어로 답변 좀 해."
9. "기술 가이드 문서가 아직 좀 불만인데... 유사한 다른 것들이 있는지 조사해줘."
10. **지금의 방향:** "문서 작성의 전체적인 곤조는 `토스 테크니컬 라이팅 가이드`를 참고하면 좋겠어. 개별 UI에 대한 가이드는 Flutter처럼 카드에 미리보기 및 세부 내용으로 들어가는 형태가 좋겠고. 웹 UI라기보다는 앱 UI에 가까운 UX가 좋아보여. 다음 턴 부터는 로컬 머신을 할당해줄게. 이 세션에서 다음 세션으로 넘길 문서 작성해 줘."

## 2. 지금 상태 (확인한 사실)

꼬리표의 뜻은 이렇다. **[오늘]** 2026-11-29에 이 컨테이너(리눅스)에서 돌려 확인했다. **[이전]** 앞선 작업 중에 돌렸다. **[미실행]** Windows·macOS·기기에서는 한 번도 돌리지 않았다.

### 2.1 저장소와 가지

- 가지 `claude/inspiring-heisenberg-i62hv9`의 최근 커밋은 아래와 같다. 그 위에 이 문서와 도구를 넣은 커밋이 더 있다(`git log`로 본다). [오늘]
  - `bdff5e0` 버그 수정 반영에서 빠진 곳과 날짜·수치를 바로잡는다
  - `eef01fa` 설명서를 main에 들어간 버그 수정에 맞춘다
  - `6609317` 설명서의 기준 커밋을 버그 수정이 들어간 main(`103a58d`)으로 옮긴다
  - `4c12e04` origin/main을 이 가지에 들인 merge 커밋
- `origin/main`은 `103a58d`(2026-11-29)다. 가지는 main보다 앞서 있고 뒤처진 커밋은 없다. [오늘]
- 가지가 바꾼 것은 `docs/manual/` 아래뿐이다. `include/`와 `src/`는 `103a58d`와 같다. [오늘]
- PR은 만들지 않았다. 사용자가 PR을 요청한 적도 없다.

### 2.2 설명서

- 위치는 `docs/manual/`이다. HTML 36쪽이 다섯 묶음으로 나뉜다. 목록은 부록 B에 있다.
- 공용 파일은 세 가지다.
  - `assets/manual.js`: 차례(`DOCS`), 검색, 코드 상자, 코드 읽기, 실습 틀을 맡는다.
  - `assets/manual.css`: 색 토큰과 밝게·어둡게 테마를 담고, Codicon 부분 집합 59글리프를 woff2로 품는다.
  - `assets/*-lab.js`(19개)와 `assets/*model.js`(16개): 실습과, 실습이 옮겨 온 C++ 함수다.
- 기준 커밋은 `DOCS.commit = 103a58d`, `commitDate = 2026-11-29`다. 발췌 줄 번호와 GitHub 링크가 모두 이 커밋을 가리킨다.
- API 색인(`assets/api-index.js`)은 공개 헤더 149개와 기호 5,582개를 담는다. 안에 적힌 `commit`(`4c12e04`)은 생성 당시 HEAD를 적은 정보일 뿐 화면에는 나오지 않는다. 화면은 `DOCS.commit`을 쓴다. [오늘]
- 쪽의 짜임은 `tools/AUTHORING.md` §2.2를 따른다. 컴포넌트 쪽의 차례는 개요 → 개념 → 만들기 → 설정 레퍼런스 → 사건과 메시지 → 키보드와 접근성 → 플랫폼 차이 → 함정 → 자주 묻는 질문이다. 핵심 개념 쪽 11곳과 개요(`overview.html`)에는 "사례로 확인하기" 절이 있다.
- 글은 지금 전부 해라체("~다")다. AUTHORING §5가 그렇게 정했다. §5에서 다시 정할 대상이다.

### 2.3 점검 결과 [오늘]

| 점검 | 결과 |
|---|---|
| `fill_excerpts.py --check` | 바뀔 것 없음 (발췌 = 원문) |
| `check_ids.py` | 문제 0 |
| `check_samples.py` | 손 예제 73개 모두 컴파일 (g++, `-fsyntax-only`) |
| `check_coverage.py --strict` | 헤더 149개 모두 배정 |
| `check_site.mjs` | 36쪽 × 4가지(1440·390, 밝게·어둡게) = 144건 모두 ok, 내부 링크 6,245개 중 깨진 것 0 |

`check_site.mjs`는 highlight.js를 내려받아 둔 판으로 한 번, CDN 없이 한 번 돌렸고 둘 다 통과했다.

### 2.4 아티팩트

- 주소는 https://claude.ai/artifact/BFPma9o77TFAwHJh5bTZyc 이고, 7판이며 비공개다. 이 문서를 쓰는 동안에는 다시 올리지 않았다.
- 크기는 홈 23,434 B에 파일 84개를 더해 11.30 MB다. 한도는 쪽과 글 파일 하나에 16 MB, 한 번에 올리는 파일 255개와 64 MB, 한 판 전체에 파일 511개와 256 MB다.
- **미리보기 그림을 더하면 파일 수가 먼저 한도에 닿는다.** 컴포넌트 57개 × 밝게·어둡게면 그림만 114개다. 크게 늘리면 여러 번에 나눠 올리거나, 아티팩트의 자산 저장소(assets 기능)를 쓴다.
- 올리는 절차는 §3.5에 있다.

### 2.5 실습과 C++ 대조 이력

- 실습 모형(`*model.js`)은 원본 C++ 함수를 옮긴 것이다. 그때마다 원본 소스를 컴파일한 "대조기"에 무작위 입력을 넣어 출력이 같은지 견줬다. 각 파일의 머리 주석에 무엇을 몇 건 견줬는지 적혀 있다.
- `103a58d`로 옮긴 뒤 다시 견준 것은 메시지 상자(약 2만 건), 탭(약 300만 줄), 글 블록(약 4만 건)이다. 토스트 만료는 코드를 읽어서만 옮겼다. 나머지 실습은 그 전 커밋에서 견준 결과다. [이전]
- **대조기는 저장소에 없고 이 컨테이너와 함께 사라진다.** 스키아(Skia) 없이 돌리려고 스텁 헤더로 짠 임시 코드라 남기지 않았다. 다시 견주려면 로컬의 실제 빌드에 링크하는 대조 도구를 새로 짓는 편이 낫다. 그 전까지 "대조했다"는 기록은 그 커밋 기준의 이력이다.

### 2.6 라이브러리에서 아직 정하지 않은 동작

설명서는 지금 동작을 그대로 적었다. 고칠지는 사용자가 정한다.

- 흐려지는 중인 토스트도 본문이 누름을 받는다.
- 토스트가 흐려지는 움직임은 "움직임 줄이기"를 보지 않는다.
- 라이브러리는 탭 닫기 키를 묶어 두지 않는다. 앱이 묶는다.

이미 정해진 동작이라 다시 묻지 않는 것도 있다. 파괴(destructive) 단추만 있는 메시지 상자에는 첫 초점이 서지 않는다. 뜨자마자 친 Enter가 되돌릴 수 없는 일을 하지 않게 하려는 것으로, 버그 수정과 함께 main에 들어갔다(`include/luil/ui/message_box.h` 38행, `src/ui/message_box_element.cpp` 188행).

## 3. 일하는 규칙과 절차

### 3.1 오래 가는 규칙 (사용자에게서)

- 답은 한국어로 한다.
- 설명서는 강의가 아니라 **찾아보는 문서**다. "트리 뷰는 어떻게 만드나" 같은 구체적인 물음에 답할 수 있어야 한다(§1의 2).
- 라이브러리 코드는 고치지 않는다. 버그를 찾으면 사용자에게 알린다. 지난번에는 사용자가 다른 세션에 수정을 맡겼다.

### 3.2 그 세션에 주어졌던 규칙 (맥락과 함께)

- **가지:** 이 클라우드 세션은 `claude/inspiring-heisenberg-i62hv9`에서만 일하라는 지시를 받았다. 로컬에서도 같은 가지를 쓸지 새 가지를 낼지는 사용자에게 묻는다.
- **PR:** 클라우드 세션의 규칙은 요청이 있을 때만 PR을 만드는 것이었다. 로컬에서도 먼저 만들지 않는다.
- **커밋 명의:** §1의 4는 클라우드 세션의 git 명의가 사용자와 달라서 나온 말이다. 로컬에서는 올리기 전에 `git config user.name`과 `user.email`을 확인한다. 애매하면 묻는다.
- **커밋 메시지:** 한국어로, `docs: …` 꼴로 쓴다. 끝에는 그 세션의 시스템이 알려 주는 귀속(attribution) 줄을 붙인다. 이 세션의 세션 주소를 베끼지 않는다.
- **개인 정보:** 사용자의 이메일 같은 개인 정보는 파일에도, 바깥 요청에도 넣지 않는다. 커밋·문서·아티팩트에 모델 이름을 적지 않는다.

### 3.3 기준선 점검 (로컬에서 가장 먼저)

먼저 가지를 받는다.

```bash
git fetch origin claude/inspiring-heisenberg-i62hv9
```

```bash
git switch claude/inspiring-heisenberg-i62hv9
```

그다음 저장소 뿌리에서 차례로 돌린다. 도구 하나하나의 설명은 `tools/AUTHORING.md` §6에 있다. Windows에서는 `python3` 대신 `python`이나 `py`일 수 있다.

```bash
python3 docs/manual/tools/fill_excerpts.py --check
```

```bash
python3 docs/manual/tools/check_ids.py
```

```bash
python3 docs/manual/tools/check_samples.py
```

```bash
python3 docs/manual/tools/check_coverage.py --strict
```

```bash
node docs/manual/tools/check_site.mjs
```

돌린 뒤 `git status`가 깨끗한지 본다. 무엇이 바뀌었으면 줄 끝 문제부터 의심한다(§3.6).

준비물은 다음과 같다. 이 컨테이너에는 미리 깔려 있었다.

| 도구 | 필요한 것 |
|---|---|
| 모든 `.py` | Python 3.10 이상 |
| `check_samples.py` | C++20 컴파일러. 기본은 `g++`이고, Windows에서는 `--cxx clang++`를 준다. MSVC `cl`은 `-fsyntax-only`를 받지 않는다. |
| `gen_api.py` | `pip install "clang==18.1.8"`와 libclang 18 공유 라이브러리. 기본 경로는 리눅스용이라 `--libclang <경로>`를 준다. Windows는 LLVM의 `libclang.dll`, macOS는 Homebrew llvm@18의 `libclang.dylib`다. |
| `subset_icons.py` | `pip install fonttools brotli` |
| `check_page.mjs`, `check_site.mjs` | Node 18 이상과 `playwright`, Chromium. 이 컨테이너는 playwright 1.63.0이었다. 저장소 밖 폴더에 설치했다면 `NODE_PATH`로 그 `node_modules`를 가리킨다. |

### 3.4 기준 커밋 옮기기 (main이 움직였을 때)

**발췌는 작업 트리의 원문에서 채운다.** 그래서 작업 트리의 `include/`·`src/`가 `DOCS.commit`과 같아야 한다.

1. main을 가지에 들인다(merge). 충돌은 `docs/manual/` 밖에서는 나지 않아야 한다.
2. `python3 docs/manual/tools/remap_excerpts.py 103a58d <새 커밋>`를 돌려 옮길 범위와 "검토할 것"을 본다. 확인한 뒤 `--apply`를 붙인다. 겹치는 범위는 끝점만 붙여 두므로 사람이 내용을 보고 고른다.
3. `fill_excerpts.py`로 발췌를 채운다. 그다음 `gen_api.py`(헤더가 바뀌었으면), `gen_pages.py`, `gen_search.py`를 돌린다.
4. `assets/manual.js`의 `DOCS.commit`, `commitShort`, `commitDate`를 새 커밋으로 바꾼다.
5. 본문의 "파일:줄"이나 "N행" 같은 손으로 쓴 줄 언급은 도구가 옮기지 않는다. 바뀐 파일 이름으로 찾아서 고친다.
6. 수치(소스 줄 수 등)는 `python3 docs/manual/tools/repo_stats.py <새 커밋>`로 다시 센다.
7. 실습이 옮긴 함수가 바뀌었으면 실습을 고친다. 대조기는 §2.5대로 새로 지어야 한다.
8. §3.3의 점검을 모두 돌린다.

### 3.5 아티팩트 올리기

1. 출력 폴더를 하나 정해 돌린다: `python3 docs/manual/tools/make_publish.py <출력 폴더>`. 그 폴더에 껍데기를 벗긴 `index.html`과 `publish_files.json`(나머지 쪽과 자산의 files 지도)이 생긴다.
2. 아티팩트 도구로 기존 주소를 먼저 `read`한다. 그다음 `url`을 주고 `file_path`에 `<출력 폴더>/index.html`, `files`에 `publish_files.json`의 내용을 넣어 올린다. 이렇게 하면 같은 주소의 8판이 된다.
3. 도구의 `files` 원본은 작업 폴더나 스크래치패드 안에 있어야 한다. 저장소 뿌리에서 일하면 맞는다.
4. 로컬 세션에 아티팩트 도구가 없으면 사용자에게 알린다.
5. 새 구조의 시제품을 기존 주소에 덮을지, 새 아티팩트로 따로 올릴지는 §5에서 묻는다.

### 3.6 Windows·macOS에서 조심할 것 [미실행]

- `.gitattributes`는 `*.h`, `*.cpp`, `*.md`, `*.json` 등을 `eol=crlf`로, 나머지를 `text=auto`로 둔다. 파이썬 도구는 읽을 때 줄 끝을 맞춰 읽으므로 발췌 줄 번호는 같아야 한다. 그래도 Windows에서 `write_text`는 CRLF로 쓴다. 첫 `fill_excerpts`/`gen_*` 실행 뒤 `git diff --stat`이 비어 있는지 꼭 본다.
- `gen_api.py`는 이제 `git rev-parse HEAD`로 커밋을 읽는다. 그래서 worktree에서도 돈다.
- `check_page.mjs`와 `check_site.mjs`는 `file://`로 쪽을 연다. 주소는 `pathToFileURL`로 지으므로 Windows 경로도 `file:///C:/…`가 되어야 한다. Windows에서 쪽이 열리지 않으면 여기부터 본다.
- 구조를 바꿔 쪽이 `fetch`로 다른 파일을 읽게 되면, 로컬 HTTP 서버로 여는 방식으로 고쳐야 한다(§4.3).

## 4. 새 방향 — 제안 (승인 전)

§1의 10을 어떻게 옮길지 정리한 안이다. 사용자가 고른 것은 방향(토스 가이드, 카드 카탈로그, 앱 UX)까지다. 아래의 구체안은 아직 고르지 않았다.

### 4.1 글: 토스 테크니컬 라이팅 가이드

출처:
- https://technical-writing.dev (원본 https://github.com/toss/technical-writing, 2026-02-04의 `68ba335`에서 읽음)
- 라이선스는 **CC BY-NC-SA 4.0**(Copyright 2024 Viva Republica)이다. 앞서 "라이선스 없음"이라고 했던 것은 틀렸다. README에 적혀 있다.
  - 그래서 문장이나 검토 프롬프트를 그대로 옮기지 않는다. 옮기면 출처 표시, 비영리, 같은 조건 공유가 따라온다.
  - 원칙만 우리 말로 요약하고 링크를 건다.

가이드의 뼈대를 우리 말로 요약하면 이렇다.

- **문서 유형 정하기** (https://technical-writing.dev/type/)
  - 독자가 무엇을 하러 왔는지에 따라 네 유형으로 나누고, 유형마다 빠뜨리면 안 되는 요소를 둔다.
    - 학습: 목표, 준비할 것, 단계, 결과 확인
    - 문제 해결: 문제 상황, 준비할 것, 해결 방법, 확인 방법
    - 참조: 개요, 속성과 옵션, 시그니처, 반환 값, 사용 예
    - 설명: 개념, 생겨난 배경, 활용
  - 유형마다 점검표가 있다.
- **정보 구조 만들기** (https://technical-writing.dev/architecture/)
  - 한 쪽에서는 한 가지만 다룬다. 제목이 4단계(H4)까지 내려가면 나눌 신호다.
  - 독자가 얻는 것을 먼저 주고, 설치나 설정 같은 비용은 뒤로 미룬다.
  - 제목은 핵심 낱말을 담아 짧게(30자 안쪽) 쓰고 꼴을 맞춘다.
  - 개요를 빠뜨리지 않는다.
  - 같은 종류의 쪽은 같은 차례로 써서 예측할 수 있게 한다.
  - 맥락과 이유를 생략하지 않고 자세히 설명한다.
- **문장 다듬기** (https://technical-writing.dev/sentence/)
  - 문장의 주체를 분명히 하고, 도구가 아니라 사람이나 코드를 주어로 쓴다.
  - 필요한 정보만 남긴다.
  - 모호한 명사보다 동사와 숫자로 구체적으로 쓴다.
  - 번역투와 필요 없는 한자어를 피한다.
  - 같은 개념에는 같은 말을 쓴다. 외래어는 업계에서 훨씬 많이 쓰는 표기를 따른다. 토스는 구글 트렌드에서 5배 이상 많이 쓰이는지를 기준으로 든다.
- **문체:** 가이드 자신은 해요체와 합쇼체를 섞어 쓴다. 어미는 문서의 분위기에 맞춰 고르라고 한다(https://technical-writing.dev/overview.html).
- **검토 순서:** 유형 정하기 → 정보 구조 → 문장 다듬기의 3단계다. AI에게 맡기는 검토 프롬프트가 https://technical-writing.dev/tutorial/review-prompt.html 에 있다. 내용은 옮기지 말고 링크해서 쓴다.

지금 설명서에 맞추는 안:
- **컴포넌트 상세**는 참조 유형이다. 개요, 설정(속성과 옵션), 시그니처, 사용 예를 반드시 넣는다.
- **"트리 뷰 만들기" 같은 조리법**은 학습 유형이다. 목표, 준비, 단계, 결과 확인 순으로 쓴다. 지금은 컴포넌트 쪽 안의 "만들기" 절로 들어 있다.
- **자주 묻는 질문과 함정**은 문제 해결 유형의 짧은 꼴이다. 문제 상황 → 해결 → 확인으로 맞춘다.
- **핵심 개념 쪽**(스레드, 불변 tree 등)은 설명 유형이다. 개념, 배경, 활용 순으로 쓴다.
- 쪽마다 자기 유형을 정하고, 그 유형의 필수 요소를 점검 도구로 확인하게 만들 수 있다. `check_page.mjs`에 넣는 식이다.

### 4.2 컴포넌트 카탈로그 (Flutter식 카드)

Flutter의 위젯 카탈로그(https://docs.flutter.dev/ui/widgets)는 이렇게 생겼다.
- 분류 목록이 있다.
- 분류마다 카드가 격자로 놓인다. 카드에는 미리보기 그림, 이름, 한 줄 설명이 있다.
- 카드를 누르면 상세(API 문서)로 간다. 상세에는 실행할 수 있는 예제가 붙는다.

제안:
- **카탈로그 첫 화면 "컴포넌트":**
  - 분류 칩이나 탭을 둔다. 지금의 컴포넌트 쪽 묶음이 바탕이다. 배치, 스크롤, 단추와 명령, 선택, 값, 고르기, 글, 목록과 표, 탭과 메뉴, 팝업과 대화 상자, 알림, 미디어 정도다.
  - 그 아래에 카드 격자를 둔다. 카드에는 실제 미리보기(밝게·어둡게 테마를 따름), 이름, 한 줄 설명, 대표 형식 이름(`list_element` 등)을 넣는다.
- **상세 화면:**
  - 위에 큰 미리보기를 두고, 할 수 있으면 실습을 그 자리에 바로 띄운다.
  - 그 아래는 참조 유형의 필수 요소에 지금 쪽의 강점을 더해 이렇게 둔다.
    - 개요("이 컴포넌트가 맞나요?" — 비슷한 것과 고르는 기준. WinUI 문서의 형식이다)
    - 사용 예(완성된 코드)
    - 설정 표
    - 사건과 메시지
    - 키보드와 접근성
    - 플랫폼 차이
    - 문제 해결(함정과 자주 묻는 질문)
    - 관련 API, 관련 컴포넌트
  - 조리법("트리 뷰 만들기")은 상세 안에 길게 두지 않는다. 학습 유형의 따로 된 쪽으로 빼고 상세에서 링크한다.
- **카드의 단위는 정해야 한다(§5의 3).** 요소 헤더는 57개다(부록 A). 하지만 사용자가 찾는 "트리 뷰"는 `list_element`의 한 모드다. 그래서 카드는 헤더 단위보다 "사용자가 부르는 이름" 단위가 맞을 수 있다.
- 카드 목록은 기억으로 만들지 말고 `tools/manifest.json`과 `include/luil/ui/*_element.h`에서 뽑아서 시작한다. 부록 A의 명령을 쓴다.

### 4.3 앱 같은 UX

웹 문서처럼 긴 쪽을 위에서 아래로 읽는 대신, 앱처럼 화면을 오가는 짜임을 제안한다. 아래는 조사하지 않고 아는 범위에서 낸 안이다. Material 3의 list-detail 같은 표준 배치를 참고한다.

- **껍데기:**
  - 위에 앱 막대를 둔다. 제목, 검색, 테마 전환이 들어간다.
  - 넓은 화면에서는 왼쪽에 내비게이션 레일을 둔다. 홈, 컴포넌트, 가이드(학습), 개념, API의 4~5곳이다.
  - 좁은 화면에서는 아래 탭 막대로 바꾼다.
- **목록과 상세:** 넓은 화면에서는 카탈로그와 상세를 나란히 놓는다. 좁은 화면에서는 상세가 밀려 들어오고, "뒤로"로 돌아간다. 브라우저 뒤로 가기와 맞물려야 한다.
- **상세 안:** 긴 스크롤 대신 위쪽에 분할 탭을 둔다. 개요, 예제, 설정, 접근성, 문제 해결 같은 칸이다. 탭마다 주소(`#…`)가 있어 링크와 검색 결과가 바로 그 칸을 연다.
- **검색:** 앱의 검색처럼 전체 화면 시트나 명령 팔레트(Ctrl+K)로 띄운다. 지금의 검색 엔진(별칭, 어미 처리, 점수)은 그대로 쓴다.
- **눌림과 전환:** 카드에는 눌림 상태를 준다. 화면 전환은 짧게 하고, "움직임 줄이기"를 켜면 끈다. 키보드만으로도 모두 다룰 수 있어야 한다.
- **시각 언어:** luil 자신의 테마 토큰(팔레트, 모서리, 간격)을 써서 설명서가 luil로 만든 앱처럼 보이게 한다. `theming.html`과 `assets/thememodel.js`에 팔레트가 있다.
- **기술 선택(정해야 함):**
  - 한 HTML 안에서 해시 주소로 화면을 바꾸는 방식(SPA)이 있다. 이때 쪽 내용을 `fetch`로 읽으면 `file://` 점검이 깨진다. 그래서 `check_site.mjs`를 로컬 HTTP 서버로 열도록 고쳐야 한다.
  - 지금처럼 여러 HTML을 두고 껍데기만 앱처럼 꾸미는 방식(MPA)도 있다. 쪽 사이 전환에는 문서 간 View Transitions를 쓸 수 있다. 브라우저마다 지원이 달라서, 지원하지 않으면 그냥 넘어가게 한다. 지원 범위는 확인이 필요하다.
  - 아티팩트는 정적 파일 묶음이라 둘 다 가능하다.
- **순서:** 전부 바꾸기 전에 시제품을 만든다. 껍데기, 카탈로그 첫 화면, 상세 두 개(예: 단추, 목록과 트리 뷰)를 만들어 사용자에게 보인다.

### 4.4 미리보기 그림 — 가설과 첫 실험

카드의 미리보기는 luil이 실제로 그린 그림이면 가장 좋다. 그런데 헤더가 보여 주는 것만으로는 아직 가능하다고 단정할 수 없다.

확인한 사실(코드를 읽어서):
- `tests/raster_probe.h`의 `luil::testing::raster_frame(int width, int height, ui_color_palette palette, float scale = 2.0f)`는 창이나 GPU 없이 `ui_tree`를 `SkBitmap`에 그린다. `draw(tree, interaction_snapshot, now = {})`, `set_theme`, `set_metrics`, `set_reduce_motion`이 있다.
- **글꼴은 싣지 않는다.** `set_typeface`로 주지 않으면 글자가 없다. 시험들은 `make_block_typeface()`로 지은 네모 글꼴을 쓴다(`tests/raster_draw_tests.cpp` 2196행 근처). 진짜 UI 글꼴은 `src/host/font_registry.h`의 `luil::load_ui_typeface()`다. 내부 헤더다.
- 그림을 밖으로 꺼내는 함수가 없다. `pixel_at`(알파를 푼 ARGB)과 `count_color`뿐이다. 그래서 픽셀을 하나씩 읽어 RGBA로 옮겨야 한다. 그다음 `luil::make_rgba_image(w, h, pixels)`(`include/luil/ui/ui_image.h`)로 `ui_image`를 짓고, `luil::encode_png(const ui_image&, std::u8string& error)`(`include/luil/ui/image_encode.h`)로 PNG 바이트를 얻는다. `raster_frame`에 비트맵을 꺼내는 함수를 더하는 길도 있지만, 시험 도우미를 바꾸는 일이라 사용자에게 묻는다.
- 메뉴, 날짜 고르기, 색 고르기 팝업의 일부는 `src/host/`(`menu_popup.cpp`, `date_picker_popup.cpp`, `color_picker_popup.cpp`)에 있다. 그래서 `tree.draw`로 그려지지 않을 수 있다.
- 이 컨테이너에서는 스키아가 든 실제 빌드를 한 번도 하지 않았다. [미실행]

가설: `tests/`에 작은 실행 파일을 하나 더한다. `luil_core_tests`처럼 링크하고, 카드마다 요소 하나를 지어 밝게·어둡게 × 배율 2로 그린다. 결과를 PNG로 `docs/manual/assets/previews/<id>-<theme>.png`에 쓴다.

**첫 실험 (계속할지 가르는 기준):**
- 글자가 있는 단추 하나를 밝게·어둡게 두 장의 PNG로 뽑는다.
- 진짜 글꼴의 글자가 보이고, 테마 색이 맞고, 크기가 카드에 맞으면 계속한다. 하나라도 안 되면 대안으로 간다.

시작점이 될 코드:
- `tests/check_element_tests.cpp` 191-200행: `make_arranged_tree`와 `raster_frame`의 기본꼴이다.
- `tests/raster_draw_tests.cpp` 2196-2216행: `set_typeface`와 글 영역을 그리는 예다.
- `tests/image_encode_tests.cpp`: `encode_png`를 쓰는 예다.
- 빌드 프리셋은 Windows가 `vs2022-tests`/`vs2026-tests`, macOS가 `macos-arm64`, `macos-arm64-core`다. 리눅스 프리셋은 없다.

대안:
1. 이미 있는 JS 실습을 카드와 상세의 미리보기로 쓴다. 컴포넌트 쪽 16개 중 15개에 있고(메뉴 쪽에는 없다), 테마를 따른다. 다만 luil의 실제 그림이 아니라 재현이다.
2. `examples/widgets`나 `examples/demo`를 띄우고 화면을 찍는다. 손으로 찍거나 대본으로 찍는다.
3. 손으로 그린 SVG를 쓴다.

크기: PNG는 아티팩트 한도에 들어간다(§2.4). 무손실 WebP(`encode_webp_lossless`)가 대개 더 작다. 그림 하나를 수십 KB 안으로 맞춘다.

## 5. 사용자에게 물을 것

시제품 전에 묻는다. 견본 문장이나 그림을 함께 보여 주면 빨리 정해진다.

1. **문체:** 지금 해라체("~한다")를 무엇으로 바꿀지. 토스 가이드는 어미를 문서 분위기에 맞춰 고르라고 하고, 토스 문서는 해요체를 주로 쓴다. 추천은 해요체다.
2. **용어:** 지금 설명서와 저장소 주석은 단추, 글꼴, 끌기, 초점, 차례 같은 고유어를 쓴다. 토스 가이드는 업계에서 흔한 표기(버튼, 폰트, 드래그, 포커스)를 권한다. 설명서만 바꿀지 정한다. 라이브러리 주석은 범위 밖이다.
3. **쪽의 단위:** 지금처럼 가족 단위(컴포넌트 쪽 16개)로 둘지, 요소 헤더 단위(57개)로 할지, 사용자가 부르는 이름 단위(트리 뷰, 툴팁처럼 모드나 속성도 따로)로 할지.
4. **미리보기:** §4.4의 첫 실험을 해 볼지, 처음부터 JS 실습이나 화면 캡처로 갈지. `raster_frame`에 비트맵을 꺼내는 함수를 더해도 되는지.
5. **앱 껍데기의 범위:** 설명서 전체에 씌울지, 카탈로그에만 씌울지. SPA로 할지 MPA로 할지.
6. **아티팩트:** 시제품을 기존 주소(8판)에 올릴지, 새 아티팩트로 따로 올릴지.
7. **가지와 병합:** 로컬에서도 이 가지를 이어 쓸지, 설명서를 main에 언제 어떻게(PR 여부) 넣을지.
8. **§2.6의 동작:** 라이브러리 쪽에서 고칠 생각이 있는지. 고치면 설명서도 따라 바뀐다.

## 6. 조사 요약

§1의 9 요청으로 비슷한 설명서들을 찾아봤다. 이 컨테이너에서는 웹 쪽을 직접 열 수 없어서 검색 결과로만 확인했다. 세부는 다시 열어 보고 쓴다.

| 본보기 | 가져올 점 | 주소 |
|---|---|---|
| 토스 테크니컬 라이팅 가이드 | 문서 유형, 정보 구조, 문장 규칙, 3단계 검토 | https://technical-writing.dev |
| Diátaxis | 문서를 학습·방법·참조·설명 네 갈래로 나누는 틀(토스의 유형과 같은 뿌리) | https://diataxis.fr |
| React 문서 | Learn과 Reference를 나눔. Reference는 사용법 → 문제 해결 순이고, 깊이 보기·함정 상자와 실행 가능한 예제가 있다. | https://react.dev |
| Flutter | 위젯 카탈로그 카드, 완성 예제가 있는 조리법(cookbook), API 문서 안의 DartPad 예제 | https://docs.flutter.dev/ui/widgets , https://docs.flutter.dev/cookbook |
| Microsoft Learn과 WinUI 3 Gallery | "이 컨트롤이 맞나요?" 절, 갤러리 앱과 문서가 서로 링크 | https://learn.microsoft.com/windows/apps/design/controls/ , https://github.com/microsoft/WinUI-Gallery |
| Slint | 문서 안에서 바로 돌려 보는 예제(SlintPad) | https://slint.dev |
| Dear ImGui | 데모 자체가 설명서 역할(`imgui_demo.cpp`) | https://github.com/ocornut/imgui |
| Storybook | 컴포넌트마다 상태를 바꿔 보는 컨트롤, 자동 문서 | https://storybook.js.org/docs |
| Qt, Avalonia | 참조·예제·개요의 분리, 다른 프레임워크에서 옮겨 오는 안내 | https://doc.qt.io , https://docs.avaloniaui.net |

## 7. 제안하는 순서

1. **기준선:** 가지를 받고 §3.3을 돌린다. 이 기계에서 다르게 나오는 것을 적는다.
2. **결정:** §5를 묻는다. 문체와 용어는 견본 한 문단을, 카드는 손으로 그린 시안 하나를 보여 준다.
3. **미리보기 실험:** §4.4의 첫 실험을 한다. 사용자가 그 길을 골랐을 때만 한다.
4. **시제품:** 껍데기, 카탈로그 첫 화면, 상세 두 개를 새 문체로 만든다. 점검 도구를 새 구조에 맞추고 사용자에게 보인다.
5. **전체 옮기기:**
   - 유형별 틀을 `AUTHORING.md`에 적는다. §2.2와 §5를 바꾼다.
   - 쪽을 옮기고, 검색 색인·문서 지도 생성기(`gen_search.py`)와 링크 점검을 새 주소 체계에 맞춘다.
6. **게시와 커밋:** 아티팩트를 올리고(§3.5), 커밋하고, 사용자에게 한국어로 알린다.

## 부록 A. 요소 헤더와 지금 문서

`tools/manifest.json`에서 뽑았다. `include/luil/ui/*_element.h` 57개가 어느 쪽에 실려 있는지 보여 준다. 이름에서 `_element.h`는 뺐다.

| 지금 쪽 | 요소 |
|---|---|
| containers | dock, grid, group, layer, pager, panel, root, sidebar, split_handle, stack, strip, wrap |
| scrolling | scroll_area, scroll_view, scrollbar, zoom_view |
| buttons | button, split_button |
| choices | check, choice_group, theme_picker |
| values | progress, rating, slider, spinner |
| pickers | calendar, color_picker, time_picker |
| text-display | badge, breadcrumb, glyph, label, markdown |
| text-input | text_area |
| lists | grouped_list, list, virtual_list |
| table | table |
| tabs | tab_bar |
| menus | menu, menu_bar |
| popups | combo_box, dropdown, teaching_tip |
| dialogs | modal_host, sheet_host |
| notifications | info_bar, toast |
| media | image, ink_canvas, video, webview |
| window | app_bar, caption |
| motion | page_transition |
| theming | palette_scope |
| ui-tree | ui |

다시 뽑는 명령은 아래와 같다. `_element.h`가 아닌 헤더(입력 칸, 툴팁처럼 다른 이름이나 속성으로 있는 것)는 `manifest.json`의 `headers` 전체를 본다.

```bash
python3 -c "import json,os;h=json.load(open('docs/manual/tools/manifest.json',encoding='utf-8'))['headers'];[print(v,os.path.basename(k)) for k,v in sorted(h.items(),key=lambda x:str(x[1])) if k.endswith('_element.h')]"
```

## 부록 B. 지금 쪽 목록 (36쪽)

- **시작하기:** index(설명서 홈), overview(luil 개요), start(설치와 첫 앱)
- **핵심 개념:** threads(스레드 모델), messaging(스레드 경계 메시징), ui-tree(불변 UI tree), layout(배치), input(입력과 초점), rendering(그리기와 렌더러), text(텍스트 처리), motion(애니메이션), undo(앱 수준 실행 취소), platforms(플랫폼과 host), testing(시험과 빌드)
- **컴포넌트:** containers(배치 요소), scrolling(스크롤과 확대), buttons(단추와 명령), choices(체크·라디오·선택 묶음), values(슬라이더·숫자·별점·진행), pickers(날짜·시간·색 고르기), text-display(글 표시와 글꼴), text-input(텍스트 입력과 서식 글), lists(목록과 트리 뷰), table(표), tabs(탭), menus(메뉴와 메뉴 막대), popups(드롭다운·콤보·팝업), dialogs(대화 상자와 시트), notifications(알림), media(이미지·영상·웹·잉크)
- **앱과 플랫폼:** window(창과 셸 통합), services(플랫폼 서비스와 네트워크), theming(테마와 스타일), accessibility(접근성), i18n(다국어)
- **레퍼런스:** api(API 찾아보기)
