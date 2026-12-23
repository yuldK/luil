# 검사기

실행 중인 화면 위에 요소의 윤곽과 정보를 얹는 개발 도구다. 앱이 `ui_frame::inspector` 칸으로 켜면 공용 그리기(`draw_frame`)가 집은 요소의 윤곽, 안쪽 여백, 정보 상자를 그린다. tree를 평탄화하고 요소를 글로 풀어 쓰는 순수 함수도 함께 내서 앱의 로그와 test가 같은 글을 쓴다. 공개 형식은 [ui_inspect.h](../include/luil/ui/ui_inspect.h)의 `inspector_config`·`inspect_node`와 질의 함수들, [app_host.h](../include/luil/app/app_host.h)의 `ui_frame::inspector`다. 이 헤더는 `luil.h`에도 든다(`luil_umbrella_header` 검사가 막는다).

overlay는 그리기만 한다. 요소가 아니라서 hit test, 입력, 초점, 접근성 tree에 닿지 않는다.

## 문제

- 게시된 tree를 한눈에 볼 길이 없다. [ui_tree.h](../include/luil/ui/ui_tree.h)의 `find`·`ancestry_of`·`visible_bounds`·`unarranged`·`duplicate_ids`는 id를 알아야 부르거나 test가 한 번 확인하는 질의다. 화면이 어긋난 앱은 어느 요소가 어디에 배치됐는지 직접 센다.
- UIA는 이 일을 대신하지 못한다. `access_role::none`인 stack·panel은 접근 tree에서 접히고(ui_tree.cpp `index_element`), 배치 전용 컨테이너의 상자와 hit 흡수는 알리지 않는다.
- kind를 사람이 읽을 이름으로 바꾸는 표가 라이브러리에 없다. `ui_element_kind`는 숫자이고 AutomationId도 그 수다([ui_element_id.h](../include/luil/ui/ui_element_id.h)). 게시 뒤에 되읽히는 값은 getter뿐이다. 요소의 config는 private이라(예: info_bar_element.h 91행) padding·spacing·weight는 읽을 수 없다.
- 포인터 자리는 발행되지 않는다. hover는 id 하나로만 오고, 자리(`hover_point`)는 tooltip이 있는 요소 위에서만 기록한다(`record_hover_point`, ui_interaction.cpp 3793행). 이동마다 발행본을 바꾸면 모든 창이 다시 그려져서다(ui_element.h 877·1243행). 그래서 포인터 아래의 label이나 배치 전용 컨테이너를 짚는 길이 지금은 없다.
- 얹을 자리는 이미 한 곳이다. Win32의 CPU·Direct3D 렌더러와 캡처, Android의 CPU·Vulkan 렌더러가 모두 `draw_frame`(src/host/frame_state.cpp 77행)을 부른다.

## 공개 형식

```cpp
// include/luil/ui/ui_inspect.h
// 요소를 집는 길이다. 집은 요소에서 `ancestor_levels`만큼 조상으로 올라간 요소가 대상이다.
enum class inspector_pick { hovered, focused, pressed, selected, point };

// 앱 kind의 이름이다. 값이라 UI thread가 thread 경계 없이 읽는다.
struct inspector_kind_name { ui_element_kind kind {}; std::u8string name {}; };

// frame마다 앱이 싣는다 (`ui_frame::inspector`). 기본값이면 아무것도 그리지 않는다.
//  - `selected`는 pick이 selected일 때, `point`는 point일 때 쓴다 (`ui_tree::hit_test`와 같은 tree 좌표다).
struct inspector_config
{
    bool enabled { false };
    inspector_pick pick { inspector_pick::hovered };
    std::size_t ancestor_levels { 0 };
    ui_element_id selected {};
    std::optional<point_f> point {};
    bool outline_all { false };   // 보이는 모든 요소의 윤곽도 옅게 긋는다
    bool show_info { true };      // 정보 상자
    bool show_palette { false };  // 팔레트 견본
    std::vector<inspector_kind_name> kind_names {};
};
```

