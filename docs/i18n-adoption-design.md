# 라이브러리 문구의 표 흡수와 지역 질의

[문자열 표](i18n-design.md)의 첫 소비자로 라이브러리 기본 문구를 표로 옮긴다. `default_text.h`의 선언과 호출부는 그대로이고 `src/ui/default_text.cpp`의 몸통만 표 조회가 된다. 편집 메뉴의 두 벌, 시스템 강조색 라벨, 강조색 이름 25개도 같은 표 규칙으로 옮긴다. OS 지역 값은 주 첫 요일 하나만, 언어 고르기의 근거로 OS 표시 언어 하나를 공개 질의로 읽는다(결정 2). 새 공개 형식은 [platform_services.h](../include/luil/app/platform_services.h) 끝의 `user_first_weekday`·`user_ui_languages`와 [ui_theme.h](../include/luil/theme/ui_theme.h)의 `accent_label`이다.

## 문제

- 기본 문구 46개가 한국어 리터럴이다([default_text.cpp](../src/ui/default_text.cpp)). 문장을 짓는 함수 일곱은 어순과 숫자 잇기를 몸통에 들고, 낱말 셋(`severity_name`, `theme_picker_label`, `calendar_weekday_short`)은 enum 값마다 글을 고른다.
- 편집 메뉴만 OS 언어를 따른다. `make_text_edit_menu`가 `bool korean`으로 두 벌을 고르고([text_edit_menu.cpp](../src/host/text_edit_menu.cpp) 21~31행), Android 호출부가 `user_ui_language().starts_with("ko")`로 정한다([android_app.cpp](../src/android/android_app.cpp) 1286행). 기본 문구가 한국어라는 정책([default-text-design.md](default-text-design.md))과 어긋난다.
- 시스템 강조색 라벨 "시스템"이 [ui_theme.cpp](../src/theme/ui_theme.cpp) 376행에 박혀 있다. `src/theme`은 `src/ui`의 비공개 헤더를 include할 수 없는 아래 층이라 옮기지 못했다.
- 강조색 이름 25개는 [accents.json](../assets/accents.json)의 한국어 `label`이다. 테마 고르기가 툴팁이자 접근 이름으로 쓴다([theme_picker_element.cpp](../src/ui/theme_picker_element.cpp) 72행). 소비자는 `LUIL_ACCENT_CATALOG`로 카탈로그를 통째 바꿀 뿐 언어별 이름을 줄 길이 없다.
- 달력과 날짜 칸은 주 시작 요일과 날짜 형식을 OS에서 읽지 않는다([calendar-date-design.md](calendar-date-design.md), [date-picker-design.md](date-picker-design.md)).
- 한글 검사(`luil_default_text`)는 `src/ui`·`include/luil/ui`만 보고 `default_text.cpp`를 통째로 건너뛴다([verify_default_text.cmake](../cmake/verify_default_text.cmake) 13·53행). 편집 메뉴와 시스템 라벨의 한글은 검사 밖에 있다.

## 공개 형식

```cpp
// include/luil/app/platform_services.h 끝 (luil)
// 사용자 지역 설정의 주 첫 요일이다. OS가 답하지 않으면 빈 값이다. 어느 thread에서나 부른다.
//  - 라이브러리는 이 값을 스스로 쓰지 않는다. `calendar_config::first_day`의 기본은 일요일 그대로이고 앱이 넣는다.
//  - 부를 때마다 OS에 묻는다. frame마다 부르지 말고 시작할 때와 앞으로 올 때(`app_lifecycle::foreground`) 읽어 둔다.
[[nodiscard]] std::optional<std::chrono::weekday> user_first_weekday();

// 사용자가 고른 표시 언어의 BCP 47 태그다. 앞이 먼저다. 읽지 못하면 빈 목록이다 (결정 2).
[[nodiscard]] std::vector<std::u8string> user_ui_languages();

// include/luil/theme/ui_theme.h, accent_exists 곁 (결정 4)
// 키 컬러의 이름을 라이브러리 언어(`set_text_languages`)로 고른다. 카탈로그에 그 언어가 없으면 `label`이다.
[[nodiscard]] std::u8string_view accent_label(const accent_definition& accent) noexcept;
```

