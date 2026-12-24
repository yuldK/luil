# 날짜 고르기

사용자가 닫힌 날짜 칸을 눌러 칸 아래 달력 popup에서 날짜 하나를 고르거나, 화면에 놓인 인라인 달력에서 고른다. 값은 앱이 드는 `std::optional<std::chrono::year_month_day>`이고, 키보드 커서(곧 보이는 달)도 앱 상태다. 날은 `select`, 커서는 `move_to` 절대 메시지로만 바뀐다. 공개 형식은 [calendar_element.h](../include/luil/ui/calendar_element.h)의 `calendar_config`·`calendar_text`·`calendar_element`·`date_field_config`·`date_field_element`, [date_picker_popup.h](../include/luil/app/date_picker_popup.h)의 `make_date_picker_popup`이다. 날짜 계산(42칸 격자, 달 이동의 말일 접기, 범위, 시작 커서)과 기본 문구·지역은 [calendar_date.h](../include/luil/ui/calendar_date.h)와 [달력 날짜 계산과 문구](calendar-date-design.md)로 나눴다.

닫힌 칸과 popup은 [분할 버튼](split-button-design.md)의 "필드 popup 열림 규약"을, popup 초점은 [색 고르기](color-picker-design.md) 결정 3을, 기본 이름은 [기본 문구](default-text-design.md)의 헤더를 따른다. 날짜는 칸에 글로 쳐 넣지 않는다.

## 문제

- 날짜 형과 계산이 없다. `include`·`src`에 `year_month_day`·`weekday`·`sys_days`를 쓰는 곳이 없다. 표준 형은 두 툴체인에 있다(NDK 27.3의 libc++ `__chrono/year_month_day.h`·`weekday.h`·`calendar.h`).
- 달력 본체가 없다. 닫힌 칸의 선례는 라벨과 화살표만 그리고 목록은 앱이 popup에 싣는 `dropdown_element`([dropdown_element.h](../include/luil/ui/dropdown_element.h) 34~36행)와 `color_field_element`다. 42칸 격자, 머리 줄, 키, 접근 이름은 앱 몫이다.
- 두 축 초점 이동이 없다. 묶음 화살표는 구성원을 차례로만 돈다. `both` 축도 네 화살표를 같은 차례 이동으로 받는다([ui_interaction.cpp](../src/ui/ui_interaction.cpp) 4471행, 4492~4497행). 한 주(7칸) 이동은 controller가 하지 못한다. 가상 목록은 목록 하나를 자리로 두고 커서를 앱 상태로 둔다([virtual_list_element.h](../include/luil/ui/virtual_list_element.h) 351~353행).
- popup 초점은 앱이 옮긴다. 초점 요청은 `ui_popup::id`를 표면으로 받고([ui_frame.h](../include/luil/app/ui_frame.h)의 `focus_request::surface`), 다른 표면으로 옮긴 초점은 떠남으로 치지 않으며(ui_interaction.cpp 4708~4712행), 초점 element가 tree에서 사라지면 지울 뿐이다(4522~4528행).
- Android 시스템 날짜 대화(`DatePickerDialog`)는 콜백 인터페이스(`OnDateSetListener`) 구현이 필요해 Java 0줄로 부르지 못한다.

## 공개 형식

