# 라이브러리 기본 문구

> 이 문서에 나오는 차트, 마크업, 자동 업데이트, 실행 중 스타일 읽기, 핫 리로드는 이 저장소에 없는 기능이다.

라이브러리 요소가 스스로 화면이나 접근 tree에 놓는 글(닫기, 심각도 낱말, 줌 단추 글, 테마 고르기 낱말)의 기본값을 정책 하나로 모은다. 앱이 config로 글을 주면 그 글이고, 비어 있으면 한국어 기본 문구다. 기본 문구는 비공개 [default_text.h](../src/ui/default_text.h)의 함수 한 벌에 모은다. 앱이 보는 공개 형식은 새 config 칸이다. `zoom_controls_config`의 `decrease_label`·`increase_label`·`fit_label`과 `combo_box_config`의 `loading_name`이 늘고, `theme_picker_config`·`accent_picker_config`는 공개 헤더에 적어 둔 한국어 기본값을 비운다.

정책은 한국어 기본 문구를 한곳에 두는 것이다. 언어별 표와 자리 값, 복수형을 갖춘 공개 표 API는 [문자열 표](i18n-design.md)가 세우고, 이 헤더의 함수 몸통은 그 표의 조회다([흡수 문서](i18n-adoption-design.md)).

## 문제

정보 막대와 분할 버튼은 "앱 값이 비면 한국어 기본값"으로 만들어졌다. 같은 꼴이 요소마다 다른 자리에 흩어져 있다.

- 정보 막대의 닫기 단추 이름 "닫기"와 심각도 낱말 넷이 익명 namespace에 있다([info_bar_element.cpp](../src/ui/info_bar_element.cpp)의 `default_close_name`·`default_severity_name`). 분할 버튼의 화살표 이름은 `default_arrow_suffix`(" 옵션")를 본체 이름 뒤에 이어 붙여 짓는다([split_button_element.cpp](../src/ui/split_button_element.cpp)).
- 줌 단추 이름 "축소"·"확대"·"맞춤"이 `zoom_controls_element` 생성자에 박혀 있다([zoom_view_element.cpp](../src/ui/zoom_view_element.cpp)). `zoom_controls_config`에는 이름 칸이 없어 앱이 바꿀 길이 없다. 이 글은 화면 글이자 접근 이름(`set_access_name(text)`)이다.
- [theme_picker_element.h](../include/luil/ui/theme_picker_element.h)는 공개 헤더에서 `name`("테마"), `labels`(밝게·시스템·어둡게), 강조색 고르기의 `name`("강조색")을 한국어로 초기화한다. 기본 문구가 헤더 안에 있어 한곳에 모을 수 없다.
- 콤보 상자의 후보 받는 중 표시가 접근 이름을 영어 "Loading suggestions"로 박고(`combo_box_element.cpp`의 `suggestion_popup`) config에는 덮을 칸도 없다. 요소가 스스로 놓는 글 가운데 한국어 기본 정책과 어긋나는 유일한 영어 기본값이다.
- 새 요소가 따를 규칙이 없다. msg_box의 표준 단추, rating의 값 이름, undo_stack의 라벨 문장이 각자 한국어를 박으면 번역할 글이 다시 흩어진다.

## 공개 형식

비공개 헤더는 낱말마다 함수 하나다. 정의는 `default_text.cpp`에 둔다. 몸통은 문자열 표의 조회이고 호출부는 언어를 모른다.

```cpp
// src/ui/default_text.h (비공개). 정의는 src/ui/default_text.cpp
namespace luil::default_text {
    // 닫기 단추의 툴팁이자 접근 이름이다 (닫기).
    [[nodiscard]] std::u8string_view info_bar_close() noexcept;
    // 접근 이름 앞에 붙는 심각도 낱말이다 (정보·성공·경고·오류). 정보 막대가 쓰고 msg_box도 쓴다.
    [[nodiscard]] std::u8string_view severity_name(ui_severity severity) noexcept;
    // 분할 버튼 화살표의 접근 이름이다. 본체 이름 뒤에 " 옵션"을 잇는다. 이 어순이 사는 곳은 여기뿐이다.
    [[nodiscard]] std::u8string split_button_arrow_name(std::u8string_view body_name);
    [[nodiscard]] std::u8string_view zoom_decrease() noexcept;  // 축소
    [[nodiscard]] std::u8string_view zoom_increase() noexcept;  // 확대
    [[nodiscard]] std::u8string_view zoom_fit() noexcept;  // 맞춤
    [[nodiscard]] std::u8string_view theme_picker_name() noexcept;  // 테마
    [[nodiscard]] std::u8string_view theme_picker_label(theme_preference preference) noexcept;  // 밝게·시스템·어둡게
    [[nodiscard]] std::u8string_view accent_picker_name() noexcept;  // 강조색
    [[nodiscard]] std::u8string_view combo_box_loading() noexcept;  // 추천 항목을 불러오는 중 (새 글이다)
    [[nodiscard]] std::u8string_view combo_box_empty() noexcept;  // 결과 없음
    // 앱이 준 글이 비어 있으면 기본 문구다. 돌려준 view는 두 인자보다 오래 살지 않는다.
    [[nodiscard]] std::u8string_view text_or_default(std::u8string_view configured, std::u8string_view fallback) noexcept;
}
```