```cpp
// 앱: 시작할 때 읽어 두고 달력을 지을 때 넣는다
first_weekday_ = luil::user_first_weekday();
calendar.first_day = first_weekday_.value_or(std::chrono::Sunday);

// src/ui/default_text.cpp: 선언과 호출부는 그대로다
std::u8string_view info_bar_close() noexcept
{
    return library_text::text(library_strings(), library_text::key::info_bar_close);
}
```

```json
// assets/accents.json의 한 항목. 글 하나도 그대로 받는다 (모든 언어가 그 글)
{ "id": "blue", "label": { "ko": "블루", "en": "Blue" }, "swatch": "#a2cfff", "dark": { … }, "light": { … } }
```

`library_strings()`는 비공개 `src/text/library_text.h`가 내는 `string_lookup`이다. `set_text_languages`가 정한 라이브러리 표의 언어 차례(원자 값)를 읽으므로 `noexcept` 함수에서 부른다. 생성 헤더의 이름 공간은 `luil::library_text`이고(`key`, `table`, `text`, `format`) `library_text.h`가 그 헤더를 함께 include한다. 키와 ko·en 글은 `assets/strings`에 있다.

## 규칙

**키 표.** 키는 함수 이름이다.

| 함수 | 키 | 자리 값 |
| --- | --- | --- |
| 낱말 36개(`info_bar_close` … `teaching_tip_close`) | 함수 이름 | 없음 |
| `severity_name(severity)` | `severity_name_info`·`_success`·`_warning`·`_error` | 없음 |
| `theme_picker_label(preference)` | `theme_picker_label_light`·`_system`·`_dark` | 없음 |
| `calendar_weekday_short(day)` | `calendar_weekday_short_sunday` … `_saturday` | 없음 |
| `split_button_arrow_name(body)` | 같은 이름 | `{label}` |
| `tab_close_name(tab_label)` | 같은 이름 | `{label}` |
| `rating_value_name(value, count)` | 같은 이름 | `{value}`(지은 글 "3.5")·`{maximum}` |
| `ink_canvas_summary(strokes)` | 같은 이름, 범주 객체 | `{count}` |
| `color_picker_plane_value(s, v)` | 같은 이름 | `{saturation}`·`{value}` |
| `date_field_text(day)` | 같은 이름 | `{year}`·`{month}`·`{day}`·`{month_name}` |
| `calendar_month_title(month)` | 같은 이름 | `{year}`·`{month}`·`{month_name}` |
| `calendar_day_name(day)` | 같은 이름 | 날짜 넷과 `{weekday}` |
| 날짜 문장이 쓰는 낱말 묶음 | `calendar_month_name_january` … `_december`, `calendar_weekday_long_sunday` … `_saturday` | 없음 |
| 편집 메뉴 여섯 | `text_edit_menu_copy`·`_cut`·`_paste`·`_select_all`·`_open_link`·`_copy_link` | 없음 |
| macOS 메뉴 막대 (편집 메뉴와 같은 언어 규칙) | `app_menu_hide`·`_hide_others`·`_show_all`·`_quit`·`_edit`·`_window`·`_minimize`·`_zoom` | `_hide`·`_quit`은 앱 제목 |
| 시스템 강조색 | `system_accent_label` | 없음 |

