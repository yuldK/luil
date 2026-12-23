# 분할 버튼

기본 동작 단추와 펼침 메뉴를 한 버튼에 담는다. 본체를 누르면 그 동작이 나가고, 오른쪽 화살표를 누르면 메뉴가 열린다. 본체 동작이 없으면 버튼 전체가 메뉴를 여는 드롭다운 단추가 된다. 공개 형식은 [split_button_element.h](../include/luil/ui/split_button_element.h)의 `split_button_config`·`split_button_element`다.

이 문서는 닫힌 필드 하나가 앵커 popup 하나를 여닫는 규약도 세운다. 공통 부분은 [field_popup.h](../include/luil/ui/field_popup.h)의 `place_field_popup`·`field_popup_key_handler`로 올리고, 규약은 "필드 popup 열림 규약" 절에 모았다. 날짜 칸, 색 고르개가 이것을 따르고 메뉴 막대는 여는 키와 항목 사이 이동만 달리 정한다.

## 문제

앱이 분할 버튼을 만들려면 글자 버튼과 화살표 버튼을 나란히 놓고 직접 이어야 한다.

- `text_button_element`는 자기 상자 전체를 둥글게 칠한다([dialog_elements.cpp](../src/ui/dialog_elements.cpp)). 두 버튼이 둥근 상자 하나로 보이게 하는 모서리와 구분선은 앱이 그린다.
- 누를 수 있으면 Tab 자리다(`ui_element::tab_stop`). 한 버튼이 Tab을 두 번 먹는다.
- 접근성이 막힌다. `invokable()`([uia_provider.cpp](../src/win32/uia_provider.cpp))은 `expanded`를 가진 요소의 Invoke를 내지 않는다. 한 노드에 Invoke와 ExpandCollapse를 함께 달 수 없다.
- 여닫는 규약이 필드마다 다르다. `dropdown_element`는 `set_open` 절대 메시지를 갖지만 키 처리기가 없다. `set_key_handler`를 쓰는 곳은 콤보·표·가상 목록뿐이고 Alt+↓와 F4를 받는 곳은 없다.
- 메뉴 자리는 앱이 계산한다. 데모는 build 때 필드 포인터를 남기고 `bounds()`를 배율로 나눠 쓴다([popups_page.cpp](../examples/demo/popups_page.cpp)). 두 host는 아래 공간이 모자라면 popup을 밀기만 한다(Win32 `popup_screen_position`, Android `update_overlays`). 위로 뒤집지 않아 메뉴가 필드를 덮는다.

## 공개 형식

```cpp
// include/luil/ui/split_button_element.h
inline constexpr float split_button_arrow_width { 28.0f };

struct split_button_config
{
    // 세 부분의 owner다.
    std::u8string owner {};
    // 본체의 글·아이콘·모양·기본 버튼·색 선택자다. `selected`는 쓰지 않고 `link`는 normal로 읽는다.
    text_button_config look {};
    // 본체를 누르면 낼 액션이다. 비어 있으면 본체가 없고 버튼 전체가 메뉴를 연다.
    ui_action invoke {};
    // 메뉴가 떠 있는지는 앱 상태다.
    bool open { false };
    // 메뉴를 이 상태로 하라는 절대 메시지다. 없으면 화살표가 눌리지 않고 보조 기술이 열지 못한다.
    std::function<input_action(bool open)> set_open {};
    bool enabled { true };
    // 거짓이면 본체만 막는다. 메뉴는 그대로 열린다.
    bool invoke_enabled { true };
    // 본체의 툴팁이다. 본체 글이 없으면 접근 이름의 대신도 된다. 본체가 없으면 버튼 전체의 툴팁이다.
    std::u8string tooltip {};
    // 화살표의 접근 이름이다. 이름이 비면 본체 글 뒤에 기본 문구(" 옵션")를 붙인다.
    std::u8string arrow_name {};
    // 화살표의 툴팁이다. 본체가 없을 때는 비어 있으면 `tooltip`을 쓴다.
    std::u8string arrow_tooltip {};
    float arrow_width { split_button_arrow_width };
};

class split_button_element final : public ui_element
{
public:
    explicit split_button_element(split_button_config config);
    // arrange·draw는 두 절반의 자리와 한 상자 그리기를 맡는다.
    [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;
};
```