공개 헤더는 칸을 더하거나 비운다. 새 칸은 구조체 끝에 더해 지정 초기화 순서를 깨지 않는다. 기본 낱말은 헤더 코드에 적지 않고 주석에만 적는다([info_bar_element.h](../include/luil/ui/info_bar_element.h)와 같다).

```cpp
// include/luil/ui/zoom_view_element.h, zoom_controls_config 끝
// 단추의 글이자 접근 이름이다. 칸마다 비면 기본 문구(축소·확대·맞춤)다.
std::u8string decrease_label {};
std::u8string increase_label {};
std::u8string fit_label {};

// include/luil/ui/combo_box_element.h, combo_box_config 끝
// 후보를 받는 동안 popup에 서는 진행 표시의 접근 이름이다. 화면에는 그리지 않는다. 비면 기본 문구다.
std::u8string loading_name {};
// 다 받았는데 후보가 없을 때의 줄이다. 비면 후보를 받은 뒤에 기본 문구다. show_empty_row를 끄면 줄이 없다.
std::u8string empty_label {};

// include/luil/ui/theme_picker_element.h. 기본값만 비운다.
std::u8string name {};  // theme_picker_config. 비면 기본 문구("테마")
std::array<std::u8string, 3> labels {};  // 밝게·시스템·어둡게 순서. 칸마다 비면 기본 낱말
std::u8string name {};  // accent_picker_config. 비면 기본 문구("강조색")
```

```cpp
luil::zoom_controls_config controls { .view = config(), .viewport = viewport_ };
controls.decrease_label = u8"Zoom out";  // 영어 앱은 세 칸을 채운다
controls.increase_label = u8"Zoom in";
controls.fit_label = u8"Fit";
```

## 규칙

**흩어진 한국어 글의 전수와 판정.** 코드를 열어 센 결과다. 옮기는 낱말은 열다섯이다(닫기 1, 심각도 4, 분할 버튼 1, 줌 3, 테마 고르기 4, 강조색 고르기 1, 콤보 1).

| 자리 | 지금 | 판정 |
| --- | --- | --- |
| `info_bar_element.cpp` 41행 | 닫기 단추 이름 "닫기" | 옮긴다. `info_bar_close()` |
| `info_bar_element.cpp` 43~57행 | 심각도 낱말 넷 | 옮긴다. `severity_name(severity)` |
| `split_button_element.cpp` 28행, 169행 | 접미사 " 옵션"을 호출부가 이어 붙임 | 옮긴다. `split_button_arrow_name(body)`가 어순까지 가진다(결정 2) |
| `zoom_view_element.cpp` 438·443·446행 | 축소·확대·맞춤 | 옮긴다. 칸 셋을 더한다(결정 6) |
| `theme_picker_element.h` 18·20·51행 | 공개 헤더의 한국어 기본값 | 옮긴다. 헤더는 비우고 생성자가 채운다(결정 3) |
| `combo_box_element.cpp` 164행 | 영어 "Loading suggestions" | 옮긴다. 한국어로 바꾸고 칸을 더한다(결정 5) |
| `src/theme/ui_theme.cpp` 376행 | 시스템 강조색의 라벨 "시스템" | 옮겼다. 표가 아래 층(`src/text`)에 서서 층이 뒤집히지 않는다(키 `system_accent_label`) |
| `assets/accents.json` 라벨 25개 | 빌드 때 생성되는 카탈로그 자료 | 옮겼다. 표가 아니라 카탈로그의 언어 맵으로 두고 `accent_label`로 고른다([흡수 문서](i18n-adoption-design.md) 결정 4) |
| `src/host/text_edit_menu.cpp` 25~30행 | 편집 메뉴 여섯 쌍 | 옮겼다. `bool korean`이 표 조회가 됐다(키 `text_edit_menu_*`, [흡수 문서](i18n-adoption-design.md) 결정 1) |
| 캡션·대화 상자 닫기·사이드바·탭 막대·이동 경로·트리 상태 줄·숫자 칸 증감과 지우기 툴팁·오류 글·명령 팔레트 글 | 앱이 주고 비면 없다 | 그대로 둔다(결정 4) |
| `commands.cpp` 키 이름, 디코드·플랫폼 진단 영어 글, `text_area_element.cpp` 544행 측정 견본 | 단축키 왕복 이름, 개발자용 진단, 글자 높이 재기 | 대상이 아니다 |