- enum 값을 받는 함수는 `<함수>_<값 이름>`이다. 낱말 묶음은 함수가 아니고 `default_text.cpp` 안에서만 찾는다. 이름은 `<요소>_<부품>` 규칙이다.
- 한국어 글은 지금과 바이트까지 같다. 그래서 기존 기대값이 그대로다. 날짜는 ko `{year}년 {month}월 {day}일`, en `{month_name} {day}, {year}`다. 날 이름은 ko `{year}년 {month}월 {day}일 {weekday}`(요일은 긴 이름 "화요일"), en `{weekday}, {month_name} {day}, {year}`다. 기본 언어 ko 파일이 `arguments`로 `month_name`을 밝혀 en이 쓰게 한다.
- 틀린 날(`ok()`가 거짓)의 날 이름은 요일 없는 `date_field_text` 문장이다(지금 "2026년 2월 30일"). 1~12 밖의 달은 `month_name`이 숫자 글자다.
- 숫자는 지금처럼 숫자 글자를 직접 짓는다. 정수는 표의 `format`이 짓고 소수가 끼는 별점 값 글은 `append_number`로 지어 글 인자로 준다. 별점·색 판 값 글의 숫자 모양과 자릿점은 OS 서식을 따르지 않는다([default_text.h](../src/ui/default_text.h) 44·59행). 언어별 문장만 표로 간다.
- 영어 글은 저장소의 `en.json`에 있다. 편집 메뉴 여섯은 지금의 영어(`Copy` … `Copy link`) 그대로다. 요일 짧은 이름은 두 글자(`Su`, `Mo`)다. 날 칸 32 논리 픽셀 안에 든다.

**편집 메뉴(결정 1).** `make_text_edit_menu`는 글을 `const string_lookup& strings`에서 찾는다(`src/host` 비공개). Android 호출부가 고르는 선호 목록은 비공개 순수 함수 `text_edit_menu_languages(앱 목록, OS 태그)`가 낸다. 앱이 `set_text_languages`로 정했으면 그 목록이고(빈 목록도 정한 것이라 라이브러리 기본 문구처럼 한국어다), 정하지 않았으면 OS 태그와 그 뒤의 `en`이다. 끝의 `en`은 지금처럼 한국어가 아닌 OS에서 영어로 물러서게 한다. 호출부는 그 목록으로 고른 조회를 `text_edit_menu_strings(OS 태그)`로 받는다. 생성 표 헤더가 `luil_core`의 비공개 include라 `android_app.cpp`가 있는 `luil` target에서는 표를 직접 부르지 않는다. Win32에는 라이브러리가 짓는 편집 메뉴가 없다.

**시스템 강조색 라벨.** 표가 `src/text`에 서므로 `make_system_accent`(ui_theme.cpp 360~392행)가 `system_accent_label`을 라이브러리 언어로 찾는다. 층이 뒤집히지 않는다. `system_accent()`는 부를 때마다 합성하므로 언어를 바꾸면 다음 조회부터 새 이름이다.

**강조색 이름(결정 4).** `generate_accents.cmake`가 `label`에 글과 언어 맵을 둘 다 받는다. 맵에는 `ko`가 있어야 하고 `accent_definition::label`은 그 `ko` 글이다(지금 값 그대로). 생성기는 `ko` 밖의 이름을 생성 표 `accent_names`에 따로 낸다. `accent_label`은 id로 그 항목을 찾아 라이브러리 표에서 고른 언어(`library_strings().tag()`, 결정 6)와 끝 부분을 뗀 태그로 이름을 찾고 없으면 `label`이다. 시스템 항목은 카탈로그에 없어 `label`이고 그 `label`이 이미 고른 언어다. 테마 고르기(theme_picker_element.cpp 72행)가 이것을 쓴다. 저장소 카탈로그는 25개 모두에 `en`이 있다. 맵의 태그는 문자열 표의 태그 꼴이고 틀리면 빌드가 선다.

**접근 이름 조각(결정 5).** 정보 막대([info_bar_element.cpp](../src/ui/info_bar_element.cpp) 253~263행)와 msg_box([message_box.cpp](../src/ui/message_box.cpp) 22~32행)는 심각도 낱말, 제목, 본문을 공백으로 잇는다. 그대로 둔다.