```cpp
// include/luil/ui/field_popup.h
enum class field_popup_alignment { start, end };

struct field_popup_anchor
{
    rect_f field {};  // 필드의 자리. element의 bounds()와 같은 좌표(물리 픽셀)
    rect_f limit {};  // popup이 들어갈 영역. 보통 앵커 표면의 client 사각형
    float gap { 2.0f };  // 논리 픽셀
    field_popup_alignment alignment { field_popup_alignment::start };
};

struct field_popup_position
{
    float x { 0.0f };  // ui_popup::x·y에 그대로 넣는 논리 픽셀
    float y { 0.0f };
    bool above { false };
};

[[nodiscard]] field_popup_position place_field_popup(const field_popup_anchor& anchor, size_f size, float scale) noexcept;  // size: 논리 픽셀(make_menu_popup이 잰 폭·높이)
[[nodiscard]] key_handler field_popup_key_handler(bool open, std::function<input_action(bool open)> set_open, bool down_opens);
```

`menu_popup_config`([menu_popup.h](../include/luil/app/menu_popup.h))에는 `std::optional<field_popup_anchor> below`를 더한다. 값이 있으면 `make_menu_popup`이 메뉴 크기를 잰 뒤 `x`·`y`를 정한다. 폭을 스스로 재는 곳이 거기라 앱이 같은 식을 되풀이하지 않는다.

```cpp
// surface는 앵커 표면의 client 사각형(물리 픽셀)이다.
luil::menu_popup_config popup {};
popup.id = u8"save-menu";
popup.scale = scale;
popup.below = luil::field_popup_anchor { .field = split_->bounds(), .limit = surface };
popup.dismiss = [](const luil::popup_dismiss_reason) { return luil::make_app_action(save_menu_intent { false }); };
menu.after_select = luil::make_message_action(save_menu_intent { false });
popups.push_back(luil::make_menu_popup(std::move(menu), std::move(popup)));
```

## 규칙

**구성.** root(`split_button`)는 구조일 뿐이고 자식이 둘이다. 본체(`split_button_body`)와 화살표(`split_button_arrow`)다. owner는 셋 다 `config.owner`이고 kind가 달라 id가 겹치지 않는다. `invoke`가 없으면 화살표 하나만 서고 글도 그린다. `look.default_button`이면 본체가 Enter의 기본 대상이다. kind 셋은 `ui_element_id.h`의 `end_of_library_kinds` 바로 위에 더한다.

**자리와 그리기.**

- 폭과 높이는 슬롯이다. `preferred_size`는 본체 내용(`text_button`과 같은 식)에 `arrow_width`를 더하고 높이는 스타일의 `control_height`(데스크톱 28)다. 치수는 논리 픽셀이고 그릴 때 배율을 곱한다. 좁으면 본체 글을 말줄임하고 화살표 폭은 줄이지 않는다.
- 상자는 `control_corner_radius`의 둥근 사각형 하나다. 두 절반은 그 모양으로 자른 사각형이라 바깥 모서리만 둥글고 안쪽 가장자리는 곧다. 구분선은 화살표 왼쪽 가장자리의 1 논리 픽셀 세로선이다. 화살표 자리 안에 있어 눌리지 않는 틈이 없다.
- 채움 종류는 `text_button_fill_for(look, enabled)`가 정한다. 그 종류를 색으로 옮기는 판정은 `dialog_elements.cpp`의 draw에서 `text_button_background(fill, state, palette)`로 꺼내 두 곳이 쓴다. 글 색(`text_button_label_color`)과 아이콘·글을 한 덩어리로 놓는 그림(`draw_text_button_label`)도 같은 이유로 함께 꺼냈다. 셋은 비공개 헤더 `src/ui/text_button_paint.h`에 선언하고 동작은 그대로다(기존 raster test가 지킨다). 두 절반이 hover·눌림을 따로 가지고, `look.fill`·`label_color`는 둘에 같이 걸린다.
- 채움 종류는 상자 하나에 하나다. Enter의 대상인 본체가 꺼졌으면(`invoke_enabled`가 거짓) `default_button`이어도 어느 절반도 강조색으로 채우지 않는다. 본체가 없으면 `default_button`은 읽지 않는다.
- 상자는 둥근 사각형 하나를 각 절반의 사각형으로 잘라 칠한다. 안티에일리어싱 없는 사각형 자르기라 이웃한 절반 사이에 틈도 겹침도 없다. 바탕과 구분선은 root가, 글과 chevron은 각 절반이 그린다.
- 열린 동안 화살표는 눌림 바탕이고 chevron이 위를 가리킨다(`dropdown_element`와 같다). 포인터가 본체 위여도 둘은 따로 선다.
- 구분선과 chevron은 팔레트 역할색만 쓴다. 고대비가 따라온다. 움직임이 없어 움직임 줄이기와 무관하다.
- 초점 테는 초점이 선 절반을 두른다(`ui_tree::draw_focus_ring`). 안쪽 가장자리에도 둥근 테가 선다.

