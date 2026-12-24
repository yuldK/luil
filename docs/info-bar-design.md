# 정보 막대

화면 안에 남아 있는 상태 알림을 라이브러리가 짓는다. [토스트](#토스트)는 모서리에 잠깐 떠 시간이 지나면 사라지고 정보 막대는 사용자가 닫거나 앱이 지울 때까지 배치 안에 남는다. 심각도 글리프, 제목, 줄이 바뀌는 본문, 동작 단추 하나, 닫기 단추를 담는다. 공개 형식은 [info_bar_element.h](../include/luil/ui/info_bar_element.h)의 `info_bar_config`·`info_bar_element`와 [severity.h](../include/luil/ui/severity.h)의 `ui_severity`다.

이 기능은 심각도 표현의 소유자이기도 하다. 심각도 색과 글리프는 공용이고, 토스트와 [확인 대화 상자](message-box-design.md)도 그것을 쓴다. 공통 부분은 비공개 [severity_paint.h](../src/ui/severity_paint.h)의 `severity_color`·`severity_glyph`다.

## 문제

앱이 화면 안에 남는 알림을 만들려면 토스트를 흉내 내거나 전부 직접 짓는다.

- `toast_element`는 상주 알림의 자리가 아니다. 모서리에 떠 내용을 덮고, 제목이 없으며, `toast_config::max_lines`를 정하지 않으면 본문이 높이 40의 한 줄이다([컨트롤의 작은 표현 칸](control-detail-design.md#토스트의-가운데-자리-단추-폭-줄-수)).
- 심각도 색·글리프가 `toast_element.cpp`의 익명 namespace 함수 `severity_color`·`severity_glyph`에 갇혀 있다. 배지는 두 심각도의 글리프를 `badge_paint.cpp`의 `tone_glyph`에 따로 적었다. 같은 경고가 자리마다 달라지고, 고대비 규칙을 한쪽만 지킬 수 있다.
- 줄이 바뀌는 본문의 높이를 행 stack이 답하지 못한다. 가로 stack은 자식에게 폭 제한 없이 크기를 묻는다([stack_element.cpp](../src/ui/stack_element.cpp)의 `preferred_size`). 글리프·`wrap` label·단추를 행으로 묶으면 label은 한 줄 높이를 답하고, 담는 쪽의 `add_fit`이 그 높이로 자리를 잡아 줄 바뀐 글이 넘친다. 앱은 `measure_text_block`으로 폭을 빼 가며 높이를 직접 센다.
- 접근 이름에 심각도가 없다. 토스트의 이름은 본문뿐이라 화면을 보지 않는 사용자는 경고와 정보를 가를 수 없다.
- 나타나는 순간을 보조 기술에 알릴 길이 없다. `access_role::alert`는 UIA Text로만 번역되고(`uia_provider.cpp`의 `control_type_for`), 새 요소는 `diff_access_snapshots`에서 부모의 structure 변화로 접힌다. UIA Notification은 입력 칸 오류 글에만 쓴다(`announce_changes`의 `after.error`).

## 공개 형식

```cpp
// include/luil/ui/severity.h
enum class ui_severity { info, success, warning, error };

// include/luil/ui/toast_element.h (severity.h를 include한다)
using toast_severity = ui_severity;  // 옛 이름이다. toast_severity::info 같은 값 이름이 그대로 통한다.
```

```cpp
// src/ui/severity_paint.h (비공개, badge_paint.h 모양)
// info는 보조 글자색이고 success·warning·error는 각자의 강조색이다. 토스트와 정보 막대가 같이 쓴다.
[[nodiscard]] ui_color severity_color(const ui_color_palette& palette, ui_severity severity) noexcept;
// info·pass·warning·error codicon이다.
[[nodiscard]] char32_t severity_glyph(ui_severity severity) noexcept;
```

```cpp
// include/luil/ui/info_bar_element.h (severity.h와 text_block.h를 include한다. 비공개 배치 결과가 줄 구간을 든다)
inline constexpr float info_bar_minimum_height { 40.0f };  // 논리 픽셀
inline constexpr float info_bar_close_size { 24.0f };
// 동작 단추를 옆에 둘 때 글에 남아야 하는 폭이다. 모자라면 단추가 글 아래로 간다.
inline constexpr float info_bar_side_action_minimum_text { 200.0f };

struct info_bar_config
{
    // 막대와 두 단추의 owner다.
    std::u8string owner {};
    ui_severity severity { ui_severity::info };
    // 한 줄이다. 길면 끝을 줄인다. 비면 줄이 서지 않는다.
    std::u8string title {};
    // 폭에서 줄을 바꾼다. 규칙은 label의 `wrap`과 같다.
    std::u8string message {};
    // 본문의 최대 줄 수다. 0이면 제한이 없다. 넘치면 마지막 줄의 끝을 줄인다.
    std::size_t max_lines { 0 };
    // 글과 액션이 모두 있어야 동작 단추를 만든다.
    std::u8string action_label {};
    ui_action action {};
    // 있어야 닫기 단추를 만든다. 열려 있는지는 앱 상태다.
    ui_action close {};
    // 닫기 단추의 툴팁이자 접근 이름이다. 비면 기본 문구("닫기")다.
    std::u8string close_tooltip {};
    std::u8string close_access_name {};  // 닫기 단추의 접근 이름. 비면 툴팁 글
    // 접근 이름 앞에 붙는 심각도 낱말이다. 비면 기본 문구(정보·성공·경고·오류)다.
    std::u8string severity_name {};
    // 닫기 단추의 한 변과 동작 단추의 높이다(논리 픽셀). 0이면 `info_bar_close_size`와 스타일의 `control_height`다.
    float control_size { 0.0f };
    float minimum_height { 0.0f };       // 막대의 최소 높이. 0이면 `info_bar_minimum_height`
    std::u8string action_tooltip {};     // 동작 단추의 툴팁(보조 기술에는 도움말)
    // 거짓이면 동작 단추가 같은 자리에 꺼진 모양으로 선다. 누름·Enter가 없고 Tab이 건너뛰며 접근 비활성이다.
    // 툴팁은 그대로 떠 쓸 수 없는 까닭을 말할 수 있다.
    bool action_enabled { true };
};

struct info_bar_size
{
    float height { 0.0f };  // 논리 픽셀
    bool action_below { false };  // 동작 단추가 글 아래 줄에 서는가
};

class info_bar_element final : public ui_element
{
public:
    explicit info_bar_element(info_bar_config config);
    // 그 폭(논리 픽셀)에서 막대가 차지할 높이와 단추 자리다. arrange·draw와 같은 규칙이다.
    [[nodiscard]] static info_bar_size measure(const info_bar_config& config, const measure_context& context, float width);
    // arrange·draw·accessibility는 아래 규칙을 따른다.
    // 폭이 정해지지 않았으면(가로 stack의 자식) 답하지 않는다. 폭은 받은 폭이고 높이는 `measure`의 것이다.
    [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;
};
```

```cpp
luil::info_bar_config bar {};
bar.owner = u8"sync-error";
bar.severity = luil::ui_severity::error;
bar.title = u8"동기화하지 못했습니다";
bar.message = u8"서버에 닿지 않습니다. 연결을 확인한 뒤 다시 시도하세요.";
bar.action_label = u8"다시 시도";
bar.action = luil::make_message_action(retry_intent {});
bar.close = luil::make_message_action(dismiss_intent {});
column.add_fit(std::make_unique<luil::info_bar_element>(std::move(bar)));  // 폭에서 높이를 잰다
```

## 규칙

**구성.** root(`info_bar`)는 `access_role::alert` 몸통이다. 바탕·테·글리프·제목·본문은 root가 `draw_text_block`으로 직접 그린다. 접근 tree에 글 노드가 따로 서지 않는다. hit를 흡수한다(`set_hit_opaque`, 토스트와 같다). 자식은 최대 둘이고 owner는 셋 다 `config.owner`다.

- `info_bar_action`: `text_button_element`(normal). `action_label`과 `action`이 둘 다 있을 때만 만든다. 하나만 있으면 눌러도 아무 일 없는 단추라 만들지 않는다.
- `info_bar_close`: `button_element(codicons::icon_close, button_visual_role::toolbar)`. `close`가 있을 때만 만든다.
- 둘 다 손 모양 커서이고 **Tab 자리다.** 만료가 있는 토스트가 비운 까닭(곧 사라지는 알림)이 상주 알림에는 없다.
- kind 셋은 `ui_element_id.h`의 `end_of_library_kinds` 바로 위에 더한다.

**그리기.** 치수는 논리 픽셀이고 그릴 때 배율을 곱한다.

- 바탕은 `raised_background` 둥근 사각형(반지름 6)이고 테는 심각도 색의 1px 선이다. 글리프는 16 칸에 심각도 색으로 그린다. 제목은 semibold, 본문은 `body_text` 굵기이고 둘 다 `primary_foreground`다. 제목 굵기를 스타일 `title`이 아니라 고정하는 까닭은 그 기본이 regular라 본문과 갈리지 않아서다.
- 안쪽 가로 여백 12, 글리프와 글 사이 10, 오른쪽 부품 사이와 글 앞 간격 8이다. 맨 오른쪽 부품은 오른쪽 가장자리에서 8, 부품이 없으면 글이 12를 비운다.
- 글리프는 늘 그린다. 색만으로 뜻을 말하지 않는다(`badge_element::shows_glyph`와 같은 규칙).
- 움직임이 없다. 나타나고 사라지는 것은 앱이 tree에 싣고 빼는 것이라 움직임 줄이기와 무관하다.

| 심각도 | 테·글리프 색 | 고대비의 색 | 글리프 |
| --- | --- | --- | --- |
| info | `secondary_foreground` | 창 전경색 | `icon_info` |
| success | `success_accent` | hotlight | `icon_pass` |
| warning | `warning_accent` | 창 전경색 | `icon_warning` |
| error | `error_accent` | 창 전경색 | `icon_error` |

success가 키 컬러를 쓰지 않는 까닭은 앱의 강조색이 붉을 때 성공이 오류처럼 읽히기 때문이다.

고대비는 `raised_background`를 창 배경으로 접고 info·warning·error의 색을 같게 접는다(`high_contrast_palette_for`). 테가 경계를, 글리프가 뜻을 남긴다.

**높이와 줄바꿈.** `measure`와 arrange가 같은 식을 쓴다. arrange는 `slot.width / scale`로 다시 잰다(`label_element::arrange`와 같다).

- 글 폭은 폭에서 왼쪽 몫(12 + 16 + 10)과 오른쪽 몫(닫기, 옆에 선 동작 단추)을 뺀 값이다. 제목은 한 줄이고 끝을 줄인다. 본문은 `wrap`이고 `max_lines`를 따른다.
- 동작 단추는 옆에 둘 때 글 폭이 200 미만이면 글 아래 줄로 간다. 글의 왼쪽에 맞추고 본문과 8 떨어진다. 폭은 `text_button_element::preferred_size`가 답한다.
- 위·아래 여백은 `max(8, (최소 높이 - 한 줄 높이) / 2)`이다. 최소 높이는 `max(40, control_size)`다. 그래서 한 줄 막대는 최소 높이이고(한 줄 높이가 24 이하일 때) 첫 줄이 가운데 선다.
- 글리프와 닫기 단추, 옆에 선 동작 단추는 첫 줄의 가운데에 맞춘다. 여러 줄이면 막대 가운데가 아니라 첫 줄에 붙는다.
- 높이는 담는 쪽 몫이다. 모자라게 담으면 아래가 넘쳐 그려지고 자르지 않는다. 맞춤 담기(`add_fit`)가 규칙이다.
- **한 줄 배치**(`layout = info_bar_layout::inline_text`): 짧은 알림("저장했습니다 · 3개 파일")은 굵은 제목 뒤에 흐린(`secondary_foreground`) 본문을 같은 줄에 잇는다. 본문은 줄을 바꾸지 않고 `max_lines`를 읽지 않는다. 폭이 모자라면 본문의 끝부터 줄이고, 본문이 다 사라진 뒤에야 제목의 끝을 줄인다(제목 뒤 6을 띄운다). 높이는 늘 한 줄이다. 동작 단추의 옆·아래 경계(글 폭 200)는 쌓는 배치와 같다. `measure`가 두 글의 그려지는 폭(`title_width`·`message_width`)을 알려 준다.
- **막대별 최소 높이**(`minimum_height`): 0이면 40이고, 옆에 선 동작 단추가 그 안에 들지 않으면(모바일의 기본 크기) 단추가 드는 만큼 높다. 정하면 위·아래 여백의 바닥이 4이고, 값은 첫 줄에 선 것(한 줄 글, 닫기, 옆에 선 동작 단추) 중 가장 큰 높이 + 4 + 4보다 작아지지 않는다. 기본 글 크기(한 줄 19)와 데스크톱 크기에서 닫기 24만 서면 32까지, 동작 단추(28)가 옆에 서면 36까지 낮아진다(`control_size` 24면 32). 바닥을 8로 두면 한 줄 높이 19에 16을 더해 35라 32 막대가 서지 않는다 — 한 줄 높이에 이미 글 위아래 3.5씩의 여유가 있어 여백 6.5로도 글이 테에 붙지 않는다.
- 좁은 막대의 경계는 자른다. 글 폭이 0 이하이면 본문을 재지 않고(한 글자 폭으로 접어 막대가 끝없이 길어지지 않는다) 그리지 않는다. 글 아래로 간 동작 단추는 오른쪽 가장자리 안(8 안쪽)으로 줄인다. `control_size`가 0 이하이거나 유한하지 않으면 정하지 않은 것으로 읽는다.

**접근성.**

- root는 `alert`이고 이름은 심각도 낱말, 제목, 본문을 공백으로 이은 글이다(빈 것은 건너뛴다). 줄인 것과 상관없이 전체 글이다.
- 단추 둘은 `button`이다. 이름은 `action_label`과 `close_tooltip`(`close_access_name`이 있으면 그것)이고 Invoke를 낸다. UIA에서는 Text 아래에 Button이 선다(토스트와 같은 모양).
- 닫으면 앱이 막대를 짓지 않고, 막대 안에 있던 초점은 거둬진다([keyboard-focus-design.md](keyboard-focus-design.md)). 다음 Tab은 처음부터다. 어디로 옮길지는 앱이 `ui_frame::focus`로 정한다([deferred-focus-design.md](deferred-focus-design.md)).
- Esc는 처리하지 않는다. 막대는 초점 밖에서도 남는 글이다.

## 토스트

모서리에 쌓이는 잠깐의 알림이다. 형식은 [toast_element.h](../include/luil/ui/toast_element.h)의 `toast_config`·`toast_stack_config`다. 목록, 순서, 만료, 지우기는 앱 상태이고 라이브러리는 그리기와 알림만 맡는다. 앱은 만료 시각에 목록에서 빼고 frame을 다시 게시한다.

**단추.** `action_label`과 `action`이 있으면 동작 단추(`toast_action`)가, `dismiss`가 있으면 오른쪽 끝에 닫기 단추(`toast_close`)가 선다. 닫기의 이름은 `close_tooltip`이고 비면 정보 막대와 같은 "닫기"다. 단추를 눌러도 토스트는 스스로 사라지지 않는다.

**Tab 자리.** `duration`이 0인 토스트의 단추만 Tab 자리다. 만료가 있는 토스트의 단추에 Tab이 서면, 토스트가 사라질 때 초점이 갈 곳을 잃고 평소의 Tab 순서가 알림이 뜰 때마다 바뀐다.

**포인터로 누를 때.** 만료가 있는 토스트의 단추는 누름이 초점을 옮기지 않는다 (`ui_element::set_preserve_pointer_focus`). 초점을 받지도 거두지도 않아, 입력 칸에 글을 치다가 알림을 닫아도 그 칸에서 이어 친다. 남는 토스트의 단추는 Tab 자리라 다른 단추처럼 누름이 초점을 옮긴다.

**단추의 크기.** 동작 단추의 높이와 닫기 단추의 한 변은 스타일의 `controls.row_height`이고 시스템 글자 배율을 따른다. 내장 데스크톱 크기(`toast_close_size`, 24)보다 작아지지 않아, 빽빽한 스타일에서도 단추는 그대로다. 단추가 32보다 크면(터치 크기) 단추가 있는 토스트의 높이가 단추의 위아래 4씩을 더한 값으로 커지고, 글 폭 예약과 쌓는 배치가 그 값을 쓴다.

**명령으로 들어가기.** `ui_command::focus_toasts`를 액션으로 낸다. 키는 라이브러리가 정하지 않으므로 앱이 단축키(`app_command`)나 단추에 건다. `interaction_controller`가 받아 처리하고 플랫폼에는 넘기지 않는다. `app_host::post_ui_command`로 낸 것은 controller를 거치지 않아 아무 일도 하지 않는다.

- 활성 창의 첫 토스트 단추에 초점 테를 세운다. 그 창에 단추가 없으면 주 창의 것이다. 만료가 있는 토스트의 단추도 선다. 누를 단추가 없거나 가둠(modal)이 그것을 막으면 아무 일도 하지 않는다. 명령으로 이미 들어와 있어도 같다.
- Tab이나 누름으로 토스트 단추에 선 채 명령을 내면 초점은 그대로 두고 그 자리에서 들어간다. 그때의 온 자리는 그 단추다.
- 들어온 동안 Tab·Shift+Tab은 그 창의 토스트 단추 사이를 돈다. 앱의 `order_focus`는 묻지 않는다. Space·Enter가 단추를 누른다.
- Esc는 들어오기 전 자리로 돌아간다. 토스트는 닫지 않는다.
- 초점 단추가 사라지면(닫기, 동작 뒤 지우기, 만료) 온 자리로 돌아간다. `focus_on_removal`보다 앞선다. 온 자리가 없었거나 그 사이 사라졌으면 초점을 거둔다.
- 누름, 보조 기술, 창 전환처럼 다른 길로 토스트를 떠나면 온 자리를 잊는다. 명령 없이 Tab으로 들어온 남는 토스트에는 온 자리가 없다.

**시계 멈춤.** `attention`은 사용자가 그 토스트를 읽거나 다루는 중인가가 바뀔 때 나온다. 마우스·펜 포인터가 위에 있거나, 토스트를 누르고 있거나(터치 포함), 초점이 그 단추에 있으면 "중"이다. 겹치면 한 번만 알리고 모두 끝나야 거짓이다. 앱의 몫은 이렇다.

1. 참이면 그 토스트의 만료 판정과 다음 만료 예고를 멈추고 `toast_config::paused`를 세워 게시한다.
2. 거짓이면 `shown_at`을 멈춘 만큼 뒤로 밀고 `paused`를 내린다.
3. 모르는 id의 알림은 흘려보낸다. 다루는 중인 토스트를 앱이 지우면 거짓이 그 뒤에 온다.

`paused`를 따로 두는 까닭은 흐려짐, 다음 갱신 예고, 만료 뒤 누름 버리기를 라이브러리가 `shown_at + duration`으로 하기 때문이다. 알림만 받고 이 칸을 세우지 않으면 멈춘 토스트가 계속 흐려지고 누름이 버려진다. 멈춘 토스트는 불투명하게 서고 갱신을 예고하지 않으며 누름을 받는다. Tab 자리는 `duration`만 본다. `attention`을 주지 않은 토스트는 멈추지 않는다. 명령으로 들어간 뒤 만료되면 초점은 온 자리로 돌아간다.

**접근성.** 토스트는 `alert`이고 이름은 본문이다. 새로 서면 아래 결정 6의 길로 한 번 알린다. 단추 둘은 그 아래의 `button`이고 Invoke를 낸다. Tab 자리가 아닌 단추는 보조 기술의 초점 요청을 받지 않는다. 명령으로 옮긴 초점은 보통의 초점 알림이 된다.

## 결정

**1. 심각도 표현.** 중립 바탕에 심각도 색 테와 글리프로 말한다. 고대비가 바탕을 접어도 테와 글리프가 남고, 팔레트에 역할을 더하지 않는다. `notice_background`는 분홍 계열이라 info·success에 쓰면 오류처럼 읽힌다. 옅은 색 면으로 알리는 모양보다는 눈에 덜 띈다.

**2. 심각도 타입과 색·글리프 helper.** 공개 `ui_severity`와 비공개 `severity_paint.h`다. 막대·토스트·확인 대화 상자가 한 타입과 한 그림을 써 고대비 규칙이 갈라지지 않는다. `toast_severity`는 같은 타입의 별칭으로 남아 있다.

**3. 막대를 짓는 방식.** `info_bar_element` 한 클래스와 정적 `measure`다. 폭에서 높이를 한 곳이 답한다. stack으로 조립하면 줄 바뀐 높이를 답하지 못해 앱이 높이를 세야 한다. 높이만 받는 담는 쪽(고정 길이 칸)은 `measure`의 높이를 준다.

**4. 본문 줄바꿈.** `wrap`과 `max_lines`(기본 0, 제한 없음)다. 상주 알림은 긴 글이 본뜻이라 자르지 않고, 상한은 앱이 건다. 높이가 폭에 달려 창 크기와 회전에서 바뀌므로 담는 쪽이 `add_fit`이나 `measure`로 재야 한다.

**5. 동작 단추 자리.** 폭에 따라 정한다. 글 폭이 200 미만이면 글 아래, 아니면 오른쪽이다. 넓으면 막대가 한 줄로 낮게 서고 좁으면 글 폭이 지켜진다. 갈리는 경계는 순수 함수(`measure`의 `action_below`)가 정한다.

**6. 나타남 알림.** 막대는 `alert` 역할과 이름만 답하고 스스로 알리지 않는다. 알림은 접근성 공용 층이 한다. live region을 정하지 않은 `alert`는 assertive live region이라, 이름을 가진 막대가 새로 서면 `diff_access_snapshots`가 `live_region` 변화를 내고 UIA는 `LiveRegionChanged`로 옮긴다([접근성](accessibility-design.md)). 토스트도 같다. 첫 발행본은 기준선이라 처음부터 있던 막대는 알리지 않는다.

**7. 단추 크기.** `control_size` 한 칸이다. 0이면 닫기는 24, 동작 단추는 스타일의 `control_height`(데스크톱 28)다. 터치 앱이 한 값으로 단추와 최소 높이를 함께 올린다. 두 단추의 크기를 따로 주지는 못한다.

## 플랫폼

**Win32.** 막대는 UIA Text, 단추는 Button(Invoke)이다. 나타나면 `LiveRegionChanged`가 난다(결정 6). 고대비는 위 표를 따른다.

**Android.** Java 소스는 0줄이다. 그리기·hit가 모두 공용 층의 element라 JNI도 unsupported도 없다.

- 터치 앱은 `control_size`를 키운다. 모바일 데모는 `touch_height`(44)를 준다. hover가 없어 눌림 강조만 선다.
- 접근성은 Android에서 소비되지 않는다([number-input-design.md](number-input-design.md)와 같은 까닭). 심각도 낱말과 알림은 접근성 계층이 있는 플랫폼의 것이다.
- 회전하면 폭이 바뀌어 높이가 달라진다. 폭을 받아 매번 짓는 페이지가 다시 잰다.

## 다른 기능과의 관계

- **확인 대화 상자.** `ui_severity`와 `severity_paint.h`를 그대로 쓴다. 머리의 글리프 칸(24칸에 크기 20)과 접근 이름 앞에 붙는 심각도 낱말(화면에는 그리지 않는다)은 [확인 대화 상자 문서](message-box-design.md)가 정한다.
- **안내 풍선.** 단추 모양이 같다. 닫기는 `button_element`(`icon_close`, role `toolbar`, 손 모양 커서, Tab 자리)이고 동작은 글과 `action` 쌍이다([안내 풍선](teaching-tip-design.md)).
- **기본 문구.** "닫기"와 심각도 낱말은 [default-text-design.md](default-text-design.md)의 헤더에 있다.
- **배지.** `badge_paint.cpp`의 `tone_glyph`는 경고·오류 글리프를 따로 고른다. `severity_glyph`와 같은 글리프여야 한다.

## 확인

- [info_bar_element_tests.cpp](../tests/info_bar_element_tests.cpp): 단추가 서는 조건과 Tab 자리, hit 흡수, `measure`와 arrange가 같은 식인지, 글 폭 200의 경계, 접근 이름. 글리프는 root가 직접 그려 bounds가 없으므로 같은 첫 줄 식을 쓰는 닫기의 가운데로 잠근다. 측정기는 코드포인트마다 글자 크기의 절반 폭을 재고 글은 공백으로만 나뉜 ASCII라, 줄 나눔 규칙과 무관하게 줄 수가 정해진다.
- [info_bar_inline_tests.cpp](../tests/info_bar_inline_tests.cpp): 한 줄 배치가 본문부터 줄이는지, `minimum_height`가 다듬어지는 경계.
- [severity_paint_tests.cpp](../tests/severity_paint_tests.cpp): 네 심각도의 색과 글리프, 고대비에서 색이 같아져도 글리프는 모두 다른지.
- [raster_draw_tests.cpp](../tests/raster_draw_tests.cpp): 네 심각도의 테 색(info의 보조 글자색은 알파가 있어 바탕과 섞인 값이다), 바탕, 단추의 자리. raster 시험은 글꼴을 싣지 않아 글리프 픽셀은 볼 수 없다.
- [toast_element_tests.cpp](../tests/toast_element_tests.cpp)·[toast_layout_tests.cpp](../tests/toast_layout_tests.cpp): 토스트의 자리, 흐려짐, 만료 뒤 누름.
- [toast_interaction_tests.cpp](../tests/toast_interaction_tests.cpp): 토스트의 Tab 자리, 닫기 단추의 자리와 접근 tree, 명령으로 들어가고 돌아오는 규칙, `attention`과 `paused`.
- [accessibility_tests.cpp](../tests/accessibility_tests.cpp): 접근 tree에서 막대 아래 단추 둘이 서는지, 새로 선 live region의 알림. [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp): 막대가 Text로 이름을 내고 단추 Invoke가 메시지를 나르는지.
- [demo_gallery_tests.cpp](../tests/demo_gallery_tests.cpp)·[mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 데모 페이지에서 닫은 막대가 다시 열 때까지 사라지고, 폭이 바뀌면 다시 재는지.

## 범위 밖

- 닫은 뒤 초점 이동. 앱의 `ui_frame::focus`다.
- 시간이 지나 저절로 닫히는 막대. 토스트의 몫이거나 앱이 시각으로 지운다.
- 동작 단추 둘 이상, 링크가 든 본문, 사용자 지정 글리프, 나타나고 사라지는 움직임.
- 여러 막대를 쌓는 컨테이너. 앱의 세로 stack이다.
- 심각도 색·글리프 helper의 공개. 앱은 팔레트 역할을 쓴다.
- 심각도별 옅은 바탕(결정 1).
