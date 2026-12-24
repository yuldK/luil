# 문자열 표

> 이 문서에 나오는 차트, 마크업, 자동 업데이트, 실행 중 스타일 읽기, 핫 리로드는 이 저장소에 없는 기능이다.

앱과 라이브러리가 화면 글을 언어마다 다른 문장으로 고르게 한다. 언어마다 JSON 파일 하나를 두고 빌드 때 생성기가 C++ 헤더로 바꾼다. 실행 중에는 그 정적 표에서 고른 언어의 문장을 찾고 자리 값과 복수형을 채운다. 공개 형식은 새 헤더 `include/luil/text/string_table.h`의 `string_table`·`string_lookup`·`select_strings`·`set_text_languages`와 설치되는 CMake 함수 `luil_add_string_table`이다. 라이브러리 기본 문구([default_text.h](../src/ui/default_text.h))가 이 표의 첫 소비자다. 기본 문구와 편집 메뉴·강조색 이름을 표로 옮기는 일, OS 지역 질의는 [라이브러리 문구의 표 흡수와 지역 질의](i18n-adoption-design.md)로 나눴다.

## 문제

- 언어를 고를 길이 없다. 라이브러리 기본 문구는 늘 한국어이고([default-text-design.md](default-text-design.md)), 영어 앱은 칸마다 글을 채운다(같은 문서 62~66행의 줌 단추 예).
- 편집 메뉴만 `bool korean`으로 두 벌을 들고 OS 언어를 따른다([text_edit_menu.cpp](../src/host/text_edit_menu.cpp) 24~31행, [android_app.cpp](../src/android/android_app.cpp) 1286행). 한 화면에서 편집 메뉴만 영어가 된다.
- 어순이 코드에 박혀 있다. 분할 버튼 이름은 본체 이름 뒤에 " 옵션"을 잇고, 날짜 문구는 숫자 사이에 "년 "·"월 "·"일"을 잇는다([default_text.cpp](../src/ui/default_text.cpp) 33~41·65~70·285~293행). 어순이 다른 언어는 함수 몸통을 다시 짜야 한다.
- 수가 끼는 문장에 복수형이 없다. `ink_canvas_summary`는 "획 3개"를 짓는다(173~179행). 영어는 "1 stroke"와 "2 strokes"가 갈린다.
- 앱이 쓸 표가 없다. 앱마다 표와 고르기를 따로 짓는다. core 밖에 서는 선택 라이브러리는 비공개 `default_text`를 쓸 수 없다.

## 공개 형식