**초점과 Tab.** root에 `set_focus_group(focus_axis::horizontal)`와 `set_focus_entry(본체)`를 단다. Tab에서 한 자리이고 본체가 꺼졌으면 화살표가 자리다([focus-group-design.md](focus-group-design.md)). 비활성은 부모에서 이어지지 않으므로(`ui_element::enabled`) 두 절반에 `enabled`를 각각 건다.

**키.** 처리기는 두 절반에 각각 단다. 초점 element부터 root로 묻는 규칙이라([key-propagation-design.md](key-propagation-design.md)) 절반마다 ↓의 뜻을 달리 줄 수 있다.

| 키 | 초점 | 하는 일 |
| --- | --- | --- |
| Enter·Space | 본체 | `invoke`. 실행 키의 클릭 경로라 처리기가 필요 없다 |
| Enter·Space | 화살표 | `set_open(!open)`. 같은 경로다 |
| ↓ | 화살표 | `set_open(true)` |
| Alt+↓, F4 | 어느 쪽이든 | `set_open(true)` |
| ←·→ | 어느 쪽이든 | 다른 절반으로 옮기고 끝에서 돈다 |
| Home·End | 어느 쪽이든 | 본체·화살표로 간다 |

- 본체의 ↓는 앱으로 흐른다. 목록 안 버튼의 ↓까지 가로채지 않는다.
- Alt 조합은 값 단계·묶음 단계가 앱 단축키로 흘려보내므로 처리기 단계에서 받는다. Ctrl·Shift·Meta가 함께면 받지 않는다. Alt+F4는 시스템 몫이라 오지 않는다.
- 드롭다운 단추(본체 없음)는 한 절반이 Enter·Space·↓·Alt+↓·F4를 모두 받는다.
- 화살표에 초점이 있을 때의 Tab도 다음 자리로 간다. `move_focus`(`ui_interaction.cpp`)가 `ui_tree::focus_stop_of`로 그 자리를 접은 묶음의 대표에서 센다([menu-focus-fixes-design.md](menu-focus-fixes-design.md)의 X-3).

**접근성.** root는 `none`이라 접근 tree에서 접히고(`collect_access_children`) 두 절반이 형제로 선다.

- 본체: `button`, 이름은 `look.text`(글이 없으면 접근 이름), Invoke.
- 화살표: `button`, 이름은 `arrow_name`, `expanded = open`. `expanded`가 있어 Invoke는 빠지고 ExpandCollapse만 서며, `expand`·`collapse`는 `set_open(목표)`로 간다. 드롭다운 단추는 한 노드의 `button`에 `expanded`가 붙고 이름은 `look.text`다.
- `expanded` 변화는 기존 snapshot 비교가 이벤트로 알린다(`uia_provider.cpp`의 `before.expanded != after.expanded`).

## 필드 popup 열림 규약

닫힌 필드가 앵커 popup을 여는 요소(분할 버튼, `dropdown_element`, 날짜 칸, 색 고르개, 메뉴 막대)가 따른다. 새로 세우는 것은 열기 키 처리기와 popup 자리 helper다. 나머지는 `dropdown_element`와 `combo_box_element`에 이미 있는 것을 글로 모았다.

**상태와 메시지.**