```cpp
// include/luil/ui/calendar_element.h (치수는 논리 픽셀)
inline constexpr float calendar_cell_size { 32.0f };  // 날 칸과 머리 단추의 한 변
inline constexpr float calendar_weekday_height { 24.0f };

struct calendar_text  // 칸마다 비면 기본 문구다 (calendar-date-design.md)
{
    std::u8string name {}, previous_month {}, next_month {}, today {}, unavailable {};
    std::array<std::u8string, 7> weekdays {};  // 일요일부터 (`weekday::c_encoding` 순)
    std::function<std::u8string(std::chrono::year_month)> month_title {};  // "2026년 11월"
    std::function<std::u8string(std::chrono::year_month_day)> day_name {};  // "2026년 11월 3일 화요일"
};
struct calendar_config
{
    std::u8string owner {};
    std::optional<std::chrono::year_month_day> value {};  // 고른 날. 앱 상태다
    std::chrono::year_month_day cursor {};  // 키보드 커서이자 보이는 달. 앱 상태다 (결정 2)
    std::optional<std::chrono::year_month_day> today {};  // 앱이 준다. 비면 오늘 표시가 없다
    calendar_bounds bounds {};  // 최소·최대 (calendar_date.h)
    std::function<bool(std::chrono::year_month_day)> available {};  // 고를 수 있는 날인가. 비면 범위 안 모두 (결정 6)
    std::chrono::weekday first_day { std::chrono::Sunday };
    std::function<input_action(std::chrono::year_month_day)> select {};  // 없으면 표시 전용
    std::function<input_action(std::chrono::year_month_day)> move_to {};  // 없으면 키·이전·다음 단추가 없다
    float cell_size { 0.0f };  // 0이면 32. 터치 앱이 올린다
    calendar_text text {};
    std::function<input_action(std::chrono::year_month_day)> turn_month {};  // 이전·다음 단추. 비면 move_to (결정 8)
};
class calendar_element final : public ui_element
{
public:
    explicit calendar_element(calendar_config config);
    [[nodiscard]] static size_f size_for(const calendar_config& config) noexcept;  // 폭 7칸, 높이 머리 줄 + 요일 줄 + 6주
    [[nodiscard]] static ui_element_id day_id(std::u8string_view owner, std::chrono::year_month_day day);  // 초점 요청의 대상
    [[nodiscard]] std::chrono::year_month_day cursor() const noexcept;  // ok()·범위로 다듬은 커서
    void arrange(const arrange_context& context) override;
    void draw(draw_context& context, const interaction_snapshot& interaction) const override;
    [[nodiscard]] access_info accessibility() const override;
};

struct date_field_config
{
    std::u8string owner {};
    std::optional<std::chrono::year_month_day> value {};
    bool open { false };  // popup이 떠 있는지는 앱 상태다
    std::function<input_action(bool open)> set_open {};
    std::function<std::u8string(std::chrono::year_month_day)> format {};  // 비면 기본 문구 ("2026년 11월 3일")
    std::u8string placeholder {}, name {};  // 비면 기본 문구 (날짜 선택, 날짜)
};
class date_field_element final : public ui_element  // 높이는 dropdown_height(28)
{
public:
    explicit date_field_element(date_field_config config);
    void arrange(const arrange_context& context) override;
    void draw(draw_context& context, const interaction_snapshot& interaction) const override;
    [[nodiscard]] access_info accessibility() const override;
    [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override;
};

// include/luil/app/date_picker_popup.h (make_color_picker_popup과 같은 꼴, 정의는 src/host/date_picker_popup.cpp)
inline constexpr float date_picker_popup_padding { 8.0f };
struct date_picker_popup_config
{
    std::u8string id {}, anchor {};
    float scale { 1.0f };
    field_popup_anchor below {};
    std::function<input_action(popup_dismiss_reason)> dismiss {};
    std::optional<popup_corner> corner {};
};
[[nodiscard]] ui_popup make_date_picker_popup(calendar_config calendar, date_picker_popup_config popup);

// include/luil/ui/ui_element_id.h, end_of_library_kinds 바로 위 (menu_bar_item 뒤)
calendar, calendar_nav, calendar_grid, calendar_day, date_field,
```

## 규칙

**구성.** root(`calendar`)가 머리 줄의 달 제목과 요일 줄을 그리고 `draw_children`을 부른다. 자식은 이전 달·다음 달 단추(`calendar_nav`, owner는 `owner`, U+001F, `prev`·`next`), 격자(`calendar_grid`, owner는 `owner`), 날 칸 42개(`calendar_day`, owner는 `owner`, U+001F, ISO 날짜 `2026-11-03`)다. 머리 줄은 단추, 가운데 제목, 단추다. 격자는 `calendar_month_grid(커서의 달, first_day)`의 6주×7일이다. 크기는 논리 상수의 합이고 자리가 넓으면 왼쪽 위에 붙인다. 비활성은 앱이 root에 거는 `set_enabled(false)`이고 자식이 arrange에서 따라간다(별점 결정 12).