```cpp
// include/luil/text/string_table.h (luil_core). 정의는 src/text/string_table.cpp
namespace luil {
    // CLDR 복수 범주다. 1단계 규칙이 내는 것은 one과 other뿐이다 (결정 3).
    enum class plural_category : std::uint8_t { zero, one, two, few, many, other };
    // 언어의 복수 규칙이다. JSON 머리의 "plural" 값과 같은 이름이다.
    enum class plural_rule : std::uint8_t
    {
        other,  // 늘 other다 (ko·ja·zh 같은 언어)
        one,    // 절댓값이 1이면 one, 아니면 other다 (en 같은 언어)
    };
    [[nodiscard]] plural_category plural_category_for(plural_rule rule, std::int64_t count) noexcept;

    // 문장 하나다. 범주 차례로 둔다. 복수형이 아니면 other 칸만 찬다.
    struct string_message
    {
        std::array<std::u8string_view, 6> forms {};
    };
    struct string_table_language
    {
        std::u8string_view tag {};  // BCP 47 (ko, en, pt-BR)
        plural_rule plural { plural_rule::other };
        std::span<const string_message> messages {};  // 키 차례
    };
    // 생성 헤더가 정적 저장소에 짓는 표다. 첫 언어가 기본 언어다. 모든 언어의 키 차례가 같다.
    struct string_table
    {
        std::span<const std::u8string_view> keys {};
        std::span<const string_table_language> languages {};
    };

    // 자리 값 하나다. 수는 십진 숫자 글자로 짓는다 (자릿점 없음, 음수는 '-').
    struct string_argument
    {
        std::u8string_view name {};
        std::variant<std::u8string_view, std::int64_t> value {};
    };

    // 표 하나와 고른 언어다. 값이라 앱이 상태로 쥐고 언어가 바뀌면 다시 고른다.
    class string_lookup
    {
    public:
        string_lookup() noexcept = default;
        string_lookup(const string_table& table, std::size_t language) noexcept;
        [[nodiscard]] std::u8string_view tag() const noexcept;
        // 자리 값을 채우지 않은 문장이다. 복수형이면 other 꼴이다. 범위 밖 키는 빈 글이다. view는 정적 저장소다.
        [[nodiscard]] std::u8string_view text(std::size_t key) const noexcept;
        // 자리 값을 채운 문장이다. 복수형이면 `count` 인자(정수)로 꼴을 고른다.
        [[nodiscard]] std::u8string format(std::size_t key, std::span<const string_argument> arguments) const;
        // 이름으로 키를 찾는다. 실행 중에 이름만 아는 쪽(마크업 따위)이 쓴다.
        [[nodiscard]] std::optional<std::size_t> find(std::u8string_view name) const noexcept;

    private:
        const string_table* table_ { nullptr };
        std::size_t language_ { 0 };
    };

    // 선호 목록의 차례로 표의 언어를 고른다. 없으면 기본 언어다 (규칙 절).
    [[nodiscard]] string_lookup select_strings(const string_table& table, std::span<const std::u8string> preferences) noexcept;

    // 라이브러리 기본 문구가 따를 언어의 선호 목록이다 (결정 4). 어느 thread에서나 부른다. 그 뒤에 짓는 요소부터 바뀐다.
    void set_text_languages(std::span<const std::u8string> preferences);
    // 앱이 정한 목록이다. 정한 적이 없으면 빈 값이다.
    [[nodiscard]] std::optional<std::vector<std::u8string>> text_languages();
}
```

원본과 생성 헤더, CMake 함수다.

```json
// strings/en.json. 파일 이름이 언어 태그다
{
    "language": "en",
    "plural": "one",
    "strings": {
        "save": "Save",
        "files_selected": { "one": "{count} file selected", "other": "{count} files selected" }
    }
}
```

```cpp
// <my_app 빌드 폴더>/generated/app_strings.h. 생성 파일이다. CMake 함수(cmake/string_table.cmake, 설치본에도 있다)가 짓는다:
//   luil_add_string_table(my_app NAME app_strings DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/strings" BASE en)
namespace app_strings {
    enum class key : std::size_t { files_selected, save };
    inline constexpr luil::string_table table { /* 키 이름, en(기본)·ko 언어 */ };
    [[nodiscard]] inline std::u8string_view text(const luil::string_lookup& strings, key value) noexcept;
    [[nodiscard]] inline std::u8string format(const luil::string_lookup& strings, key value, std::span<const luil::string_argument> arguments);
}

// 앱
strings_ = luil::select_strings(app_strings::table, luil::text_languages().value_or(std::vector<std::u8string> {}));
const std::array<luil::string_argument, 1> count { { { u8"count", std::int64_t { 3 } } } };
label.text = app_strings::format(strings_, app_strings::key::files_selected, count);  // "3 files selected"
```

## 규칙

**원본 파일.**

- 폴더 하나에 언어마다 `<태그>.json` 하나다(결정 1). `language`는 파일 이름과 같다. 태그는 두세 글자 언어에 `-`로 이은 부분(`Hant`, `TW`, `419`)이다.
- `plural`은 `other`·`one` 가운데 하나이고 빠지면 `other`다(결정 3). 기본 언어 파일만 `arguments`(키마다 이름 목록)를 더 둘 수 있다. 다른 언어가 기본 언어 문장에 없는 이름을 쓸 때 밝힌다(흡수 문서의 날짜 문장).
- 키는 `[a-z][a-z0-9_]*`다. C++ 예약어(`delete`, `default` 따위)는 생성 헤더의 enum 이름이 되므로 막는다.
- 값은 글이거나 범주 객체(`{"one": ..., "other": ...}`)다. 글자는 UTF-8 그대로다. 따옴표·역슬래시·줄 바꿈·탭은 생성기가 C++ 글로 이스케이프한다([accent 생성기](../cmake/generate_accents.cmake)와 같다).