**기본값이 서는 자리.** 라이브러리가 스스로 화면이나 접근 tree에 글을 놓고 앱이 줄 config 칸이 있는 곳이다. 칸이 없으면 칸을 더한다. 제목·본문·동작 글처럼 앱이 아니면 만들 수 없는 글에는 기본값이 없다.

**빈 값 판정.** `std::u8string::empty()`뿐이다. 공백만 있는 글은 앱의 글이다. 판정은 글을 쓰는 자리에서 한다. 정보 막대·줌 단추·콤보 상자는 이름을 짓는 자리에서 `text_or_default`를 부르고, 테마 고르기는 생성자가 `config_`의 빈 칸을 채운다. 분할 버튼은 같은 판정(`empty()`)을 하되 기본 이름이 문자열을 짓는 함수라 앱 이름이 비었을 때만 `split_button_arrow_name`을 부른다. `labels`는 칸마다 판정해 하나만 덮어도 된다.

**언어.** OS 언어를 읽지 않는다. 기본 문구는 한국어이고 앱이 `set_text_languages`로 정하면 그 언어다. 앱이 정하지 않았을 때만 편집 메뉴(Android)가 OS 언어를 따른다([흡수 문서](i18n-adoption-design.md) 결정 1).

**접근 이름과 화면 글.** 줌 단추와 테마 카드는 화면 글이 접근 이름이다. 칸은 하나(`*_label`)이고 요소가 둘 다 세운다. 이 기능은 접근 전용 이름 칸을 더하지 않는다.

**글이 길어질 때.** 영어처럼 한국어보다 긴 글은 각 요소의 지금 규칙을 따른다. 줌 단추 폭은 56 논리 픽셀이 기준이고(좁은 슬롯에서는 비율로 준다) 넘치는 글은 `draw_text_within`이 줄인다. 폭을 글에 맞춰 늘리지 않는다.

배율·테마·고대비·움직임 줄이기와 입력·초점에는 닿지 않는다. 앱 글이 길 때는 위의 글 길이 규칙만 걸린다.

## 결정

**1. 헤더의 모양.** 낱말마다 함수 하나다. 언어를 고르는 일이 `default_text.cpp`의 몸통에만 있어 호출부가 언어를 모르고, 인자가 있는 문구(심각도, 분할 버튼 이름, 별점의 값 글)도 같은 모양으로 선다. 낱말 하나를 더하면 표의 키와 함께 선언과 정의를 고친다.

**2. 어순이 박힌 분할 버튼 이름.** 헤더의 `split_button_arrow_name(본체 이름)`이 문장을 짓는다. 어순이 표의 문장(`{label} 옵션`) 한 곳에만 있고 호출부는 어순을 모른다. 본체 이름이 비면 앞 공백이 든 " 옵션"이 나온다.

**3. 빈 값과 공개 헤더의 기본값.** 공개 헤더는 빈 값이고 생성자가 빈 칸을 기본 문구로 채운다. 기본 문구가 공개 헤더에 남지 않고 정보 막대·분할 버튼의 `std::u8string` 칸과 규칙이 같다. 그래서 비움과 "앱이 일부러 빈 글을 준 것"을 가를 수 없다. 이름 없는 radio_group은 접근성 결함이라 지원하지 않는다.

**4. 앱이 주는 기존 자리에 기본값을 소급하는가.** 소급하지 않는다. 캡션·대화 상자 닫기·탭 막대·숫자 칸의 "비면 없다"가 계약이기 때문이다. 탭 막대의 앞·뒤 단추는 이름이 비면 접근 tree에서 빠지고([tab_bar_element.h](../include/luil/ui/tab_bar_element.h)의 `step_back_tooltip` 주석), 숫자 칸의 오류 글도 앱의 번역이다([number-input-design.md](number-input-design.md)). 앱이 주지 않은 대화 상자 닫기는 이름 없는 단추로 남는다. 새 요소가 이런 단추를 가지면 그 요소가 자기 층에서 기본값을 채워 내려보낸다.