```cpp
// 아래는 모두 순수 함수다. 게시된 tree는 불변이라 어느 thread에서나 부른다.
inline constexpr std::size_t no_inspect_parent { static_cast<std::size_t>(-1) };

// tree를 그리기 순서(pre-order)로 평탄화한 줄이다. 좌표는 물리 픽셀(tree 좌표)이다.
struct inspect_node
{
    const ui_element* element { nullptr };
    std::size_t depth { 0 };
    std::size_t parent { no_inspect_parent };  // 목록 안의 자리
    rect_f bounds {};
    std::optional<rect_f> visible_bounds {};   // 조상의 잘림을 거치고 남은 자리. 완전히 잘리면 비어 있다
    bool visible_path { true };                // 뿌리부터 모두 보인다
};
[[nodiscard]] std::vector<inspect_node> inspect_nodes(const ui_tree& tree);
// 좌표 아래의 가장 깊은 보이는 요소다. `hit_test`와 달리 interactive가 아니어도 집는다.
[[nodiscard]] const ui_element* inspect_at(const ui_tree& tree, float x, float y);
// `config`가 가리키는 대상이다. 이 표면의 tree에 없으면 nullptr이다.
[[nodiscard]] const ui_element* pick_inspected(const ui_tree& tree, const interaction_snapshot& interaction, const inspector_config& config);
// 앱이 선택을 옮기는 길이다. 앱은 방금 지은 tree로 부른다. 옮길 곳이 없으면 빈 id다.
// `from`이 비었거나 tree에 없으면 `next`만 뿌리를 돌려준다.
enum class inspect_move { parent, first_child, previous_sibling, next_sibling, previous, next };
[[nodiscard]] ui_element_id inspect_step(const ui_tree& tree, const ui_element_id& from, inspect_move move);

// 열거자 이름 그대로다(`info_bar_close`). 라이브러리 kind가 아니면 빈 값이다.
[[nodiscard]] std::u8string_view library_kind_name(ui_element_kind kind) noexcept;
// 라이브러리 이름 → `config.kind_names` → `kind#<수>` 순이다.
[[nodiscard]] std::u8string kind_display_name(ui_element_kind kind, const inspector_config& config);
[[nodiscard]] std::u8string_view access_role_name(access_role role) noexcept;  // 모르는 값은 빈 값이고 글에서는 `role#<수>`다 (결정 9)
[[nodiscard]] std::u8string element_class_name(const ui_element& element);     // typeid에서 푼 이름
[[nodiscard]] std::u8string describe_element(const ui_tree& tree, const ui_element& element, float scale, const inspector_config& config);
[[nodiscard]] std::u8string dump_tree(const ui_tree& tree, float scale, const inspector_config& config);

// 팔레트 전 역할의 이름과 색이다. 선언 차례이고 caption 하위 팔레트는 `caption.` 뒤에 멤버 이름을 쓴다 (결정 7).
struct inspector_swatch { std::u8string_view name {}; ui_color color { 0 }; };
[[nodiscard]] std::vector<inspector_swatch> inspector_palette_swatches(const ui_color_palette& palette);
```

```cpp
// include/luil/app/app_host.h: ui_frame의 꼬리에 둔다. src/host/frame_state.h: frame_state의 꼬리에 `const inspector_config* inspector`를 둔다.
inspector_config inspector {};