**생성기 검사.** 틀리면 빌드가 선다. 잘못된 글이 조용히 화면에 나가는 것보다 낫다(accent·스타일 생성기와 같은 방침, [asset-pipeline.md](concepts/asset-pipeline.md)).

- 기본 언어 파일이 있다. 모든 언어의 키 집합이 기본 언어와 같다. 빠진 키와 남는 키를 언어와 이름으로 한 번에 모두 알린다. 파일 머리는 `language`·`plural`·`strings`·`arguments`뿐이다. 낯선 이름, `strings`가 비거나 없는 파일, 기본 언어 밖의 `arguments`, 없는 키의 `arguments`, 대소문자만 다른 두 언어 파일은 막는다.
- 한 키는 모든 언어에서 꼴이 같다(글이거나 범주 객체). 범주 객체는 그 언어 규칙의 범주를 모두 갖고 다른 범주는 갖지 않는다. other 규칙은 `other` 하나, one 규칙은 `one`·`other`다. 꼴의 빈 글은 받는다(빈 꼴은 조회에서 other로 물러선다).
- 자리 값은 `{이름}`이고 `{{`·`}}`는 글자다(마크업 바인딩과 같은 꼴). 짝 없는 괄호와 이름 꼴 밖의 글은 막는다.
- 한 키에서 언어마다 쓴 이름은 기본 언어가 쓴 이름(밝힌 `arguments`가 있으면 그 목록) 안에 든다. 꼴 하나는 그 일부만 써도 된다(영어 one 꼴 "a file"). 범주 객체는 모든 언어에서 `count`를 받는다.
- 겹친 키는 잡지 못한다. CMake의 JSON 읽기가 받아 주는 글이다([asset-pipeline.md](concepts/asset-pipeline.md)).
- 생성 헤더의 언어 차례는 기본 언어 다음에 태그 글자 차례이고 키 차례는 이름 글자 차례다. 파일에 쓴 차례를 따르지 않으므로 같은 원본이면 같은 헤더다.

**조회.**

- 표는 정적 저장소다. `text`가 돌려준 view는 언어를 바꿔도 산다. default_text.h 18행의 약속(돌려주는 view는 정적 저장소)이 그대로 선다.
- `format`은 이름마다 인자에서 찾는다. 없는 이름은 `{이름}`을 그대로 남겨 개발자가 화면에서 보게 한다. 수는 십진 숫자 글자다. 자릿점·숫자 모양·소수 서식은 넣지 않는다(G6). 소수가 끼는 글(별점 "3.5")은 부르는 쪽이 지어 글 인자로 준다.
- 복수 범주는 `count` 인자로 고른다. `count`가 없거나 글이면 other다. 음수는 절댓값으로 본다(CLDR의 n). 고른 범주의 꼴이 비면 other 꼴이다. `find`는 키 표를 처음부터 견준다. 생성기는 키를 이름 차례로 두지만 손으로 지은 표의 차례를 가정하지 않는다. `format`은 생성기를 거치지 않은 표의 틀린 괄호를 지우지 않고 글자 그대로 둔다.
- `select_strings`는 대소문자와 `_`·`-`를 가리지 않는다. 선호 목록의 태그마다 그대로 찾고, 끝 부분을 하나씩 떼어(`zh-Hant-TW`, `zh-Hant`, `zh`) 찾은 뒤 다음 태그로 간다. 아무것도 없으면 기본 언어다.

**언어 상태(결정 4).**