**5. 콤보 상자의 영어 로딩 이름.** 다른 낱말처럼 기본 문구로 옮기고 `loading_name` 칸으로 덮는다. 영어로 박아 두면 정책에 예외가 남고 덮을 길이 없으며, 기본 없이 칸만 두면 진행 표시가 이름 없이 선다. 화면에는 그려지지 않는 이름이다.

**6. 칸 이름과 줌 단추의 칸.** 접미사로 쓰임을 가른다. `_label`은 화면 글이자 이름, `_name`은 읽히기만 하는 글, `_tooltip`은 글리프 단추의 툴팁이자 이름이다. 화면 글과 접근 이름이 같은 낱말이면 칸 하나다. 줌 단추는 다른 요소처럼 `zoom_controls_config` 끝에 `decrease_label`·`increase_label`·`fit_label`을 평평하게 둔다. 화면 글과 접근 이름이 갈려야 하는 단추(화면은 "−", 이름은 "축소")는 아직 못 한다. 필요가 생긴 단추에만 `*_name` 칸을 더하고 비면 `*_label`을 따른다.

## 플랫폼

모두 플랫폼을 모르는 core의 요소라 두 백엔드가 같은 코드를 쓴다. `win32_window.cpp`와 `android_app.cpp`를 건드리지 않는다.

**Win32.** 접근 이름은 각 요소의 `accessibility().name`에서 UIA Name으로 간다. 줌 단추는 글이 곧 이름이다. Windows 표시 언어는 읽지 않는다.

**Android.** Java 소스는 0줄이다. JNI도 unsupported도 없다.

- 접근 이름은 Android에서 소비되지 않는다([number-input-design.md](number-input-design.md)와 같은 까닭). 폰에 보이는 것은 줌 단추 글과 테마 카드 낱말이다.
- 앱이 언어를 정하지 않으면 영어 폰에서도 이 낱말들은 한국어다. 편집 메뉴만 OS 언어를 따라 영어로 나온다. 한국어 기본 정책의 남은 어긋남이고 앱이 `set_text_languages`로 언어를 정하면 풀린다.

## 다른 기능과의 관계

**새 요소가 따를 규칙.** 이 문서가 세운다.

- 칸 이름은 쓰임으로 가른다. `*_label`은 화면에 보이고 접근 이름도 되는 글, `*_name`은 읽히기만 하는 글, `*_tooltip`은 글리프 단추의 툴팁이자 이름이다. 화면 글과 접근 이름이 같은 낱말이면 칸 하나로 받고 요소가 둘 다 세운다(결정 6). 새 칸은 구조체 끝에 더한다.
- 기본값이 서는 자리와 빈 값 판정(`empty()`뿐)은 위 규칙을 따른다. 칸 주석에 "비면 기본 문구(…)"로 낱말을 적고 공개 헤더에는 한국어 값을 두지 않는다.
- 소스와 공개 헤더의 코드 줄에 한국어 문자열 리터럴을 두지 않는다. 기본 문구가 필요하면 문자열 표(`assets/strings`)에 키를 더하고 이 헤더에 함수를 더한다. 이름은 `<요소>_<부품>`이고, 여러 요소가 같은 낱말 집합을 쓰면 낱말 이름(`severity_name`)으로 둔다. 같은 한국어 낱말이라도 쓰임이 다르면 함수를 따로 둔다. 번역이 갈릴 수 있어서다.
- 수·이름이 끼는 문장은 인자를 받는 함수로 둔다. 어순은 표의 문장에만 있다. 앱이 통째로 바꾸게 하려면 `std::function<std::u8string(…)>` 칸을 더하고, 비면 헤더 함수를 쓴다.
- 접근 이름 조각을 공백으로 잇는 것(심각도 낱말, 제목, 본문)은 어순 문장이 아니라 호출부에 둔다. 정보 막대의 `accessibility()`와 msg_box 호출부가 그 자리다.
- 앱이 아니면 만들 수 없는 글(제목, 본문, 동작 글, 후보 라벨)은 기본값 없이 앱이 준다.

**이 헤더를 쓰는 요소.**