// 앱은 상태 하나로 켠다. 켜는 단축키는 앱이 정한다 (같은 메시지를 메뉴와 단축키에 건다).
frame->inspector.enabled = state_.inspecting;
frame->inspector.ancestor_levels = state_.inspect_levels;
frame->inspector.kind_names = { { card_kind, u8"card" }, { chip_kind, u8"chip" } };
```

## 규칙

**그리기만 한다.**

- overlay는 `draw_frame`에서 `ui_tree::draw` 바로 뒤에 그린다. tooltip과 끌기 그림 위다. 그리는 본문은 `src/host/inspector_overlay.cpp`에 두고 `draw_frame`과 `draw_overlay`는 호출만 한다. `frame_state`는 `const`라 tree, `interaction_snapshot`, frame을 바꾸지 않는다. 정보 상자와 팔레트 견본도 접근성 tree에 없다. 같은 글을 보조 기술로 읽히려면 앱이 `dump_tree`를 label로 올린다.
- 켠다고 다시 그릴 계기가 늘지 않는다. 집은 요소가 바뀌는 것은 hover·초점 발행본이나 새 frame으로 오고, 그때 어차피 다시 그린다. 움직임이 없어 `next_update`를 답하지 않는다. [움직임 줄이기](reduce-motion-design.md)와 닿지 않는다.
- `enabled`가 거짓이거나 tree가 없으면 `draw_frame`의 결과 픽셀은 전과 같다. 비용은 포인터 널 검사 하나다.

**집기.**

- `pick`이 요소를 정한다. `hovered`·`focused`·`pressed`는 `interaction`의 id를 이 표면의 tree에서 `find`로 찾고, `selected`는 `config.selected`를, `point`는 `inspect_at(config.point)`를 쓴다. 그다음 `ancestry_of`로 `ancestor_levels`만큼 올라가고 뿌리에서 멈춘다. 찾지 못하거나 보이지 않는 요소는 대상이 없다.
- hover는 `interactive()`이거나 `hit_opaque()`인 요소만 잡힌다. stack·panel·label은 `ancestor_levels`나 `inspect_step`으로 간다. 포인터를 따라가며 label을 짚는 길은 없다(결정 5).
- 표면마다 자기 tree와 걸러진 `interaction`(`interaction_for_surface`)으로 따로 고른다. 남의 표면에서 난 hover는 이 표면에 없다. 같은 id가 두 표면에 있으면 `selected`는 둘 다에 선다.
- `inspect_at`은 `children()`을 역순으로 걷는다. 숨은 요소는 건너뛰고 `clip_children()` 밖의 좌표는 그 아래를 보지 않으며, 가장 깊은 요소를 돌려준다. 가상 함수 `hit_test`를 재정의한 요소(가상 목록, 링크)의 규칙은 따르지 않는다. `inspect_step`도 보이지 않는 가지를 건너뛴다.

**윤곽.** 선 폭은 논리 값에 `context.scale`을 곱한다.

| 대상 | 선 | 색 역할 |
| --- | --- | --- |
| 집은 요소 | 2px 실선, 바깥에 1px 후광 | `accent`, 후광은 `window_background` |
| 집은 요소의 부모 | 1px 점선 | `primary_foreground` |
| `outline_all`의 나머지 | 1px 실선 | `secondary_foreground`를 옅게 |
| 안쪽 여백 | 집은 요소의 bounds에서 자식 bounds의 합집합을 뺀 띠를 칠한다 | `accent_soft` |

- 선은 `visible_bounds`로 긋는다. 잘려 안 보이는 곳으로 새지 않는다(`draw_focus_ring`과 같다). 통째로 돌려 그리는 요소는 축 정렬 slot을 긋는다([rotate-gesture-design.md](rotate-gesture-design.md)).
- 실선과 점선은 상자 안쪽으로 긋고 후광만 바깥 1px이다. 점선은 마디 4, 틈 3(논리 픽셀)을 조각 사각형으로 이어 긋는다. 효과 모듈이 필요 없고 Android 패키지에서도 같다. `outline_all`의 선은 `secondary_foreground`의 알파 0.4다.
- 집은 요소가 없거나 완전히 잘려 있으면 집은 요소의 선도 정보 상자도 그리지 않는다. `outline_all`과 팔레트 견본은 집은 요소와 무관하게 각자의 칸을 따른다.
- 색만으로 뜻을 말하지 않는다. 굵기와 점선이 역할을 가르므로 팔레트가 색을 접어도 남는다. 고대비에서 `accent`는 hotlight이고 `accent_soft`는 불투명 highlight라 칠은 하지 않는다.
- 안쪽 여백의 수치는 config가 아니라 배치 결과에서 잰다. 자식이 없거나 배치되지 않았으면 띠도 수치도 없다.

**정보 상자.** 글은 개발자용 ASCII 식별자다. 한국어 낱말을 쓰지 않는다. 앱이 준 접근 이름은 그대로 보인다. 값(`access_info::value`)은 보이지 않는다. 암호 칸과 긴 글을 새지 않으려는 것이다.

```
info_bar:sync-error  luil::info_bar_element
bounds 12,48 420x72 @2.0x  inset 8 12 8 12
children 2  depth 4  flags enabled opaque tab
handles click tooltip  access alert "Sync failed"
elements 214  dup 0  unarranged 0
```

- 첫 줄은 `<kind 이름>:<owner>`와 클래스 이름이다. 둘째 줄의 bounds는 논리 픽셀이다. 가려졌으면 `visible x,y WxH`(완전히 가려졌으면 `visible none`)가 붙는다. `inset`은 위, 오른쪽, 아래, 왼쪽 차례(CSS와 같다)이고 배치된 보이는 자식들의 bounds 합집합을 요소 bounds로 자른 자리에서 잰다. 마지막 줄은 tree 전체의 요소 수와 `duplicate_ids()`·`unarranged()` 수이고 0이 아니면 뒤에 `!`가 붙는다.
- 낱말은 고정이다. `flags`는 `enabled`·`disabled`, 숨은 가지의 `hidden`, 배치되지 않은 `unarranged`, `opaque`(`hit_opaque`), `tab`(`tab_stop`), `clip`(`clip_children`), `group`, `trap`, `default` 차례다. `handles`는 액션과 역할 포인터의 유무로, `click`·`right_click`·`double_click`·`middle_click`·`back_click`·`forward_click`, `tooltip`, `drag`, `drop`, `pointer_drag`, `key_step`, `scroll`, `zoom`, `ink`, `pan_handoff`, `key_search`, `key_capture`, `dwell`, `region`, `key_handler`, `cursor` 차례이고 하나도 없으면 `-`다. 접근 역할을 모르면 `role#<수>`다.
- 자리는 tree root bounds의 왼쪽 위 모서리다(가장자리에서 논리 4). 집은 요소의 보이는 영역과 겹치면 왼쪽 아래로 간다. 폭이 논리 240 미만이거나 높이가 140 미만인 표면(메뉴 popup)은 상자 없이 윤곽만 긋는다. 글꼴은 `make_text_font`의 고정폭 글꼴(11, 줄 높이 15, 안쪽 여백 6)이다. 폭은 가장 긴 줄을 따르되 줄이 바뀔 때마다 흔들리지 않도록 최소 논리 200이고 표면 안에 든다. 바탕은 `tooltip_background`, 테는 `tooltip_border`, 글은 `primary_foreground`다.
- `show_palette`는 root의 오른쪽 위에 견본 판을 그린다. 전 역할(64개)을 두 열로 32줄씩 쓰고, 줄은 첫 열을 위에서 아래로 채운 뒤 둘째 열로 넘어간다. 12px 사각, 역할 이름, `#AARRGGBB`다. 두 열이 표면 폭에 들지 않으면(세로로 선 폰) 한 열로 선다. 표면의 높이가 모자라면 열마다 들어가는 줄까지만 쓴다. 색은 `context.palette`, 곧 `frame_palette`가 합성한 지금 팔레트라 테마·키 컬러·고대비를 따른다.