- 라이브러리 기본 문구는 `set_text_languages`의 목록으로 라이브러리 표에서 고른다. 정한 적이 없거나 빈 목록이면 한국어다(G6).
- 프로세스에 하나다. `set_ui_platform`([ui_platform.h](../include/luil/ui/ui_platform.h) 70행)과 `set_system_accent`([ui_theme.h](../include/luil/theme/ui_theme.h))처럼 앱·호스트가 정하고 요소는 읽기만 한다. 고른 언어 차례는 원자 값이라 요소가 어느 thread에서 읽어도 된다. 목록은 mutex로 지킨다. 라이브러리 안에서 읽는 자리는 비공개 [src/text/library_text.h](../src/text/library_text.h)의 `library_strings()`다. 공개 함수로는 "정한 적 없음"으로 돌아갈 길이 없으므로 같은 헤더의 `reset_text_languages()`를 test의 되돌림 guard가 쓴다.
- 바꾼 뒤 짓는 요소부터 새 언어다. tree는 frame마다 다시 서므로 다음 frame에 화면이 바뀐다. 이미 지은 요소의 글은 그대로다.
- 앱 표는 앱이 고른다. 언어를 바꾸는 앱 메시지에서 `set_text_languages`와 `select_strings`를 함께 부르면 두 표가 같은 언어가 된다(앱 표에 그 언어가 있을 때).

**라이브러리 표.**

- 원본은 `assets/strings/ko.json`·`en.json`이고 기본 언어는 `ko`다. 키는 `default_text` 함수 이름이다([default-text-design.md](default-text-design.md). 키 목록은 흡수 문서).
- 생성 헤더는 내부 표라 설치하지 않는 자리(`LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY`, [CMakeLists.txt](../CMakeLists.txt) 73~76행)에 둔다. 경로는 `luil/generated/library_text.h`이고 이름 공간은 `luil::library_text`다. `luil_core`만 include한다. 함수와 키의 짝은 `string_table_tests`가 잠그고 글자 기대값은 `default_text_tests`가 든다.
- `LUIL_STRINGS` 캐시 변수(폴더, 기본 `assets/strings`)로 소비자가 통째로 바꾼다(`LUIL_STYLE` 선례, 68~71행, 결정 5). 키 집합은 저장소의 `assets/strings/ko.json`과 같아야 하고 기본 언어는 `ko` 그대로다. 생성기의 `REFERENCE_FILE` 인자가 이 일치를 본다. 키마다 모든 언어의 꼴(글·복수형)도 저장소 파일과 같아야 하고, 자리 값은 저장소 파일이 그 키에 밝힌 이름(없으면 그 글이 쓴 이름)만 쓸 수 있다. 값을 넘기는 코드가 저장소 파일을 보므로, 바꿔친 표가 스스로 밝힌 `arguments`로는 이름을 늘리지 못한다. 그 밖의 이름을 받으면 화면과 화면 읽기에 `{이름}`이 글자 그대로 나온다. 언어 파일은 더해도 된다. `ja.json`을 더하면 라이브러리 기본 문구에 일본어가 선다.

**앱 표.**

- `luil_add_string_table(<target> NAME <이름 공간> DIRECTORY <폴더> BASE <태그>)`가 같은 생성기를 그 target에 건다. 생성 헤더는 `<target 빌드 폴더>/generated/<NAME>.h`이고 target의 PRIVATE include에 더한다. 언어 파일은 configure 때 폴더에서 모으므로(`CONFIGURE_DEPENDS`) 파일을 더하면 다시 구성된다. custom command는 건 디렉터리의 target만 소비하므로 target을 정의한 CMakeLists에서 부른다. 다른 자리에서 부르면 구성이 선다. 라이브러리 표와 앱 표는 같은 명령 함수(`luil_add_string_table_command`)를 지나 인자가 어긋나지 않는다.
- 설치본에서도 쓴다. `install.cmake`가 `string_table.cmake`·`generate_strings.cmake`를 `generate_notices.cmake` 곁에 싣고(60~66행) `luil-config.cmake.in`이 include한다.
- 앱 표와 라이브러리 표는 따로 선다. 앱 키는 라이브러리 키와 겹쳐도 된다.