**값과 메시지.**

- 보이는 달은 커서의 달이다. 상태가 하나라 이전·다음 단추도 커서를 옮긴다. 열 때 앱은 커서를 `calendar_start_cursor(value, today, bounds)`로 둔다(값, 없으면 오늘, 범위로 접음).
- `move_to(날)`은 키와 커서가 아닌 날의 클릭이 낸다. 목표는 `calendar_moved`로 정하고 범위로 접는다. build 때의 커서(`ok()`·범위로 다듬은 `cursor()`)에서 센 절대 값이고 커서와 같으면 빈 목록이다. 한 frame 안에 키 둘이 오면 둘째가 같은 목표를 내 한 걸음을 잃는다(가상 목록 `move_cursor`와 같다). 이전·다음 단추는 `turn_month`(비면 `move_to`)를 낸다(결정 8).
- `select(날)`은 날 칸 클릭·탭, Enter·Space(초점 날의 클릭, `process_activation_key` 4201행), UIA Select가 낸다. 커서가 아닌 날의 클릭은 `move_to(날)` 다음 `select(날)`이다(결정 9). 고를 수 없는 날과 범위 밖의 날에는 클릭 액션이 없다. 다른 달의 날도 칸이고 고를 수 있다. 커서가 그 날로 가면 보이는 달이 바뀐다.

**키.** 격자의 `set_key_handler`가 받는다. 초점 날에는 처리기가 없어 조상 전파(`process_handler_key`, 3610행)의 첫 자리가 격자다.

| 키 | 커서 |
| --- | --- |
| ←·→ | 하루 앞·뒤 |
| ↑·↓ | 한 주 앞·뒤 |
| PageUp·PageDown | 한 달 앞·뒤. 날은 그 달 끝으로 접는다(1월 31일에서 2월 28·29일) |
| Shift+PageUp·PageDown | 한 해 앞·뒤(2월 29일에서 2월 28일) |
| Home·End | 그 달 첫날·끝날 (결정 5) |
| Enter·Space | 고르기(초점 날의 클릭) |

- 날 칸은 `key_step_target`을 쓰지 않는다. 값 단계(`process_step_key`, 4382행)는 초점 element의 것만 보고 묶음 단계도 날 칸에는 없어 화살표가 처리기까지 온다. 색 판의 두 축 조합을 쓰지 않는 까닭은 초점이 판(값 하나)이 아니라 날 칸마다 서기 때문이다(결정 2).
- Ctrl·Alt·Meta를 든 키는 `std::nullopt`라 앱 단축키로 흐른다. Shift는 PageUp·PageDown에서만 뜻이 있다. 범위 끝에서 더 갈 곳이 없으면 빈 목록으로 삼킨다. 고를 수 없는 날의 Enter도 빈 목록이라 기본 단추로 가지 않는다.
- 이전·다음 단추는 `turn_month(커서 ± 한 달)`이고 그 달 전체가 범위 밖이면 비활성이다. 앱이 초점 요청을 싣지 않아 누른 뒤 초점은 단추에 남는다(결정 8). 단추가 비활성이 되면 초점은 지워진다.
- Tab 자리는 이전 달, 다음 달, 커서 날 순(그리기 순서)이다. 커서 날만 `set_tab_stop(true)`이고 나머지 날은 거짓이다. popup에서는 Tab이 popup tree 안에서 끝에서 처음으로 돈다(`move_focus`, 4245행). 자리가 아닌 날은 `set_pointer_focus_target(커서 날)`이라 누르면 초점이 커서 날에 선다. 고를 수 없는 날도 화살표 커서로 누름을 받아 뒤의 판까지 가 초점을 지우지 않는다.

**초점(결정 2).** 앱은 `move_to`를 처리할 때 커서를 옮기고 `focus_request { surface = 달력이 선 표면, target = day_id(owner, 새 커서) }`를 싣는다. 새 tree에서 그 날이 Tab 자리라 `focus_target_ready`([focus_request_tracker.cpp](../src/host/focus_request_tracker.cpp) 4~15행, 초점 가능·보임)가 선다. 커서가 다른 달로 넘어 옛 날 칸이 tree에서 빠지면 초점은 잠깐 지워졌다가 요청이 다시 세운다. 테는 `ui_tree::draw_focus_ring`이 초점 날에 두른다.