**좌표.**

- overlay는 그 tree를 그린 변환 안에서 그린다. 주 tree는 `draw_frame`의 `restore_origin` 범위 안(안전 영역 원점으로 옮긴 좌표)이고, 모바일 popup layer는 `draw_overlay`의 layer 원점 안이다. 표면 좌표인 popup 테두리와 웹뷰 구멍은 섞지 않는다. 테두리는 overlay 뒤에 긋고 구멍은 맨 뒤에 비운다. 그래서 웹뷰 자리에는 윤곽이 남지 않는다.
- 정보 상자는 그 tree의 root bounds 안에 놓는다. 배치의 `surface`는 root 밖(시스템 막대 자리)까지 닿을 수 있지만([tree-arrange-design.md](tree-arrange-design.md)) 상자는 안전 영역 안이다.
- tooltip 내용 tree와 끌기 그림은 집지 않는다. 집는 것은 표면의 주 tree와 popup tree다.

**이름.**

- 표시는 `<kind 이름>:<owner>`다. 클래스 이름은 `typeid(*element)`에서 얻는다. MSVC의 이름은 읽히므로 `class `·`struct ` 접두만 떼고, `__GNUG__` 계열은 `abi::__cxa_demangle`로 푼다. 풀지 못하면 있는 그대로다.
- 앱 kind는 frame의 `kind_names`가 이름을 준다. 전역 등록표나 콜백이 아니라 값이라서 UI thread가 앱 상태를 잡은 함수를 부르지 않는다.

## 결정