1. 열림은 앱 상태다. 필드는 `open`을 받아 그리고 `expanded`로 알린다. popup은 `ui_frame::popups`에 실린 동안만 있다.
2. 여닫는 메시지는 절대 상태 하나다. `std::function<input_action(bool open)> set_open`이고 토글 메시지는 따로 두지 않는다. 클릭은 build 때의 `open` 반대를 담아 이 factory를 부르고, 접근성 expand·collapse는 목표를 담아 같은 factory를 부른다(`dropdown_element` 생성자와 `access_actions`). 같은 명령이 거듭 와도 결과가 같다.
3. 닫는 계기는 모두 `set_open(false)`다.

| 계기 | 오는 길 |
| --- | --- |
| 바깥 누름·휠·Esc·창 이동·크기 변경·활성 전환 | popup의 `dismiss` factory. 메뉴는 어느 계기에도 닫는다. 글을 치는 popup만 이동·활성 전환에 남긴다(데모 검색 드롭다운) |
| 항목 선택 | `menu_config::after_select` |
| 필드를 다시 누름 | 클릭이 누를 때의 `set_open(!open)`을 낸다(열려 있었으면 닫는다) |
| 보조 기술 | `collapse` |
| 키보드 초점이 필드를 떠남 | 열린 동안에만 root에 `set_focus_leave_action`을 단다(콤보와 같다) |

- Esc는 필드가 처리하지 않는다. 열린 popup이 Esc를 먼저 가져간다(`window_surface.cpp`의 `escape_key` dismiss).
- 앱 정책이 `menu()`를 돌려주면 메뉴가 열린 동안 Tab을 포함한 모든 키를 메뉴가 가져간다(`process_key`). 메뉴 키 경로(`process_menu_key`)가 먼저 받고 갖지 않은 키는 삼킨다. 최상위 메뉴의 ←/→는 하위 메뉴를 여닫을 때만 거기서 쓰이므로, 메뉴 막대의 이웃 메뉴 이동은 항목의 키 처리기가 아니라 이 경로에 넣어야 닿는다. 돌려주지 않는 앱에서는 Tab이 popup을 둔 채 초점을 옮기므로 초점 떠남 훅이 닫는다.

**열기 키.** `field_popup_key_handler(open, set_open, down_opens)`가 만든다. 필드의 키 처리기는 닫혀 있을 때만 일한다.

- Alt+↓는 Alt만 눌렸을 때, F4는 수식 키 없이 `set_open(true)`를 낸다. `down_opens`가 참이면 수식 키 없는 ↓도 연다. 화살표 단추처럼 ↓가 달리 쓰이지 않는 자리에 준다.
- 이미 열려 있으면 그 키들을 빈 목록으로 삼켜 앱 단축키로 새지 않게 한다. 그 밖의 키는 `std::nullopt`다.
- 메뉴가 열려도 키보드 초점은 필드에 남는다. 메뉴 항목은 초점을 받지 않고(`set_tab_stop(false)`) 강조는 따로 선다. 닫힌 뒤에도 초점은 그 자리다. 메뉴가 아닌 popup(달력·색 고르개)의 키 경로는 그 요소가 정한다. 색 고르개는 열 때 초점을 popup 표면의 판으로 옮기고 Esc로 닫으면 칸으로 돌린다([색 고르기](color-picker-design.md) 결정 3). 날짜 칸은 열 때 초점을 popup의 커서 날로 옮기고 Esc·날 고르기로 닫으면 칸으로 돌린다([날짜 고르기](date-picker-design.md) 결정 2).

**한 번에 하나만.** 라이브러리가 강제하지 못한다. popup 목록이 앱 상태이기 때문이다. 앱이 어느 필드의 `set_open(true)`를 처리할 때 다른 anchored popup의 열림을 모두 지운다. 데모는 열린 필드의 owner 하나(`open_popup_`)를 둔다. 값이 하나라 둘이 함께 열릴 수 없다.

**앵커 자리.** 앱은 build 때 필드 포인터를 남기고 frame을 다 지은 뒤 `bounds()`를 읽는다. 그 포인터는 그 frame이 게시되기 전까지만 유효하다. 자리는 `place_field_popup`이 정한다.

- 기본은 필드 아래다. 아래가 `limit`을 넘고 위가 들어가면 위로 뒤집는다. 둘 다 안 들어가면 아래에 두고 나머지는 host가 민다.
- `start`는 popup 왼쪽을 필드 왼쪽에, `end`는 popup 오른쪽을 필드 오른쪽에 맞춘다. 가로는 `limit` 안으로 민다.
- `limit`은 앱이 준다. Android는 내용 영역이고 Win32는 창 client다. 작업 영역은 host만 알기 때문에, Win32에서 창 밖으로 걸칠 수 있던 popup도 이 helper는 창 안에 둔다.