**첫 요일 질의(결정 3).**

- Windows: `GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, …)`. 0이 월요일, 6이 일요일이라 `weekday { (값 + 1) % 7 }`이다. 사용자가 지역 설정에서 바꾼 값을 읽는다. 실패하거나 0~6 밖이면 빈 값이다.
- Android: `java.util.Calendar.getInstance().getFirstDayOfWeek()`. 1이 일요일, 7이 토요일이라 `weekday { 값 - 1 }`이다. 1~7 밖이면 빈 값이다.
- 날짜 꼴의 OS 기본(`GetDateFormatEx`, `DateFormatSymbols`)은 넣지 않는다. 날짜 꼴은 위의 자리 값 문장이고 앱은 `date_field_config::format`·`calendar_text`로 덮는다.

**OS 표시 언어 질의(결정 2).** Windows는 `GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, …)`의 목록이다. 지금 글꼴이 읽는 `GetUserDefaultLocaleName`([win32_fonts.cpp](../src/win32/win32_fonts.cpp) 70~80행)은 지역 서식의 이름이라 쓰지 않는다. Android는 호스트가 `AConfiguration`에서 읽어 둔 태그 하나다(android_app.cpp 152~167·546행).

**한글 검사.** `luil_default_text`([verify_default_text.cmake](../cmake/verify_default_text.cmake))가 `src`와 `include` 전체의 코드 줄(주석 밖)에 한글이 없는지 본다. 예외는 `text_area_element.cpp`의 측정 견본 하나뿐이다. 한국어는 `assets/strings/ko.json`과 `accents.json`에만 산다.

- 스크립트는 선택 인자 둘을 받는다. `CHECKED_DIRECTORIES`(없으면 `src`·`include` 전체)와 `TEXT_FILE`(문구 파일 예외, 없으면 예외 파일이 없다)이다. 등록한 검사는 `CHECKED_DIRECTORIES`로 `examples/video`도 함께 본다. 두 인자는 `tests/default_text_check_tests.cmake`(`luil_default_text_check`)가 친다.

## 결정

기본 문구는 한국어다. 함수 이름이 키이고 호출부는 언어를 모른다. OS에서 읽는 공개 질의는 주 첫 요일(결정 3)과 표시 언어(결정 2) 둘이고, 라이브러리가 스스로 부르지 않는다. 날짜 꼴의 OS 기본은 넣지 않는다.

**1. 편집 메뉴의 언어.** 앱이 언어를 정했으면 그 목록을, 정하지 않았으면 OS 언어(끝에 `en`)를 따른다. 언어를 정한 앱은 편집 메뉴와 나머지 글이 한 언어이고, 정하지 않은 앱의 영어 폰 사용자는 Copy·Paste를 그대로 본다. 그래서 언어를 정하지 않은 앱에서는 편집 메뉴만 OS를 따르는 예외가 남는다.

**2. OS 표시 언어의 공개 질의.** `user_ui_languages()`를 낸다. OS 언어를 따르려는 앱은 `set_text_languages(luil::user_ui_languages())` 한 줄로 서고 Android 앱이 JNI를 짜지 않는다. 글꼴용 값(`user_ui_language`)은 표시 언어의 첫 태그 하나라 뒤 순위 언어를 담지 못해 쓰지 않는다. Windows의 지역 서식 이름은 영어 표시·한국 지역인 PC에서 ko가 나오므로 어느 쪽의 출처도 아니다. 앱이 부르지 않으면 기본은 그대로 한국어다.

**3. 첫 요일 질의의 자리와 꼴.** `platform_services.h`의 함수이고 답은 `std::optional<std::chrono::weekday>`다. 앱이 부를 때만 OS를 읽어 test가 PC마다 갈리지 않는다. 호스트가 시작 때 읽어 `ui_platform`에 실으면 Android Activity가 다시 설 때 거둬야 한다. 값 하나를 묻는 질의라 그 헤더의 다른 함수와 달리 `platform_result`가 아니고 `url_scheme_allowed`처럼 값으로 답한다.