**1. 형태.** 창 안 overlay로 그린다. `draw_frame` 한 곳에 얹으면 두 플랫폼의 렌더러에 한 번에 서고, 집는 대상을 UI thread가 그릴 때 정해 hover를 곧바로 따른다. 별도 창(`ui_window`)은 그 tree를 logic thread가 짓는데 hover는 UI thread의 발행본에 있어 선택을 메시지로 왕복해야 하고, Android는 `ui_frame::windows`를 무시한다([android_app.h](../include/luil/android/android_app.h)). 그래서 정보 상자가 앱 화면을 일부 가리고, 그 아래를 보려면 선택을 옮겨 상자 자리를 바꾼다.

**2. 켜는 길.** 앱이 `ui_frame::inspector`로 켜고 단축키도 앱이 정한다. 라이브러리가 단축키를 예약하면 앱 단축키와 겹치고, [명령 팔레트](command-palette-design.md)의 단축키도 라이브러리가 예약하지 않는다. 컨트롤러와 키 경로는 검사기를 모르고 Android도 같은 칸을 쓴다. 앱마다 켜는 코드 몇 줄이 든다.

**3. 빌드 포함.** 늘 포함하고 실행 중 칸으로 켠다. 기본은 꺼짐이다. 구성이 갈리지 않아 test 한 벌이 모든 구성을 덮고, 빌드 옵션으로 빼도 데이터 함수와 이름표는 test가 써서 남는다. 그래서 릴리스 바이너리에도 코드가 들어가며, 켜는 단축키를 릴리스에 남기지 않는 것은 앱의 책임이다.

**4. 보여 줄 범위.** 게시 뒤 getter로 읽히는 것만 보인다. `id()`, `bounds()`, `visible_bounds`, `arranged()`, `visible()`, `enabled()`, `interactive()`, `tab_stop()`, `hit_opaque()`, `clip_children()`, `focus_group()`, `accessibility()`의 역할과 이름, 액션과 역할 포인터(`drag()`, `scroll()`, `zoom()` 따위)의 유무, `tooltip()`, 클래스 이름이다. 요소마다 설정을 설명하는 가상 함수를 두면 `ui_element.h`와 요소 수십 개를 고치고 새 요소도 그 함수를 지어야 한다. 그래서 spacing, weight, 글 같은 config 값은 보이지 않고, 안쪽 여백은 자식 bounds에서 잰다.

**5. 집기.** 집힌 요소(hover, 초점, 눌림)와 조상 오르기, 앱이 `inspect_step`으로 옮기는 선택, 앱이 아는 좌표(`point`, 클릭 액션의 `ui_action_context` 자리 따위)로 집는다. `point`는 순수 질의 `inspect_at`을 써서 label과 여백까지 집는다. 포인터 자리는 발행본에 없고, 이동마다 실으면 모든 표면이 다시 그려진다. 그래서 포인터 아래의 label을 라이브로 따라가며 짚지는 못한다.

**6. kind 이름.** 라이브러리 kind는 열거자 이름 그대로인 이름표가, 앱 kind는 frame의 값(`kind_names`)이 이름을 준다. 클래스 이름만으로는 컴파일러마다 다르고, 한 클래스가 여러 kind를 맡는 요소(분할 버튼, 정보 막대)에서 kind가 보이지 않아 둘을 함께 보인다. 이름표는 `default` 없는 `switch`이고, 누락 경고가 꺼진 구성에서도 전수 test가 빠진 이름을 막는다. 라이브러리 kind를 더하면 같은 커밋에 이름 한 줄도 더한다.

**7. 팔레트 견본.** `ui_color_palette`의 전 역할(`ui_color` 57개와 `caption` 7개)을 선언 차례로 내고, 판을 두 열로 그려 기본 창에서 모두 보인다. 읽는 것은 `context.palette` 하나라 accent·selection 같은 합성 역할까지 지금의 테마·고대비 색으로 보인다. 빌드를 막는 `static_assert`는 두지 않는다. `tests/ui_inspect_tests.cpp`가 견본 수를 `sizeof(ui_color_palette) / sizeof(ui_color)`와 견주므로, 팔레트에 역할을 더하면 이 표도 고친다.