**접근성.**

- root는 `group`이고 이름은 `text.name`, 비면 기본 문구(달력)다. 격자는 `list`(선택 container, [accessibility.cpp](../src/ui/accessibility.cpp) 179~182행)이고 이름은 달 제목이다. 날 칸은 `list_item`이고 `selected = (날 == value)`, 이름은 `day_name`(비면 "2026년 11월 3일 화요일")에 오늘이면 ", 오늘", 고를 수 없으면 ", 고를 수 없음"을 잇는다(결정 4).
- UIA Select는 `plan_access_request`(78~86행)가 이미 고른 날이면 빈 목록, 아니면 클릭(`select`)이다. "42개 중 몇 번째"는 형제 차례다. 이전·다음 단추는 `button`, 이름과 툴팁은 기본 문구(이전 달·다음 달)다. 날짜 칸은 `combo_box`, 이름 기본(날짜), `expanded = open`, 값은 표시 글이다. expand·collapse는 `set_open(목표)`다.

**그리기·테마·고대비·배율.**

- 고른 날은 `accent` 채움과 `accent_foreground` 글이다. 오늘은 `accent` 테 1.5px이고 고른 날이면 채움 안쪽에 `accent_foreground` 테를 더한다. 색 하나로만 가르지 않는다. 다른 달의 날은 `secondary_foreground`, 고를 수 없는 날과 범위 밖은 `disabled_foreground`다. hover는 `button_hover_background`다. 고대비 팔레트도 같은 역할을 채운다.
- 치수는 논리 픽셀이고 그릴 때 배율을 곱한다. 크기가 글 폭을 재지 않는 상수의 합이라 메뉴 폭 계산(`menu_element::width_for`, 배율로 잰 글 폭)이 막은 잘림이 생기지 않는다. 대가로 앱이 준 긴 요일 이름이나 큰 글자 표에서 글이 칸보다 크면 말줄임한다. 움직임이 없다. 달 넘김 전환은 그리지 않아 움직임 줄이기와 무관하다.

**날짜 칸과 popup.**

- `date_field_element`는 `dropdown_element` 모양이다. 표시 글(값이 없으면 placeholder를 흐리게)과 `icon_calendar`를 그린다. 클릭은 `set_open(!open)`, 키는 `field_popup_key_handler(open, set_open, true)`, 열린 동안 root에 `set_focus_leave_action`을 단다. 글을 받지 않는다.
- `make_date_picker_popup`이 `size_for`에 여백을 더해 크기를 정하고, tree를 `scale`로 배치하고, `place_field_popup`으로 놓는다. 바탕 판이 여백의 누름을 흡수한다.
- 열 때 앱은 커서를 시작 커서로 두고 `focus_request { surface = popup id, target = day_id(owner, 커서) }`를 싣는다. 칸이 스스로 닫히지 않는다(4708~4712행).
- 닫는 계기는 분할 버튼 표 그대로이고 모든 계기에 닫는다. 글 칸이 없어 이동·활성 전환에 남기지 않는다. 날 고르기는 앱이 `select`를 처리하며 값을 바꾸고 닫는다(메뉴 `after_select`의 자리).
- Esc(`escape_key`)와 날 고르기로 닫을 때 앱이 칸으로 돌아오는 초점 요청을 한 번 더 싣는다. 다른 계기에서는 돌리지 않고 누른 자리가 초점을 가진다. Android host는 뒤로 가기도 `escape_key`로 넘기므로([android_app.cpp](../src/android/android_app.cpp) 1200행) 뒤로 가기로 닫아도 초점이 칸으로 돌아와 초점 테가 선다. host가 둘을 가르지 않아 터치에서 테를 감추지 못하는 한계로 둔다. 초안이 없다. 커서는 값이 아니어서 Esc·바깥 누름으로 닫으면 값은 그대로다. 색 고르기의 "닫을 때 16진 초안 확정"에 해당하는 일이 없다.
- 한 번에 하나만은 앱의 열린 필드 owner 하나(`open_popup_`)로 지킨다. 열린 동안 칸을 다시 누르면 [열린 popup 다시 누르기](menu-focus-fixes-design.md)의 X-4(`pointer_pressed_event::closed_popup`)가 닫는다. 칸이 `expanded`를 알리므로 따로 할 일은 없다.