**4. 강조색 이름 25개.** 카탈로그의 `label`이 언어 맵을 받고 `accent_label`이 고른다. 소비자 카탈로그가 자기 언어를 함께 싣고, 글 하나인 카탈로그도 그대로 빌드된다. 문자열 표의 키로 옮기면 카탈로그의 id가 표의 키 목록에 묶여, 카탈로그를 바꾸는 소비자가 라이브러리 표까지 바꿔야 한다.

**5. 접근 이름 조각 잇기.** 정보 막대와 msg_box는 조각을 공백으로 잇는다. 조각은 낱말과 앱 글이고 어순 문장이 아니며, 화면 읽기는 조각을 차례로 읽는다. 자리 값 문장으로 바꾸면 빈 조각을 빼는 규칙 때문에 키가 조합 수만큼 는다. 그래서 쉼표나 쌍점으로 잇는 언어 관례는 따르지 않는다.

**6. 강조색 이름을 고르는 언어.** 라이브러리 표에서 고른 언어(`library_strings().tag()`)를 쓴다. 잠금과 복사가 없어 견본 25개를 frame마다 지어도 값이 작고, 강조색 이름과 나머지 기본 문구가 늘 같은 언어다. `text_languages()`는 잠금 아래에서 목록을 복사하므로 문구 함수마다 부르지 않는다. 표에 없는 언어는 카탈로그에 있어도 고르지 않으므로, 소비자는 `LUIL_STRINGS`로 표에도 그 언어를 더한다.

**7. 모바일 데모의 언어 고르기.** 기기 페이지의 언어 고르기(`device-language`)를 데스크톱과 같이 셸이 `set_text_languages`로 잇는다. 라이브러리 언어는 프로세스에 남고 페이지와 셸은 Activity마다 새로 서므로, 설 때 칸을 `text_languages()`에서 되찾는다. 칸이 정하는 목록은 `ko`나 `en` 하나뿐이고 그 밖의 목록은 OS 목록으로 읽어 시스템 칸이며, 시스템 칸이면 `on_started`가 다시 읽은 OS 목록을 따른다. 그래서 OS 목록이 지역 없는 `en`이나 `ko` 하나뿐이면 그 칸으로 읽어 그 뒤로 OS 언어를 따르지 않는다.

## 플랫폼

**Win32.** 첫 요일과 표시 언어는 [platform_services_win32.cpp](../src/win32/platform_services_win32.cpp)에 둔다. 값을 바꾸는 순수 함수(0~6을 요일로, 이중 NUL 목록을 태그로)는 비공개 헤더 `src/win32/win32_locale.h`에 두고 `luil_tests`가 친다. 표시 언어를 바꾸면 다시 로그인해야 한다. 지역 설정의 첫 요일은 다음 질의부터 바뀐다.

**Android.** Java 소스는 0줄이다. 첫 요일은 기존 framework 클래스 `java.util.Calendar`를 JNI로 부른다(`FindClass` 선례 android_app.cpp 575행). JNI 흐름은 비공개 파일 `src/android/android_locale.cpp`·`.h`의 함수 `read_first_weekday(JNIEnv&)` 하나에 두고 [platform_services_android.cpp](../src/android/platform_services_android.cpp)가 `jni_thread_scope`(java_vm.h)로 부른다. 지역 참조 틀(`jni_local_frame`)은 `android_settings.cpp`처럼 읽는 함수 안에서 열어 test가 틀의 짝을 센다. 따로 둔 까닭은 `android_settings.cpp`처럼 이 파일만 `luil_core_tests`에 실어 가짜 JNIEnv로 치기 위해서다. `platform_services_android.cpp`는 core test에 들지 않는다. 그래서 어느 thread에서나 된다. `jni_failed`는 nullptr 검사 앞에 둔다(`luil_jni_order`). 실패 지점마다 예외를 거두는지는 가짜 JNIEnv test가 친다(android_settings_tests.cpp와 같은 길). 표시 언어는 JNI 없이 `AConfiguration` 값이다. Android의 luil에는 접근성 계층이 없다. 폰에 보이는 바뀜은 편집 메뉴, 날짜 칸, 달력, 테마 카드의 글이다. unsupported인 부분은 없다.