**8. 안쪽 여백을 재는 자리.** 비공개 헤더 `src/ui/inspect_geometry.h`의 함수 하나가 배치된 보이는 자식들의 bounds 합집합을 요소 bounds로 자른 자리를 준다. 정보 상자의 `inset` 수치와 overlay의 띠가 같은 함수를 써서 어긋나지 않는다. 넓이 없는 자식(일부러 0인 자리)은 합집합을 끌어당기지 않는다. 쓸 앱이 없어 공개 형식으로 내지 않는다.

**9. 역할 이름표의 모르는 값.** `access_role_name`은 `default`가 있는 `switch`다. 모르는 값은 빈 값이고 글에서는 `describe_element`가 `role#<수>`로 쓴다. 역할을 더하는 변경이 검사기 때문에 빌드를 깨지 않게 하려는 것이다. 그래서 이름이 빠진 역할은 컴파일러가 알려 주지 않는다.

**10. 데모의 선택 이동과 요소 수.** 데모 페이지는 자기 내용의 tree를 한 번 더 지어 `inspect_step`과 `inspector-count`에 쓴다. 셸이 지은 전체 tree를 쓰면 수가 한 frame 늦고 선택 이동이 캡션부터 훑는다. 선택한 id는 창의 tree에도 있으므로 overlay는 그대로 선다. 페이지를 frame마다 두 번 짓는다.

**11. 데모의 집는 길.** 켤 때 기본 길(데스크톱 `hovered`, 모바일 `focused`)로 서고, 이동 단추를 누르면 `selected`가 된다. 끄고 다시 켜면 처음 모습이다. 길을 고르는 단추는 두지 않는다. 데모에는 `point`를 채울 좌표가 없어 `pressed`와 `point`는 test만 잠근다.

## 플랫폼

### Win32

- 모든 표면(주 창, 보조 창, popup)이 `window_surface::build_frame`의 `apply_frame_appearance`(window_surface.cpp 811행, win32_window.cpp 2038행)를 지난다. 그 함수의 `state.style` 옆 한 줄(`state.inspector = frame != nullptr ? &frame->inspector : nullptr;`)이 모든 표면에 선다.
- 표면마다 자기 tree와 걸러진 interaction으로 따로 그린다. 작은 popup 창(메뉴)에는 윤곽만 선다. 캡처와 녹화도 `draw_frame`을 지나므로 overlay가 사진에 찍힌다. 앱이 켠 채 찍지 않는 것은 앱의 몫이다.
- 고대비는 시스템 색을 읽은 팔레트라 윤곽은 hotlight와 창 글자색으로 선다. UIA provider는 tree만 읽으므로 켜도 달라지지 않는다. 별도 창은 없다(결정 1).

### Android

- 같은 `draw_frame`이다. 한 줄(`state.inspector = frame != nullptr ? &frame->inspector : nullptr;`)은 `render()`의 `state.style` 다음에 낸다(android_app.cpp). popup은 주 표면 위의 layer로 그려지므로 `draw_overlay` 안에서 layer마다 선다.
- hover가 없다(마우스를 꽂은 때를 빼고). 집기는 `pressed`(손가락이 누르는 동안), `focused`(탭한 칸), 앱이 준 `selected`와 `point`다. 모바일 데모는 선택 이동 단추를 둔다.
- Java 소스 0줄이다. Skia 그리기와 `typeid`뿐이고 JNI가 없다. `abi::__cxa_demangle`은 NDK의 `<cxxabi.h>`이고 [core 이식성 검사](../cmake/verify_core_portability.cmake)의 플랫폼 헤더 패턴 밖이다. `luil_core_tests`가 기기에서 풀기를 실제로 돈다. 별도 창은 unsupported다. 안전 영역은 `origin_x/y`와 root bounds가 이미 정하므로 상자가 시스템 막대 아래로 가지 않는다.

## 다른 기능과의 관계