배율·테마·고대비·움직임 줄이기와 입력·초점에는 닿지 않는다. 글이 길어질 때는 각 요소의 지금 규칙(말줄임, 줄 바꿈)을 따른다([default-text-design.md](default-text-design.md)).

## 결정

**G6.** 기본 문구는 한국어이고 `default_text` 한 헤더에 모인다. 공개 표 API는 조회·자리 값·복수형의 최소형이고 빌드 때 JSON에서 헤더를 짓는다. 숫자·날짜·목록 서식은 넣지 않는다.

**N6.** 문자열 표는 빌드 때 헤더라 실행 중에 다시 읽지 않는다. 언어 바꿈은 다시 읽기가 아니라 앱 메시지다.

**1. 원본 파일의 꼴.** 언어마다 파일 하나(`<태그>.json`)다. 언어를 더하는 일이 파일 하나를 더하는 일이고, 소비자가 라이브러리 표에 언어를 더할 때 저장소 파일을 고치지 않는다. 키 일치는 파일 사이의 일이라 생성기가 언어마다 키를 견준다.

**2. 자리 값과 복수형의 표기.** `{이름}`과 범주 객체다. 생성기가 범주와 이름을 JSON 구조로 검사할 수 있고 읽기가 작다. ICU MessageFormat처럼 한 문장에 담으면 중첩 문법의 읽기와 검사를 새로 지어야 한다. 그래서 한 문장 안에 수 둘의 복수형을 섞지 못한다. 그런 문장은 앱이 둘로 나눠 잇는다.

**3. 1단계 복수 규칙.** 두 갈래다. `other`(ko·ja·zh 같은 한 꼴 언어)와 `one`(절댓값 1이면 one, en·de·es·it 같은 언어)이고 언어 파일의 `plural`이 고른다. 라이브러리 두 언어를 덮고, 손으로 옮긴 규칙이 틀려 조용히 어색한 문장이 나올 자리가 적다. fr·pt(0과 1이 one)와 ru·pl·ar(셋 이상의 꼴)는 맞는 갈래가 없어 one으로 어림하거나 수를 문장 밖에 둔다. `plural_rule`은 enum이라 갈래를 더해도 원본 꼴은 그대로다.

**4. 언어 상태의 자리.** 프로세스 전역의 선호 목록(`set_text_languages`)이다. 요소 생성자는 frame을 받지 않으므로 `ui_frame`에 실으면 기본 문구를 부르는 모든 자리에 문맥을 넘겨야 한다. 전역이면 `default_text` 함수가 인자 없이 언어를 알고, frame 밖에서 짓는 Android 편집 메뉴도 같은 값을 본다. 시스템 강조색·플랫폼 값과 같은 꼴의 전역이고, test는 바꾼 언어를 되돌려야 한다.

**5. 라이브러리 표와 앱 표.** 따로 둔다. 앱 표는 설치되는 CMake 함수로 앱이 짓고, 라이브러리 표는 `LUIL_STRINGS` 폴더로 통째 바꾼다. 앱 키가 라이브러리 키 검사에 걸리지 않고 앱 키 때문에 luil을 다시 빌드하지 않으며, 소비자가 라이브러리 문구에 언어를 더할 길이 있다. 앱은 표 둘을 같은 목록으로 고른다.

**6. 마크업의 `{t:key}`.** 표를 바로 찾는 마크업 꼴은 없다. 마크업은 이 저장소에 없는 기능이다. 이름만 아는 쪽은 `string_lookup::find`로 키를 찾고 `text`로 문장을 얻는다.

## 플랫폼

**Win32.** 표와 조회는 `luil_core`의 코드라 플랫폼 코드가 없다. 생성은 빌드 기계의 CMake가 한다. 언어를 정하는 것은 앱이다. OS 표시 언어를 읽는 질의는 [흡수 문서](i18n-adoption-design.md)의 결정 2다.