- **msg_box**([확인 대화 상자](message-box-design.md)). 표준 단추 helper 넷(확인·취소·예·아니요)이 `message_box_ok_label`·`message_box_cancel_label`·`message_box_yes_label`·`message_box_no_label`을 쓰고, 심각도 낱말은 `severity_name`을 쓴다.
- **rating**([별점](rating-design.md)). 접근 이름은 `rating_name()`(별점), 값 글("3 / 5" 꼴)은 값과 최댓값을 받는 `rating_value_name`이다. 앱은 `std::function` 칸 `value_name`으로 덮는다.
- **undo_stack**([실행 취소](undo-stack-design.md)). `make_undo_commands`가 앱 글이 비었을 때 `undo_command_undo()`(실행 취소)·`undo_command_redo()`(다시 실행)를 쓴다. 걸음 이름을 잇는 문장은 앱 몫이다.
- **ink.** 캔버스의 기본 이름은 `ink_canvas_name()`(잉크 캔버스), 획 수 요약(획 N개)은 `ink_canvas_summary(count)`다. 요약은 수가 끼는 문장이라 `std::u8string`을 돌려주고 복수형은 표가 고른다. 앱이 덮는 칸은 `ink_canvas_config`의 `access_name`과 `access_summary`다.
- **rich_edit**([서식 있는 글 편집](rich-edit-design.md)). 서식 명령표(`make_rich_text_commands`)의 기본 이름 여섯은 `rich_text_*` 함수다. 앱이 덮는 칸은 `rich_text_command_labels`이고 빈 칸만 기본 이름을 쓴다(`text_or_default`).

**문자열 표.** 함수 이름이 표의 키 이름이다. 인자가 있는 문구는 자리 값 문장이다. 편집 메뉴와 시스템 강조색 라벨, 화면 읽기에만 내는 낱말(`accessibility_`로 시작하는 키 — 상태와 동작의 이름)은 같은 표에 있고 함수가 없다. 강조색 이름은 카탈로그(`assets/accents.json`)의 언어 맵에 있다. 차트 문구는 이 표가 아니라 `chart_text`의 몫이다(차트 라이브러리 결정 L4).

## 확인

- [default_text_tests.cpp](../tests/default_text_tests.cpp)(core): 기본 낱말이 비어 있지 않은 한국어인 것, `text_or_default`가 빈 글만 기본 문구로 바꾸는 것(공백만 있는 글은 앱의 글이다), 인자가 있는 문구의 글, 언어를 바꾸면 낱말과 문장이 따라가는 것.
- [zoom_view_tests.cpp](../tests/zoom_view_tests.cpp)·[theme_picker_tests.cpp](../tests/theme_picker_tests.cpp)·[combo_box_element_tests.cpp](../tests/combo_box_element_tests.cpp): 요소가 기본 이름을 내고 칸마다 따로 덮이는 것. 공개 config의 `name`·`labels`가 비어 있는 것.
- [info_bar_element_tests.cpp](../tests/info_bar_element_tests.cpp)·[accessibility_tests.cpp](../tests/accessibility_tests.cpp): 정보 막대의 심각도 낱말과 닫기 이름, 분할 버튼의 화살표 이름.
- `luil_default_text`([verify_default_text.cmake](../cmake/verify_default_text.cmake)): `src`와 `include`의 코드 줄에 한글이 없는지 본다. 기본 문구를 표 밖에 박는 것을 막는다.
  - 주석은 `//`만 본다. 한글 판정은 UTF-8 바이트 범위로 하므로 `·`나 `…` 같은 다른 비ASCII 글자는 걸리지 않는다. 문자열이 아닌 코드 줄의 한글도 위반이다.
  - 예외는 `text_area_element.cpp`의 측정 견본 리터럴 하나다. 리터럴을 그대로 적은 허용이라 그 파일에 둘째 한글 리터럴이 늘면 위반으로 남는다.
- 데모의 확대 보기 페이지는 줌 단추 글을 `Out`·`In`·`Fit`으로 바꿔 보인다. 줌 단추 폭이 56dp로 정해져 있어 `Zoom out`은 잘릴 수 있으므로 세 글자 안팎으로 둔다.

## 범위 밖

- 기본값을 영어로 하거나 OS 언어를 따르는 정책.
- 숫자·날짜의 OS 서식. 한국어 기본 날짜 문구("2026년 11월 3일")는 문자열 표의 문장이다([달력 날짜 계산과 문구](calendar-date-design.md)).
- 앱이 주는 기존 칸에 기본값을 켜는 일(결정 4).
- 회전 단추. `zoom_controls_element`의 자식 구성은 그대로다.
- 접근 이름과 화면 글이 갈리는 단추의 `*_name` 칸. 필요가 생긴 단추에서 더한다.
- 디코드·플랫폼 진단 글, 단축키 키 이름의 현지화.