**열린 동안 필드를 누를 때.** 바깥 누름이 먼저 `set_open(false)`를 내고(`window_surface.cpp`) 클릭이 이어진다. 누를 때 펼쳐 있던 요소의 클릭은 누를 때의 tree의 액션이라 `set_open(false)`다([menu-focus-fixes-design.md](menu-focus-fixes-design.md)의 X-4). 뗄 때의 tree에서 액션을 꺼내면 그 사이 게시된 `open == false` frame의 `set_open(true)`가 나가 되열린다. 게시가 있든 없든 같은 누름은 닫는다.

## 결정

**1. 접근성 구조.** 자식 둘이 접근 tree에 형제로 서고 root는 구조일 뿐이다. 눈에 보이는 구조와 읽히는 구조가 같고 `uia_provider.cpp`의 Invoke 판정을 건드리지 않는다. 한 노드의 SplitButton 역할은 `invokable()`을 고치고 한 element가 hit·hover·눌림·초점을 반으로 갈라야 한다. 읽기 프로그램에는 UIA SplitButton이 아니라 단추 둘로 보이고, 한 컨트롤이라는 말은 없다.

**2. popup 앵커 helper.** 순수 함수 `place_field_popup`과 `menu_popup_config::below`가 뒤집기·정렬·간격을 한 곳에서 정한다. host 없이 test되고, `field_popup_position::above`로 앱이 뒤집혔는지 안다. 작업 영역은 host만 알아 앱이 주는 `limit`(창 client) 안에서만 놓는다. 그래서 Win32에서 창 가장자리 필드의 메뉴는 창 밖에 걸치지 않고 위로 뒤집히거나 왼쪽으로 밀린다. 위도 안 들어가면 아래에 두고 host가 민다.

**3. Tab 자리.** 한 자리다. 가로 focus group이고 들어올 때 본체에 서며 ←/→로 옮긴다. `choice_group_element`와 같은 모델이고 폼의 Tab 수가 늘지 않는다. 키보드로 화살표에 닿으려면 ←/→나 Alt+↓·F4가 필요하다.

**4. 메뉴를 여는 키.** Alt+↓·F4는 어느 쪽에서든, Enter·Space·↓는 화살표 쪽에서 연다. Win32 콤보 상자의 Alt+↓·F4 관례와 메뉴 단추의 ↓ 관례를 모두 받는다. 본체의 ↓는 목록 안 버튼의 ↓를 가로채지 않게 앱으로 흘린다. 앱은 화살표 쪽 ↓를 쓸 수 없다.

**5. 메뉴 정렬.** 기본은 버튼 전체 폭 기준 왼쪽 정렬(`start`)이다. 메뉴 왼쪽이 버튼 왼쪽과 맞아 메뉴 막대와 같은 규칙이다. 화살표 아래에서 메뉴가 왼쪽으로 멀면 앱이 `alignment`를 `end`로 골라 오른쪽 끝을 맞춘다.

**6. 모양.** `text_button_visual`의 normal·accent·danger를 따른다. 글자 버튼과 같은 채움 판정(`text_button_fill_for`)이라 한 dialog에 나란히 서도 색이 어긋나지 않는다. `link`는 상자가 없어 normal로 읽는다. 마지막으로 쓴 동작이 본체가 되는 동작은 앱 몫이다. 라이브러리는 메시지만 내고 앱이 다음 frame에 `look`과 `invoke`를 바꾼다.

## 플랫폼

**Win32.**

- 메뉴는 별도 popup 창이다. 앵커 창 client 기준으로 놓이고 host가 작업 영역으로 민다(`popup_screen_position`, `clamp_popup_position`). 위로 뒤집지 않으므로 뒤집기는 helper가 하고, 그 범위는 앱이 주는 `limit`(창 client)이다. 창 client 밖으로 걸치던 메뉴는 창 안에 머문다(결정 2).
- Alt+↓는 `WM_SYSKEYDOWN`이 키 이벤트로 나르고 Alt+F4만 시스템에 남는다. F4는 `WM_KEYDOWN`이다.
- UIA는 본체에 Invoke, 화살표에 ExpandCollapse를 낸다. `uia_provider.cpp`와 `win32_window.cpp`는 건드리지 않는다.