**Android.** Java 소스는 0줄이고 표는 JNI를 부르지 않는다. 생성 헤더가 `.so` 안에 들어가므로 APK assets가 필요 없다(codicon 글꼴을 싣는 것과 같은 까닭). 시스템 언어를 바꾸면 프로세스는 남고 Activity만 다시 선다. 호스트는 그때 OS 언어를 다시 읽고([android_app.cpp](../src/android/android_app.cpp) 546~547행) 앱의 `on_started`를 다시 부른다(676행). OS 언어를 따르는 앱은 그 자리에서 목록을 다시 정한다. 정한 목록은 프로세스에 남는다. Android의 luil에는 접근성 계층이 없어 접근 이름은 쓰이지 않는다. 폰에 보이는 바뀜은 화면 글(줌 단추, 테마 카드, 날짜 칸, 편집 메뉴)이다. unsupported인 부분은 없다.

## 다른 기능과의 관계

- **라이브러리 문구.** [라이브러리 문구의 표 흡수와 지역 질의](i18n-adoption-design.md)가 이 표의 첫 소비자다. 낱말을 더하면 `ko.json`·`en.json`에 키를 함께 더한다.
- **core 밖의 라이브러리.** 비공개 `default_text`를 쓰지 않는다. 자기 원본을 두고 `luil_add_string_table`로 자기 target에 표를 지은 뒤 `text_languages()`(비었으면 빈 목록)로 언어를 고른다. `text_languages()`는 mutex 아래에서 목록을 복사하므로 문구마다 부르지 않고 요소를 지을 때 한 번 고른다.
- **한글 검사.** `luil_default_text`가 `src`·`include`의 코드 줄에 한글이 박혀 있지 않은지 본다. 글은 문자열 표와 강조색 카탈로그에만 둔다.

## 확인

- [string_table_tests.cpp](../tests/string_table_tests.cpp)(`luil_core_tests`): 언어 고르기(끝 부분 떼기, 목록의 차례, 모르는 태그), 조회와 자리 값 채우기, 복수형, 손으로 지은 표, 라이브러리 표가 정하지 않은 상태와 빈 목록에서 한국어인 것, 한국어 표와 `default_text` 함수의 짝, 영어 문장. 시험 표 `tests/strings/`를 `luil_add_string_table`로 지어 공개 함수도 함께 본다. 끝 부분 떼기를 치려면 `zh-Hant`와 `zh`가 표에 모두 있어야 한다.
- `set_text_languages`를 바꾸는 test는 끝에서 되돌리는 guard를 쓴다. 전역이라 다른 test에 새지 않게 한다.
- [string_table_tests.cmake](../tests/string_table_tests.cmake)(`luil_strings`, `cmake -P`): 생성기가 막는 원본과 받는 원본, 언어와 키의 차례, 저장소의 라이브러리 표.
- 설치본 소비자: `tests/package_consumer`가 `luil_add_string_table`로 견본 표를 짓고 생성 헤더로 `format` 한 줄을 단언한다. `main.cpp`가 `<windows.h>`를 쓰므로 Windows만이다.

## 범위 밖

- 숫자·날짜·목록 서식, 통화, 상대 시간(G6).
- 실행 중 표 읽기(파일, APK assets)와 표 다시 읽기(N6).
- 오른쪽에서 왼쪽으로 쓰는 언어의 글 방향과 거울 배치. 화면 전환의 쪽은 앱이 밀기의 forward·backward를 바꿔 넣는다([화면 전환](page-transition-design.md)).
- 대체 글꼴의 언어를 앱 언어에 맞추기. 대체 글꼴은 OS 언어로 고른다([font_registry.h](../src/host/font_registry.h) 105~115행). 앱 언어가 OS와 다르면 한자 자형이 OS 언어를 따른다.
- 성·격에 따른 꼴, 조사 고르기(이/가). 문장은 자리 값 뒤에 조사가 오지 않게 쓴다.
- 1단계 밖의 복수 규칙(결정 3)과 수 여럿을 섞는 문장.
- 마크업 `{t:key}`(결정 6).
