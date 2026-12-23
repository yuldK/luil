# 메뉴 항목의 표현력

메뉴 항목이 아이콘과 체크 표식을 함께 보이고, 일부 켜짐·설명 줄·묶음 제목을 그리고, 오른쪽 글이 단축키인지 부가
정보인지 보조 기술에 맞게 알린다. 새 칸은 모두 비어 있는 것이 기본이고, 그때의 그림·높이·폭·접근 정보는 전과 같다.

## 공개 형식

```cpp
enum class menu_item_kind { action, check, radio, header };   // header: 누르지 않는 묶음 제목
enum class menu_trailing_kind { shortcut, detail };

struct menu_item_config
{
    // ... 기존 칸
    bool mixed { false };                 // check의 일부 켜짐. checked보다 앞선다
    menu_trailing_kind trailing_kind { menu_trailing_kind::shortcut };  // shortcut_text의 뜻
    std::u8string description {};         // 글 아래 흐린 한 줄
};

struct menu_config
{
    // ... 기존 칸
    bool separate_mark_column { false };  // 표식 칸을 아이콘 칸과 따로 둔다
};

[[nodiscard]] constexpr bool menu_item_selectable(const menu_item_config& item) noexcept;
[[nodiscard]] float menu_item_height_for(const menu_item_config& item) noexcept;
```

## 규칙

- **표식 칸.** 기본은 글 앞 칸 하나(`menu_mark_column`, 22)다. 체크는 표식만, 라디오는 점만 그리고 아이콘은 그리지
  않는다(지금과 같다). `separate_mark_column`이 참이면 표식 칸과 아이콘 칸이 따로 서고 체크·라디오 항목도 자기
  아이콘을 그린다. 메뉴 전체의 열 구성이라 모든 항목의 글 시작 자리가 같고, `width_for`가 한 칸만큼 넓다.
- **일부 켜짐.** `check`의 `mixed`는 `checked`보다 앞서 가운데 줄(대시)로 그리고, 접근 정보는 `checked`와 함께
  `mixed`를 싣는다(UIA `ToggleState_Indeterminate`). 다음 상태는 앱이 정한다. OS 트레이 메뉴는 macOS에서 섞임
  표시, Win32에서는 켬으로 보인다(Win32 메뉴에는 일부 상태가 없다).
- **설명 줄.** 글 아래에 작은 글자로 한 줄 그린다. 그 항목의 줄이 스타일의 메뉴 줄(`menu_item_height`)에서 `menu_description_height`(16, 글자 크기에 따라
  `menu_row_height`처럼 큰다)만큼 높아지고, 높이(`height_for`)·배치·popup 크기가 모두 `menu_item_height_for`를 쓴다.
  글·표식·단축키·화살표는 위 줄에 그대로 선다. 꺼진 항목의 까닭이라 꺼진 색이 아니라 `secondary_foreground`로
  그린다(고대비에서는 창 글자색이다). 보조 기술에는 도움말(UIA HelpText)로 나가고 꺼진 항목에서도 읽힌다. 키보드가
  꺼진 항목을 건너뛰는 규약은 그대로다. 폭은 설명도 담는다(본문 크기로 재므로 작은 글자에는 조금 넉넉하다).
- **묶음 제목.** `header` 항목은 `ui_element_kind::menu_header`로 서서 메뉴 항목 kind가 아니다. 그래서 ↑↓·강조·
  hover 하위 메뉴·기본 항목(`default_key`)이 세지 않고, 접근 키·첫 항목 고르기는 `menu_item_selectable`로 거른다.
  눌리지 않고, 흐리게 그리지 않으며(꺼진 것이 아니라 제목이다), 보조 기술에는 이름만 있는 글(`static_text`, UIA
  Text)이라 메뉴 항목 수·위치에 들지 않는다. 글 자리는 다른 항목의 글 시작과 같다. 설명 줄은 쓰지 않는다. OS 트레이
  메뉴에서는 흐린 항목으로 선다.
- **오른쪽 글의 뜻.** `shortcut`(기본)이면 `access_info::accelerator_key`(UIA AcceleratorKey)로, `detail`이면
  도움말로 알린다. 설명 줄과 부가 정보가 함께 있으면 도움말은 설명, 부가 정보 순서다. 그림은 둘 다 같다.
- **구분선은 물리 픽셀 줄에 선다.** 구분선 여백(`menu_separator_height`, 9)의 한가운데는 배율 1에서 반 픽셀이라
  안티앨리어싱으로 그으면 두 줄에 반씩 번졌다. 안티앨리어싱 없이 `round(scale)` 줄(적어도 하나)을 반올림한 자리에
  긋는다. 스크롤 영역 가장자리 구분선과 같은 그리기다.

## 확인

[menu_item_detail_tests.cpp](../tests/menu_item_detail_tests.cpp)가 제목의 kind·역할·↑↓ 건너뛰기·접근 키와 기본 항목,
일부 켜짐·단축키·부가 정보·설명의 접근 정보, 배율 1·1.5·2에서 설명 줄의 높이·배치·폭 일치, 표식 칸을 따로 둔
폭과 라디오 점 자리(raster), 배율 1·1.25·1.5·2에서 구분선이 온전한 `round(scale)` 줄인 것(raster)을 확인한다. [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp)는 Text 제목·
Indeterminate·AcceleratorKey·HelpText를 확인한다.