- **kind를 더할 때.** 검사기는 요소가 아니라 그리기라서 kind가 없다. 라이브러리 kind를 더하면 같은 커밋에 `src/ui/inspect_names.cpp`의 `library_kind_name`에 case를 더한다. 이름은 열거자 이름 그대로다. 빠지면 경고를 오류로 보는 clang 빌드(`LUIL_WARNINGS_AS_ERRORS`, [clang.cmake](../cmake/compiler/clang.cmake))가 `-Wswitch`로 깨진다.
- **팔레트에 역할을 더할 때.** `inspector_palette_swatches`의 표도 함께 고친다(결정 7). 견본은 `context.palette`만 읽어 스타일 파서에 기대지 않는다.
- **기본 문구.** 검사기 글은 ASCII 식별자라 [기본 문구](default-text-design.md)의 한글 검사에 걸리지 않고 번역 대상도 아니다.

## 확인

- `tests/ui_inspect_tests.cpp`(`luil_core_tests`): 평탄화의 차례·깊이·보이는 자리, `inspect_at`·`pick_inspected`·`inspect_step`의 규칙, 정보 글과 `dump_tree`의 꼴(접근 값은 나오지 않는다)을 잠근다. 라이브러리 kind의 이름이 모두 비지 않고 서로 다른지, 견본 수가 팔레트 역할 수와 같은지도 본다. 비공개 `inspect_palette_grid_for`는 그리기와 떼어 잰다. core 시험의 글꼴 관리자는 비어 있어 글 폭으로 한 열을 만들 수 없다.
- `tests/inspector_overlay_tests.cpp`(`luil_core_tests`): `draw_frame`을 `frame_state`로 불러 픽셀을 읽는다. 끈 frame이 검사기 없는 frame과 같은 픽셀인지, 윤곽·후광·점선·여백 띠·상자의 색과 자리, `origin`과 overlay layer의 좌표, 고대비, 견본 판의 두 열을 잠근다. 그리기 전후로 접근 snapshot, hit test, interaction이 같은지도 본다. 래스터 축에는 글꼴이 없어 글은 단언하지 않는다.
- `tests/uia_provider_tests.cpp`(`luil_tests`): 켠 frame을 그린 뒤에도 UIA 자식 열거의 이름, 역할, bounds, AutomationId가 끈 상태와 같다.
- `tests/demo_gallery_tests.cpp`와 `tests/mobile_demo_page_tests.cpp`: 데모 페이지 짓기와 `inspector-*` 상태 label을 지킨다.

데모. `examples/demo/inspector_page.cpp`·`.h`와 `examples/mobile_demo/inspector_page.cpp`·`.h`가 같은 칸을 두고, 상태와 글은 `examples/demo/inspector_state.h`를 둘이 함께 쓴다.

- 윤곽은 UIA로 읽지 못한다. 그래서 켬, 집는 길, 조상 단계, 선택, 요소 수를 `inspector-*` label로 그려 되읽는다. 요소 수는 페이지 자신의 tree를 센 값이다(결정 10).
- 견본은 안쪽 여백이 위 8, 오른쪽 12, 아래 8, 왼쪽 12인 stack이라 정보 상자의 `inset`과 여백 띠를 볼 수 있다.
- 데스크톱 데모의 검사기 페이지는 아래쪽에 셸의 확인용 상태 넷(메뉴 막대, 마지막 메뉴 명령, 사이드바 폭, 페이지 전환)도 보인다(`shell-menu-state`·`shell-menu-last`·`sidebar-motion`·`page-transition-state`). UIA가 되읽는 값이지만 셸에 늘 세우면 디버그 화면으로 읽히고 탐색 목록이나 본문에 겹친다. 글은 셸이 짓고 페이지는 받은 대로 그린다.
- 모바일 데모의 제어 단추는 탭해도 초점을 가져가지 않는다(`set_preserve_pointer_focus`). 기본 집기 `focused`가 초점 자리를 집으므로, 단추가 초점을 가져가면 방금 누른 단추에서 조상을 오른다. 데스크톱 데모는 기본 집기가 `hovered`라 같은 처리를 두지 않는다.

## 범위 밖

- 포인터를 라이브로 따라 label과 여백을 짚는 일(결정 5), hover한 요소를 선택으로 고정하는 일(hover 발행본을 앱 메시지로 올리는 길이 필요하다).
- 별도 창 패널(결정 1), 요소 값 고치기, 이벤트 기록, frame 시간 그래프.
- `describe()` 가상 함수와 config 값 표시(결정 4).
- tooltip 내용 tree, 끌기 그림, 다른 프로세스의 창, 검사기 글의 번역.