**Android.** Java 소스는 0줄이다. 그리기·hit·`ui_popup` overlay가 모두 공용 층이라 JNI도 unsupported도 없다.

- overlay는 popup을 내용 영역 안으로 들이기만 한다(`std::clamp`). 위로 뒤집는 것은 helper고 `limit`이 내용 영역이다.
- hover가 없고 눌림 강조만 선다. 두 단추가 맞붙어 있어 [최소 누름 자리](theme-preset-design.md#최소-누름-자리)는 바깥쪽으로만 넓어지고 화살표의 안쪽 경계는 그대로다. 기본 폭 28 논리 픽셀이 좁으면 터치 앱은 `arrow_width`를 키운다.
- 외장 키보드의 Alt·F4는 `android_input.cpp`가 같은 키 이벤트로 옮겨 같은 처리기가 받는다. 소프트 키보드에는 Alt가 없다.
- 접근성 role·상태는 Android에서 소비되지 않는다([number-input-design.md](number-input-design.md)와 같은 까닭이다).

## 다른 기능과의 관계

- **날짜 칸과 색 고르기의 popup**은 열림 규약을 그대로 따른다. `set_open` 절대 메시지, `field_popup_key_handler`, `place_field_popup`, 닫는 계기 표, 한 번에 하나만이다.
- **메뉴 막대**는 상태와 절대 메시지, 닫는 계기 표, 한 번에 하나만, `place_field_popup` 자리를 따른다. 여는 키(Alt·F10)와 열린 동안 막대 항목 사이 이동(←/→, hover 전환)은 [메뉴 막대](menu-bar-design.md)가 정한다.
- **안내 풍선**은 같은 헤더의 네 방향 함수 `place_field_popup_at_side`를 쓴다([안내 풍선](teaching-tip-design.md)).
- **기본 문구.** 화살표의 접근 이름(" 옵션")은 `split_button_arrow_name`이 짓는다([default-text-design.md](default-text-design.md)).
- AutomationId는 kind의 수라 kind가 늘면 바뀐다. test와 luil-uia 스크립트는 번호를 박지 않는다.

## 확인

- `tests/split_button_element_tests.cpp`: 두 절반의 구성과 자리, 본체·화살표가 내는 액션과 비활성, 여는 키와 흘려보내는 키, Tab 한 자리와 ←/→ 순환, 초점이 떠나면 닫히는지. 열린 동안 화살표를 누르면 `open == false` frame이 언제 게시되든 닫히는지도 잠근다.
- `tests/field_popup_tests.cpp`: 아래 기본 자리, 뒤집기, 정렬과 가로 밀기, 배율의 논리 좌표, 키 처리기가 받는 키와 받지 않는 키.
- `tests/popup_reconcile_tests.cpp`: `menu_popup_config::below`가 크기를 잰 뒤 `x`·`y`를 정하는지.
- `tests/accessibility_tests.cpp`·`tests/uia_provider_tests.cpp`: root가 접히고 두 절반이 형제인지, 본체는 Invoke만, 화살표는 ExpandCollapse만 내고 목표가 절대 메시지로 가는지.
- `tests/raster_draw_tests.cpp`: 구분선 한 줄, 바깥 모서리만 둥근지, 열린 화살표의 눌림 바탕, accent·danger 채움, 비활성.
- `tests/demo_gallery_tests.cpp`·`tests/mobile_demo_page_tests.cpp`: 데모 popups 페이지에서 한 번에 하나만 열리는지. 이미 닫힌 필드의 늦은 닫기 메시지는 지금 떠 있는 popup을 닫지 않는다.

## 범위 밖

- 한 노드 SplitButton 역할(결정 1).
- 마지막으로 쓴 동작이 본체가 되는 동작. 앱의 상태다.
- `dropdown_element`·`combo_box_element`에 Alt+↓ 달기. 같은 처리기를 쓰는 한 줄이지만 기존 요소의 동작이 바뀐다.
- 위·옆 방향 배치와 꼬리. [안내 풍선](teaching-tip-design.md)이 네 방향 자리 함수와 꼬리를 둔다.