## 결정

**N1-input.** 읽기 전용 칸이고 날짜는 달력으로만 고른다. 근거는 [색 고르기 결정 2](color-picker-design.md)와 [dropdown_element.h](../include/luil/ui/dropdown_element.h) 34~36행이다.

**N1-focus.** 열 때 초점을 달력 popup으로 옮기고 Esc·날 고르기로 닫을 때 칸으로 되돌리는 요청을 앱이 싣는다. controller를 고치지 않는다. 근거는 [색 고르기 결정 3](color-picker-design.md)과 [분할 버튼](split-button-design.md)의 popup 초점 규약이다.

**1. 시간 고르기.** 날짜만 고른다. popup에 글 칸이 없어 닫는 계기·IME·앱 편집 대상이 단순하고 크기가 날짜에 머문다. 날짜와 시각을 함께 받는 앱은 칸 곁에 [`time_picker_element`](../include/luil/ui/time_picker_element.h)를 따로 둔다([시·분 칸](selected-nodes.md)).

**2. 격자 안의 초점.** 날 칸마다 초점이 선다. 커서 날만 Tab 자리이고, 처리기가 `move_to`를 내면 앱이 커서를 옮기며 그 날로 초점 요청을 싣는다. 그래야 화면 읽기가 날마다 초점 이동을 듣고 테도 그 칸에 선다. 다음 날은 늘 지어진 칸이라 가상 목록과 달리 초점을 칸에 둘 수 있다. 대신 초점이 다음 게시에 서고 달을 넘을 때 잠깐 지워진다. 요청 번호와 표면이 앱 상태라 요청을 짓는 helper는 없고 앱이 `day_id`로 대상을 짓는다.

**3. 보기 단계.** 일 보기만 둔다. 월·연 보기는 보기마다 격자·키·접근 이름이 따로 필요하다. 한 해는 Shift+PageUp·PageDown이고, 수십 해 떨어진 날은 키를 여러 번 친다. `bounds`로 시작 커서를 가깝게 두는 것은 앱 몫이다.

**4. 격자의 접근 역할.** 격자는 `list`, 날은 `list_item`이라 Selection·SelectionItem 패턴이 그대로 선다. UIA provider의 Grid·Table 패턴은 표(`table_element`)에만 서므로 달력의 행·열은 보조 기술이 모른다. 요일은 날 이름에 든다.

**5. Home·End.** 달의 첫날·끝날이다. 한 달의 끝에 한 번에 닿고, 주 끝은 ←→ 여섯 번 안이다. WAI-ARIA 날짜 고르기 예(주의 처음·끝)와 다르다.

**6. 고를 수 없는 날.** 커서가 서되 고르지 못한다. 화살표가 건너뛸 탐색이 없고, 사용자가 막힌 날임을 이름으로 듣는다. 칸을 비활성으로 두면 초점이 지워지므로 활성으로 두고 그리기와 이름으로만 알린다. Enter는 빈 목록이다.

**7. 터치의 달 넘기기.** 이전·다음 단추만 둔다. 격자 위 가로 쓸기는 가로로 흘리는 창 안에서 스크롤과 다툰다. 터치에서도 달마다 단추를 누른다.

**8. 이전·다음 단추의 메시지.** 단추는 `turn_month`를 내고 비면 `move_to`다. 앱은 `move_to`마다 날로 초점 요청을 싣는데, 단추까지 그러면 초점이 단추를 떠나 달을 거듭 넘기지 못한다. `turn_month`에서는 커서만 옮기고 초점 요청을 싣지 않는다. 비워 두면 단추를 누를 때 초점이 날로 간다.

