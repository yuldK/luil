# 줄 나눔 규칙

글을 폭에서 접는 자리를 [UAX #14](https://www.unicode.org/reports/tr14/)의 줄 나눔 규칙으로 고른다. 하이픈·슬래시 뒤, 한자·가나 사이에서 바꾸고, 닫는 부호를 줄 머리에 두지 않고, NBSP와 WJ로 붙인 글은 떼지 않는다. 한국어는 지금처럼 어절에서 바꾼다. 공개 형식은 [line_break.h](../include/luil/text/line_break.h)의 `line_break_policy`·`line_break_opportunities`와 `text_layout_request::line_break`다. label·`text_block`·markdown·여러 줄 칸이 같은 규칙으로 접는다.

## 문제

- 접기는 두 곳이었고 둘 다 ASCII 공백만 보았다. [text_layout.cpp](../src/ui/text_layout.cpp)의 `build_text_layout`은 `content[cut] == u8' '`와 `find_last_of(u8' ')`로 자리를 찾고, [text_area_element.cpp](../src/ui/text_area_element.cpp)의 `wrap_paragraph`도 같은 두 식이었다. 공백이 없으면 글자소 경계(`text::grapheme_boundaries`)에서 잘랐다.
- 그래서 `https://example.com/a/b`나 `alpha-beta-gamma`는 슬래시·하이픈이 아니라 폭이 다한 글자에서 갈렸다. 일본어·중국어 문단은 공백이 없어 늘 글자소 접기로만 바뀌고, `」`·`。`가 줄 머리에 오고 `「`가 줄 끝에 남았다. `100 km`처럼 NBSP로 붙인 글도 글자 사이에서 갈릴 수 있었다. 앱이 이것을 고칠 길이 없었다.
- 줄 끝에 매달려 폭에서 빠지는 것도 `u8' '`뿐이었다. 전각 공백(U+3000)은 줄 폭에 들어 오른쪽 정렬과 가운데 정렬이 밀렸다.
- 두 구현이 조금 달랐다. `build_text_layout`은 공백을 글자소 단위로 건너고 자른 자리를 글자소 경계로 맞췄다. `wrap_paragraph`는 `++cut`과 `cut = start + space + 1`로 byte 단위로 건너 맞추지 않았다. 공백 뒤에 결합 부호가 오면 측정기 길의 여러 줄 칸만 글자소 한가운데서 잘랐다.
- 길은 넷이다. label은 `label_element.cpp`의 `block_style`을 지나 `text_block.cpp`의 `wrap_lines`에서, markdown은 `markdown_element.cpp`에서, 여러 줄 칸의 native 길은 `layout_request`에서 `text_layout_request`를 짓고 `build_text_layout`에 닿는다. 여러 줄 칸의 측정기 길(`native_layout_`이 거짓)만 `wrap_paragraph`다.
- [텍스트 레이아웃 설계](text-layout-design.md)가 첫 단계에서 공백 우선 정책을 보존하고 UAX #14를 별도 단계로 미뤘다. 이 문서가 그 단계다.

## 공개 형식

### 규칙 ([line_break.h](../include/luil/text/line_break.h))

```cpp
namespace luil::text {
    enum class line_break_policy
    {
        // 한글(H2·H3·JL·JV·JT)을 AL로 본다. 한국어는 어절에서 바꾸고, 한자·가나는 글자 사이에서 바꾼다 (기본).
        hangul_words,
        // UAX #14 기본이다. 한글 음절 사이에서도 바꾼다.
        unicode
    };

    // `offset` 앞에서 줄을 바꿀 수 있다. 코드포인트 경계다.
    struct line_break_opportunity
    {
        std::size_t offset { 0 };
        // LB3·LB4·LB5의 반드시 바꾸는 자리다. 글 끝은 늘 참이다.
        bool mandatory { false };
    };

    // 0은 넣지 않고 글 끝은 늘 넣는다 (LB3). 빈 글은 빈 목록이다. 글자소 경계와 맞추는 일은 부르는 쪽의 몫이다.
    [[nodiscard]] std::vector<line_break_opportunity> line_break_opportunities(
        std::u8string_view text, line_break_policy policy = line_break_policy::hangul_words);
    // 접은 줄 끝에 매달려 줄 폭에서 빠지는 공백인가. 일반 분류 Zs 중 줄 나눔 분류가 GL이 아닌 것이다.
    [[nodiscard]] bool line_break_hangs(char32_t codepoint) noexcept;
}
```

### 배치와 컨트롤

```cpp
struct text_layout_request
{
    // text부터 styles까지는 지금과 같다. 끝에 더해 `{ .text = ..., .wrap = true }` 같은 지정 초기화가 그대로다.
    text::line_break_policy line_break { text::line_break_policy::hangul_words };
};

// 네 칸은 비면 앱 스타일의 `text.wrap_policy`다 ([줄 나눔 정책 스타일 키](wrap-policy-key-design.md)).
struct text_block_style { /* ... */ std::optional<text::line_break_policy> line_break {}; };
struct label_config     { /* ... */ std::optional<text::line_break_policy> line_break {}; };
struct markdown_config  { /* ... */ std::optional<text::line_break_policy> line_break {}; };
struct text_area_config { /* ... */ std::optional<text::line_break_policy> line_break {}; };
```

- `label_element`는 `block_style`에서 `text_block_style::line_break`로 넘긴다. 나머지는 자기 `text_layout_request`에 싣는다.
- config의 새 필드는 `wrap` 뒤(markdown은 끝)에 둔다. 지정 초기화는 필드를 건너뛸 수 있어 `{ .wrap = true, .max_lines = 2 }` 같은 기존 초기화가 그대로다.
- 공개 헤더는 [luil.h](../include/luil/luil.h)의 `luil/text/grapheme.h` 옆에 더한다. `verify_umbrella_header.cmake`가 본다.

### 비공개 구현

| 파일 | 하는 일 |
| --- | --- |
| `src/text/line_break.cpp` | LB2~LB31 규칙기. Skia와 플랫폼을 모르는 core다 |
| `src/text/line_break_data.h` | 생성한 분류 표. 머리말에 Unicode 판과 출처를 적는다 |
| `scripts/generate_line_break_data.py` | `generate_grapheme_data.py`와 같은 형태. UCD 디렉터리를 받고 판을 확인하고 CRLF로 쓴다 |
| `src/ui/line_fold.h`·`.cpp` | 두 접기가 함께 쓰는 자리 고르기 `choose_line_fold`와 물러서기 `previous_line_fold` (아래 "두 접기") |

생성기는 Unicode 16.0.0의 `LineBreak.txt`, `EastAsianWidth.txt`(LB19a·LB30), `emoji/emoji-data.txt`(LB30b의 Extended_Pictographic), `UnicodeData.txt`(LB15a·b의 Pi·Pf, LB1의 Mn·Mc, Zs, LB30b의 Cn)를 읽는다. 글자소 표와 같은 판이다.

- LB1은 생성 때 푼다. AI·SG·XX는 AL, CJ는 NS, SA는 Mn·Mc면 CM 아니면 AL로 적어 규칙기의 분류가 43개다. 파일에 없는 자리는 머리말이 적은 기본값(CJK 블록·Plane 2·3·U+1F000~1FAFF·U+1FC00~1FFFD는 ID, U+20A0~20CF는 PR)을 먼저 쓰고 나머지는 XX다.
- `UnicodeData.txt`가 `<..., First>`·`<..., Last>` 두 줄로 접은 범위를 펴서 Cn(미할당)을 정한다. 펴지 않으면 한자·한글 음절이 모두 미할당으로 보인다.
- 표에 없는 자리는 AL이다. 한글 음절(U+AC00~D7A3)은 코드가 H2(LV)·H3(LVT)를 계산하고, 생성기는 표의 값과 계산이 같은지 확인한다. ASCII 128칸 표를 따로 낸다.
- 보조 표는 다섯이다. East Asian(F·W·H), 미할당 Extended_Pictographic, QU 가운데 Pi, QU 가운데 Pf, 매달리는 공백(Zs이고 GL이 아닌 것).

## 규칙

**후보**
- 규칙기는 UAX #14의 기본 규칙과 LB1의 기본 해석(AI·SG·XX는 AL, SA는 Mn·Mc면 CM 아니면 AL, CJ는 NS)을 그대로 따른다. `unicode` 정책은 `LineBreakTest.txt`를 모두 통과한다(16.0.0의 16,672건).
- 위치마다 LB9로 결합 부호를 붙인 글자 하나(분류, 앞 글자의 코드포인트, 마지막이 ZWJ인지)를 두고 평가한다. 앞쪽 문맥은 걸으며 쥔다. 공백을 거슬러 건넌 글자(LB8·LB14·LB15a·LB16·LB17), 숫자 행렬 안인지(LB25), 이어진 RI 수(LB30a)다. 그래서 공백이나 숫자가 길게 이어져도 문단 길이에 비례한다. 뒤쪽은 두 글자까지 본다(LB15b·LB15c·LB25·LB28a).
- East Asian·Pi·Pf·미할당 Extended_Pictographic은 분류가 아니라 앞 글자의 코드포인트로 묻는다(LB15a·b, LB19a, LB21a, LB30, LB30b). LB28a는 분류가 AL인 점선 원(U+25CC)을 글자로 지목한다.
- `hangul_words`는 분류를 매긴 뒤 H2·H3·JL·JV·JT를 AL로 바꾼다. UAX #14는 띄어 쓰는 한국어에 LB26의 분류와 ID를 함께 AL로 바꾸는 tailoring을 든다. 이 정책은 그 가운데 한글 몫이다(결정 2). 한글 음절 사이, 한글과 라틴·숫자 사이에 후보가 없어 그 자리는 지금 접기와 같다. `서울-부산`처럼 하이픈·슬래시 뒤는 새로 바꾼다. 한자·가나(ID)는 바꾸지 않아 글자 사이에서 바꾼다.
- 숫자 앞의 하이픈은 LB25(`HY × NU`)가 붙인다. `-5`나 `ABC-123-456`은 하이픈 뒤에서 바뀌지 않고, 칸보다 길면 비상 분할로 접힌다.
- 후보는 코드포인트 경계다. 접기는 글자소 경계에 없는 후보를 버린다. 켠 구성의 글자소 경계는 플랫폼 ICU에서 올 수 있어 표의 판이 달라도 자르는 자리는 늘 글자소 경계다.
- ASCII뿐인 문단은 128칸 표로 분류해 UTF-8 해독과 표 탐색을 건너뛴다.
- 깨진 UTF-8은 byte 하나를 U+FFFD(CB) 하나로 본다. 자리는 글의 범위를 벗어나지 않는다.

**접기**
1. 줄 처음에서 폭에 드는 가장 먼 글자소 경계(`fit`)를 찾는다. native 배치는 문단을 한 번 shape한 cluster의 폭을 원문 순서로 더해 찾는다. RTL의 caret x는 원문 순서로 줄어들어 그 차를 폭으로 쓸 수 없다. 측정기 길은 줄 처음부터의 폭을 재며 찾는다(결정 4).
2. `fit`에서 매달리는 공백(`line_break_hangs`)을 글자소 단위로 건넌다. 건넌 자리가 후보이거나 문단 끝이면 거기서 자른다. 지금 "넘치는 자리가 공백이면 이어진 공백을 윗줄에 매단다"와 같다.
3. 아니면 줄 처음 뒤, `fit` 이하의 마지막 후보에서 자른다.
4. 그런 후보가 없으면 `fit`에서 자른다(비상 분할). URL·긴 숫자·칸보다 긴 한국어 어절이 이 길이다. 한 글자소도 들지 않으면 한 글자소는 둔다.
5. 보이는 끝은 자른 자리에서 매달리는 공백을 걷어낸 자리다. 줄 폭과 `size()`에는 보이는 끝까지만 든다. 줄의 범위와 caret stop에는 매단 공백이 남는다. 접지 않은 마지막 줄의 공백은 지금처럼 입력 칸의 caret 자리라 폭에 남는다. `draw_text_block`의 끝·가운데 정렬도 접은 줄은 매단 공백을 뺀 폭(`trim_hanging_end`)으로 자리를 잡는다.
6. native 길에서 줄 경계 문맥으로 폭이 늘어 다시 줄일 때도 앞 후보로 물러선다. 후보가 없을 때만 글자소로 물러선다. 자른 자리 앞이 매단 공백이면 넘친 폭이 그 공백 몫이라 줄이지 않는다.

- 매다는 공백은 U+0020, U+3000, U+1680, U+205F, U+2000~U+200A 가운데 GL이 아닌 것 같은 너비 있는 Zs다. NBSP(U+00A0)·U+2007·U+202F는 GL이라 매달지 않는다. ZW(U+200B)는 Zs가 아니고 폭이 없어 걷어내지 않아도 같다. 탭은 지금처럼 글자로 둔다. U+3000의 줄 나눔 분류는 SP가 아니라 BA지만 Zs라 매단다.
- 매다는 것은 그 공백 하나뿐인 글자소다. 공백 뒤 결합 부호는 공백과 한 글자소이고 보이는 글자라 매달지 않는다. 두 접기가 같은 규칙이다.
- 문단은 지금처럼 CR·LF·CRLF로만 나눈다. 문단 안의 BK·NL(U+000B, U+000C, U+0085, U+2028, U+2029)은 `mandatory`로 보고하지만 접기는 바꿀 수 있는 후보로만 쓴다(결정 5).
- 접기가 필요 없는 문단(폭에 다 들거나 `wrap`이 거짓)은 후보를 구하지 않는다. 지금처럼 `full.width <= request.width`에서 끝난다. `wrap_paragraph`는 첫 자리를 자를 때 한 번 구한다.

**두 접기**
- `build_text_layout`과 `wrap_paragraph`는 `fit`을 찾는 방법이 다르고 그 뒤가 같다. 2~5단계를 `src/ui/line_fold.h`의 `choose_line_fold`로 모으고, 6단계의 물러서기는 `previous_line_fold`다. 두 곳은 후보와 글자소 경계, 줄 처음, `fit`을 넘기고 자른 자리·보이는 끝·끝이 매단 공백인지(`line_fold`)를 받는다.
- `wrap_paragraph`의 byte 단위 건너기는 이 함수로 바뀌어 글자소 경계에 맞는다.

**cache**
- `text_layout_request`의 기본 `operator==`가 새 필드를 비교한다. `text_layout_skia.cpp`의 `layout_key_hash`에도 섞는다. 정책만 다른 두 배치는 다른 항목이다.
- `normalize_text_layout_request`는 `wrap`이 거짓인 요청의 정책을 기본값으로 맞춘다. 폭처럼 접지 않으면 기하에 쓰이지 않아, 정책만 다른 한 줄 배치가 cache를 따로 채우지 않는다.
- `text_area_wrap_cache`는 쥔 정책을 하나 더 기억한다. `wrap_displayed`의 무효화 조건(`width_`·`wrap_`·`face_`·`font_revision_` 등)에 정책을 더해 `entries_`·`rows_`를 함께 비운다.
- 후보는 문단을 접을 때 한 번 구한다. 여러 줄 칸은 그 결과를 wrap cache의 접은 자리로 쥐므로 frame마다 다시 구하지 않는다.

**초점·접근성·배율·테마**
- 초점과 입력은 바뀌지 않는다. Ctrl+←·→ 같은 낱말 이동은 줄 나눔이 아니라 따로 둔다.
- 접근성 이름과 UIA 글 범위는 원문 그대로다. 화면 줄 단위로 걷는 범위는 새 접은 줄을 따른다.
- 후보는 글만의 함수라 배율·테마·고대비와 무관하다. 폭이 배율을 따를 뿐이다. 움직임이 없다.

## 결정

**1. 규칙의 출처.** 내장 생성표만 쓴다. 구성, 플랫폼, OS 판에 상관없이 같은 글이 같은 줄이 되고 시험이 결정적이다. 플랫폼 ICU를 우선하면 ICU가 있는 판과 없는 판([벡터 그림](vector-image-design.md))의 줄이 갈린다. 태국어·라오어·크메르어·미얀마어의 사전 나눔은 없어(LB1의 SA를 AL로 본다) 그런 글은 비상 분할로만 접힌다. Unicode 판을 올릴 때 글자소 표와 함께 생성기를 다시 돌린다.

**2. 한국어의 줄 바꿈 자리.** 기본은 어절 우선(`hangul_words`)이고 순수 UAX #14는 정책 값 `unicode`로 연다. 표준 그대로면 한글 음절 사이 어디서나 바꿔 `설정을 저장했습니다`가 `설정을 저`와 `장했습니다`로 갈린다. 그래서 기본이 표준과 다르고, 칸보다 긴 어절은 폭 끝 글자소에서 갈린다. CSS `keep-all`처럼 한자·가나까지 AL로 보는 정책은 일본어·중국어 문단을 글자소 접기로 되돌려 두지 않았다.

**3. 정책의 자리.** `text_layout_request` 필드와 네 컨트롤 config의 같은 칸이다. 배치가 정책을 알아 cache key가 맞고 컨트롤마다 고를 수 있다. 프로세스 단일 값으로 두면 바꿀 때 모든 배치 cache를 비워야 하고 한 창 안에서 섞을 수 없다. config의 칸이 비면 앱 스타일의 `text.wrap_policy`를 따른다([줄 나눔 정책 스타일 키](wrap-policy-key-design.md)).

**4. 두 접기의 통합.** 자리 고르기만 `line_fold`로 모으고 `fit` 찾기는 각자 둔다. `make_text_layout(request, measurer)`도 `wrap_paragraph`처럼 줄 처음부터 걸음을 늘리고 이분 탐색해([자동 줄 넘김](text-area-wrap-design.md)) 잰 양이 문단 길이에 비례하지만, 줄마다 글자소의 caret 자리까지 잰다. 접은 자리만 쓰는 `wrap_paragraph`는 그 몫을 재지 않는다. native 배치는 문단 전체를 shape한 폭으로 찾으므로, 줄 경계에서 글자 모양이나 커닝이 바뀌면 드물게 측정기 길과 다른 `fit`이 나온다.

**5. 문단 안의 BK·NL.** 바꿀 수 있는 후보로만 쓴다. 문단 모델(CR·LF)이 그대로라 `text_edit`·한 줄 도우미·구문 강조의 줄 규칙과 어긋나지 않는다. U+2028을 줄 바꿈으로 쓰는 글은 줄이 강제로 바뀌지 않는다.

**6. 비상 분할 끄기.** 늘 켠다. 칸 밖으로 넘치는 줄이 없고, label·`text_block`은 넘친 줄을 자를 곳이 없다. 낱말 한가운데 갈림을 막는 칸은 없다. 필요하면 앱이 WJ(U+2060)나 NBSP를 넣는다.

## 플랫폼

- Win32: 순수 C++이고 `src/win32`를 고치지 않는다. 끈 구성과 켠 구성이 같은 표를 쓴다. TSF 조합 글도 표시 문서의 일부로 같은 규칙에 접힌다.
- Android: 같은 C++이고 Java 소스는 0줄이다. JNI도 부르지 않는다. unsupported인 부분은 없다.
- 고지: Unicode 데이터는 글자소 표와 같은 Unicode License V3다. [third_party/unicode-LICENSE.txt](../third_party/unicode-LICENSE.txt)가 이미 `cmake/generate_notices.cmake`와 `cmake/install.cmake`에 걸려 있어 새 고지 파일은 없다. 생성물 머리말에 판과 출처를 적는다.

## 다른 기능과의 관계

- **접기를 얹는 기능.** `line_fold`의 자리 고르기는 폭을 모른다. 폭은 `fit`을 찾는 쪽에만 있어 문단마다 다른 폭을 넘겨도 된다. 접은 자리는 문단 처음 기준 byte offset이고 글자소 경계다. 정책은 `text_layout_request::line_break`로만 들어간다.
- **`text_block_style`을 쓰는 요소.** config에 칸을 열지 않은 요소는 앱 스타일의 정책(`text.wrap_policy`, 측정 문맥의 스타일)을 따른다([줄 나눔 정책 스타일 키](wrap-policy-key-design.md)).

## 확인

- `tests/line_break_tests.cpp`(`luil_core_tests`): 하이픈·슬래시·닫는 부호·NBSP·숫자·이모지·결합 부호의 대표 사례, 두 정책의 차이, 반드시 바꾸는 자리, ASCII 빠른 길이 해독 길과 같은지, `line_break_hangs`, 깨진 UTF-8. 환경 변수 `LUIL_UCD_DIRECTORY`가 가리키는 UCD의 `auxiliary/LineBreakTest.txt`를 `unicode` 정책으로 모두 돌린다. 판이 16.0.0이 아니면 실패하고, 변수가 없으면 건너뛴다(`SKIP`). 원본은 저장소에 넣지 않는다.
- `tests/label_wrap_tests.cpp`·`tests/text_layout_tests.cpp`(`luil_core_tests`, 고정 폭 측정기): 공백 우선, 하이픈·슬래시 뒤, 닫는 부호 앞 금지, 어절 보존과 `unicode`의 음절 접기, 비상 분할, 전각 공백이 줄 폭에서 빠지는지, 자른 자리가 글자소 경계인지, RTL 구간의 접기, 측정기 길의 줄이 한 글자소씩 재는 접기와 같고 잰 양이 길이에 비례하는지.
- `tests/text_area_element_tests.cpp`(`luil_core_tests`): 측정기 길의 `lines()`가 `make_text_layout(request, measurer)`의 줄과 같은지, 정책을 바꾸면 `text_area_wrap_cache`가 비워지는지.
- `tests/text_layout_native_tests.cpp`(`luil_tests`, Windows 실제 글꼴): 정책만 다른 두 요청이 cache에서 갈리는지, 접지 않는 요청은 한 항목인지, 접은 자리가 후보이거나 비상 분할 자리인지, RTL·혼합 문단의 줄이 칸 폭 안에서 후보에 접히는지.
- 생성기는 판이 다른 UCD를 받으면 멈춘다.
- 두 데모의 "줄 나눔" 칸과 page test(`tests/mobile_demo_page_tests.cpp`)는 견본 글·폭·상태 글을 [examples/demo/line_break_sample.h](../examples/demo/line_break_sample.h) 하나에서 가져온다. label과 여러 줄 칸을 같은 폭과 같은 글자 크기로 그린다. 크기가 다르면 접는 자리가 달라 두 접기를 견줄 수 없다.

## 범위 밖

- 한 줄 도우미(`draw_text`·`measure_text`·`src/ui/single_line_text.h`). 줄을 바꾸지 않는다.
- 사전 나눔(태국어 등)과 하이픈 넣기.
- `keep-all`(결정 2).
- 양방향 문단의 기본 방향. 줄마다 왼쪽에서 오른쪽을 바탕으로 배치한다([텍스트 레이아웃 설계](text-layout-design.md)). 줄은 원문 순서로 나누고 칸 폭을 지킨다.
- 낱말 이동(Ctrl+←·→)과 더블 클릭 선택의 낱말 경계(UAX #29 word).