## 다른 기능과의 관계

- [message-box-design.md](message-box-design.md): 표준 단추 넷은 `message_box_*_label` 키다.
- [ink-design.md](ink-design.md): 획 수 요약은 범주 객체다(ko `획 {count}개`, en one·other).
- [undo-stack-design.md](undo-stack-design.md): 걸음 이름을 잇는 글은 앱 몫이다. 앱은 자기 표에 `"undo_step": "실행 취소: {name}"`을 두고 `format`으로 짓는다. 라이브러리는 문장을 두지 않는다.
- 기본 문구를 더하면 함수는 `default_text.h` 끝에, 키는 `ko.json`·`en.json`에 함께 더한다.

## 확인

- [tests/default_text_tests.cpp](../tests/default_text_tests.cpp): 기본 글이 한국어이고, en으로 바꾸는 guard(`tests/text_languages_guard.h`) 아래에서 낱말·날짜·복수형이 영어이며 ko로 되돌아온다. 키가 빠지면 `default_text.cpp`가 컴파일되지 않는다(생성 enum).
- `tests/text_edit_menu_tests.cpp`: ko·en 표로 지은 메뉴의 단추 글과 `text_edit_menu_languages`의 선호 목록.
- `tests/theme_picker_tests.cpp`·`accessibility_tests.cpp`: 테마 고르기와 강조색 이름의 언어.
- `tests/accent_catalog_tests.cmake`: 글 하나와 언어 맵을 받고, `ko` 없는 맵과 틀린 태그를 막는다.
- `tests/platform_services_tests.cpp`(`luil_tests`, Windows): 첫 요일이 같은 PC의 `GetLocaleInfoEx`와 맞는지, 바꿈 함수와 언어 목록 나누기. 값 자체는 PC마다 달라 단언하지 않는다.
- `tests/android_locale_tests.cpp`(`luil_core_tests`): 가짜 JNIEnv로 `read_first_weekday`의 실패 지점마다 빈 값과 예외 거둠을 친다.

데모의 페이지는 OS 질의를 부르지 않는다. 페이지 파일은 `luil_core`만 링크하는 `luil_core_tests`에도 직접 컴파일되는데, `user_first_weekday`·`user_ui_languages`는 `luil`의 플랫폼 파일에 정의되어 부르면 링크가 깨진다. 그래서 셸이 `on_started`에서 읽어 앱 메시지(데스크톱 `os_locale_intent`, 모바일 `device_locale_intent`)로 페이지에 넣는다. `set_text_languages`도 셸만 불러 페이지와 그 test는 전역 언어를 건드리지 않는다.

## 범위 밖

- 날짜·숫자 꼴의 OS 서식. OS에서 읽는 지역 서식 값은 첫 요일 하나다.
- 대체 글꼴의 언어를 앱 언어에 맞추기([문자열 표](i18n-design.md)의 범위 밖).
- 오른쪽에서 왼쪽 쓰기의 화면 전환 쪽. 앱이 밀기의 forward·backward를 바꿔 넣는다([page-transition-design.md](page-transition-design.md)). 라이브러리 칸은 더하지 않는다.
- 접근 이름 조각의 언어별 잇기(결정 5).
- 앱이 주는 기존 칸에 기본값을 켜는 일(default-text-design.md 결정 4 그대로).