**9. 커서가 아닌 날의 클릭.** 클릭이 `move_to(날)` 다음 `select(날)`을 낸다. 그 날은 Tab 자리가 아니라 누름의 초점은 커서 날에 서고, 앱이 `move_to`의 초점 요청으로 누른 날에 세운다. 그래서 앱 규칙이 "`move_to`는 커서와 초점, `select`는 값" 하나다. popup에서는 `select`의 칸 되돌림 요청이 나중이라 이긴다.

## 플랫폼

**Win32.** `win32_window.cpp`·`window_surface.cpp`·`uia_provider.cpp`·`accessibility.h`를 고치지 않는다. UIA는 날짜 칸에 ExpandCollapse와 Value, 격자에 Selection, 날에 SelectionItem, 단추에 Invoke를 낸다. 초점은 논리 초점이고(`GetFocus`, uia_provider.cpp 862~880행) popup 안 날의 FocusChanged도 같은 길이다. popup은 활성화를 받지 않는 창이라 키는 앵커 창에서 오고 논리 초점이 popup tree로 보낸다.

**Android.** Java 소스는 0줄이다. 코어 요소와 overlay라 JNI도 unsupported도 없다. 시스템 날짜 대화는 Java 콜백 구현이 필요해 쓰지 않고 같은 요소를 그린다. 초점 요청은 overlay tree에서 이행한다([android_app.cpp](../src/android/android_app.cpp) 1426~1442행). 탭은 클릭이고 터치 앱은 `cell_size`를 44 안팎으로 올린다(7칸과 여백이 좁은 폰 폭에 들어간다). 글 칸이 없어 소프트 키보드가 뜨지 않는다. Android의 luil에는 접근성 계층이 없다. 접근성 규칙은 Win32 UIA 기준이다.

## 확인

- 날짜 계산과 기본 문구의 test는 [달력 날짜 계산과 문구](calendar-date-design.md)에 있다.
- [calendar_element_tests.cpp](../tests/calendar_element_tests.cpp): 자식 id와 owner, 표의 키마다 `move_to` 목표와 범위 끝의 빈 목록, 커서 날만 Tab 자리인 것, 클릭의 `move_to`·`select` 차례, 고를 수 없는 날, 이전·다음 단추의 `turn_month`.
- [date_field_element_tests.cpp](../tests/date_field_element_tests.cpp): 날짜 칸을 여닫는 키와 클릭, 표시 글, 열린 칸을 다시 누르면 닫히는 것, popup의 크기와 자리.
- [accessibility_tests.cpp](../tests/accessibility_tests.cpp)와 [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp): 접근성 tree 모양, 오늘·고를 수 없음 꼬리, 날짜 칸 Expand와 날 Select.
- [raster_draw_tests.cpp](../tests/raster_draw_tests.cpp): 고른 날 채움과 오늘 테가 겹칠 때의 안쪽 테를 팔레트마다 본다. 글꼴을 싣지 않아 숫자 색은 보지 않는다.
- [demo_gallery_tests.cpp](../tests/demo_gallery_tests.cpp)와 [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 앱 몫의 초점 요청이다. 열 때와 `move_to` 뒤에는 커서 날로, Esc와 날 고르기로 닫을 때는 칸으로 내고 다른 계기에서는 내지 않는다. 데모는 오늘을 시작할 때 한 번 읽어 page에 주고 test는 고정 날을 준다.
- 라이브러리 kind의 숫자는 kind가 늘면 바뀌므로 test와 UIA 스크립트에 박지 않는다.

## 범위 밖

- 달력 popup 안의 시·분 고르기(결정 1, `time_picker_element`가 따로 있다), 월·연 보기(결정 3), 터치 쓸기(결정 7).
- 기간 고르기(시작과 끝), 여러 날 고르기, 주 번호.
- 날짜를 글로 쳐 넣는 칸(N1-input). 앱이 칸을 따로 둔다.
- 달 넘김 전환 움직임.
- OS 날짜 서식. 첫 요일 질의는 [흡수 문서](i18n-adoption-design.md).
- Android 접근성 계층.
