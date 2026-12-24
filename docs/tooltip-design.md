# 문자열·커스텀·마크다운 툴팁

`set_tooltip(text)`는 기존 한 줄 설명이다. `set_tooltip_content(tooltip_config)`는 UI tree를 내용으로 받으며,
`make_markdown_tooltip`은 마크다운을 측정·배치한 내용을 만든다. 앱이 열림 상태나 타이머를 따로 관리할 필요가 없다.

```cpp
button->set_tooltip(u8"변경을 저장합니다");
button->set_tooltip_content(luil::make_markdown_tooltip({
    .text = u8"### 변경 저장\n\n**수정한 내용**을 저장합니다.\n\n"
            u8"```cpp\nsave_document();\n```\n\n[자세히 보기](app:help)",
    .activate_link = [](std::u8string_view destination) -> luil::input_action {
        return luil::make_app_action(open_help_intent { std::u8string { destination } });
    },
}, 320.0f));
```

글 tooltip의 상자는 높이 22, 양옆 여백 5다(논리 픽셀). 글꼴 높이의 1.25배가 22를 넘으면(큰 `small_font_size`나 시스템
글자 배율) 상자를 그 높이로 키우고 여백도 같은 비율로 늘려, 글이 상자 밖으로 나가지 않는다. 글이 작아져도 상자는 22보다
낮아지지 않는다.

`open_help_intent`는 앱이 정의한 메시지다. 콜백은 input thread에서 액션만 만들며 URL을 직접 열거나 UI 상태를
고치지 않는다. 앱은 목적지를 보고 문서를 열거나 HTTP 링크를 시스템 브라우저에 보내는 등 자기 정책으로 처리한다.
콜백이 없으면 링크는 표시만 한다. [widgets 예제](../examples/widgets/controls_section.cpp)의 링크는 카운터를 더한다.

## 마크다운

MD4C 0.5.2로 CommonMark를 파싱한다. 제목·문단·강제 줄 바꿈·굵게·기울임·인라인 코드·코드 블록·목록·인용·
구분선·일반/참조/자동 링크와 취소선을 지원한다. 코드 블록은 고정폭 글꼴이며 언어별 구문 강조는 하지 않는다.
HTML은 글로 표시하고 이미지에는 대체 글을 사용한다. 스크립트를 실행하거나 외부 이미지 자원을 가져오지 않는다.

`markdown_element`는 툴팁 밖에서도 쓸 수 있다. `preferred_size`가 주어진 폭에서의 높이를 답하고 `arrange`가
줄 배치와 링크 영역을 확정한다. 링크 안에 강조가 섞여도 하나의 클릭 대상이며, 줄 바꿈 뒤의 실제 글 영역만 맞힌다.
보조 기술에는 블록마다 조각 하나로 서서 문단과 제목 단위로 옮겨 갈 수 있다 ([역할](accessibility-design.md#role과-uia-control-type)).
`parse_markdown`은 렌더링 없이 블록·본문·서식·링크를 읽을 때 쓴다.

### 긴 본문의 비용

tree는 게시마다 새로 지으므로 `markdown_element`도 그때마다 글을 해석하고 블록을 배치한다. 블록 배치는 전역 배치 cache가
받지만 그 cache는 512항목이라, 블록이 그보다 많은 글은 앞 블록이 뒤 블록에 밀려 게시마다 모두 다시 shape한다. 긴 본문을
띄우는 앱은 `markdown_cache` 하나를 쥐고 그 본문의 `markdown_config::cache`에 frame마다 넘긴다. 글이 같으면 해석을, 폭과
배율·글꼴·줄 나눔 정책 같은 배치 조건이 같으면 블록 배치를 다시 쓴다. 화면 밖 블록도 배치는 한다. 스크롤 길이와 링크의
자리가 모든 블록의 높이에서 나오기 때문이다. 그리기는 잘린 자리 밖의 블록을 건너뛴다.

마크다운은 남이 보낸 글일 수 있어 한도(`markdown_limits`)를 둔다. 구간(`markdown_span::link`)이 링크 주소를 저마다
담으므로, 한도가 없으면 긴 주소 하나를 문자 참조·번갈아 붙인 강조·참조 정의 재사용으로 수없이 복제해 짧은 글이
메모리를 다 쓴다.

| `markdown_limits` | 기본값 | 넘으면 |
| --- | --- | --- |
| `max_bytes` | 16 MiB | 해석하지 않고 원문을 서식 없는 블록 하나로 낸다 |
| `max_link_bytes` | 8 KiB | 그 링크는 글만 남는다 |
| `max_total_link_bytes` | 4 MiB | 구간이 담는 주소의 합을 넘기는 링크는 통째로 글만 남는다 |

던지지 않고 물러서는 것은 받은 글 하나가 앱을 끝내지 않게 하려는 것이다. 맞닿은 같은 서식·같은 링크의 구간은
하나로 합친다. `markdown_element`는 기본 한도로 읽는다.

## 커스텀 내용과 모양

임의의 내용을 넣을 때는 `tooltip_config::content`에 독립 UI tree를 준다. 내용은 배율 **1**의 논리 좌표로 배치하고,
root의 `bounds()`를 내용 크기로 쓴다. 원점은 자유이며 같은 tree를 여러 요소·창·DPI에서 공유할 수 있다.
게시 후 내용도 불변이다. 글꼴이나 스타일 치수를 바꾸어 재측정할 때는 내용을 다시 짓는다.

내용에 `label_element`, `markdown_element`, `image_element`, `stack_element`, `panel_element` 등을 조립할 수 있다.
클릭 액션은 기존 `set_action`을 쓴다. tooltip은 클릭·커서·세로 휠을 처리하며 텍스트 편집이나 키보드 초점을 넘기지는 않는다.
편집기·키보드 탐색이 필요한 독립 판은 [ui_popup](popup-overlay-design.md)을 사용한다.

| `tooltip_config` | 기본값 | 뜻 |
| --- | --- | --- |
| `content` | 없음 | 논리 좌표로 배치한 내용 tree |
| `delay` | 500ms | 포인터 진입부터 표시까지의 시간 |
| `padding` | 8 | 내용 주위 여백 |
| `gap` | 3 | 대상과 상자 사이 거리, 위로 뒤집을 때 포인터와 상자 사이 거리 |
| `corner_radius` | 4 | 모서리 반지름 |
| `shadow` | 0.16 | 그림자 진하기, 0~1 |
| `background` | `tooltip_background` | 팔레트에서 고르는 배경색 |
| `border` | `tooltip_border` | 팔레트에서 고르는 테두리색 |

치수는 논리 픽셀이다. 음수·비정상 실수 치수는 0, 음수 지연은 즉시 표시로 다듬는다.
색 선택자는 그릴 때 호출하므로 밝음·어둠·고대비 전환을 따른다. `make_markdown_tooltip`의 세 번째 인자로 모양을 줄 수 있다.

## Hover와 입력 수명

- 유효한 커스텀 내용이 있으면 문자열 대신 그린다. `set_tooltip_content({})`로 지우면 문자열 표시로 돌아간다.
  빈 tree·배치하지 않은 root·숨은 root·크기가 없는 root는 없는 내용이다. 비활성 요소도 설명을 표시한다.
- 표시된 뒤에는 원래 요소, 툴팁 상자, 둘 사이의 좁은 간격을 건너도 열린 채로 유지한다. 이 영역을 모두 벗어나거나
  표면 이탈·활성 상실·Esc·다른 키 입력이 오면 닫는다. 끌기 중에도 표시하지 않는다.
- 포인터 hover로 뜬 툴팁은 **툴팁이 나타나는 순간의 포인터 자리**에 놓는다. x는 포인터 x이고 y는 커서 그림
  아래(포인터 y + 논리 20px)다. 자리는 hover가 시작될 때 기록하고, 지연이 끝나기 전에 같은 요소 안에서 움직이면
  마지막 자리로 갱신한다. 한 번 뜬 상자는 포인터를 따라 움직이지 않으며, 다른 요소에서 hover가 새로 시작되면 새
  자리에 다시 놓는다. 이 자리는 `interaction_snapshot::hover_point`에 실린다.
- 아래로 넘치면 커서를 가리지 않게 포인터 y보다 `gap`만큼 위로 뒤집는다. 상자는 표면 root 영역 안으로 민다.
- 포인터 자리가 없으면(자리를 싣지 않는 Windows 창 버튼 hover) 대상의 보이는 영역 아래에 놓고, 아래로 넘치면
  대상 위로 뒤집는다.
- 툴팁을 세우는 것은 마우스·펜 hover와 Windows 창 버튼 hover뿐이다. 키보드 초점·보조 기술·터치는 hover 시계를
  세우지 않아 툴팁이 뜨지 않는다. 터치는 hover를 남기지 않는다.
- 그리기·hit test·간격 건너기·커서는 모두 `ui_tree::place_tooltip`의 같은 답을 쓴다. 포인터 자리가 대상과 상자
  사이를 잇는 간격 안에 있으므로, 포인터를 곧장 상자로 옮겨 링크를 누를 수 있다.
- 표면보다 긴 내용은 세로 휠로 읽는다. 스크롤 범위는 내용 높이와 실제 내용 영역 높이로 계산한다.
- 툴팁 영역의 포인터·클릭·휠은 뒤 화면으로 새지 않는다. 같은 링크에서 눌렀다 떼야 실행하며, 누르는 동안
  대상이 없어지거나 링크 목적지가 바뀌거나 입력이 유실되면 실행하지 않는다. 같은 id의 대상은 새 frame에서도
  클릭을 이어간다. 마크다운 링크 id에는 목적지도 포함한다. 클릭 액션에는 내용 tree 기준 좌표가 전달된다.
- 표시 전에는 지연 끝 시각을 예약하고 표시 중에는 내용의 `next_update`도 예약한다. 숨은 내용은 타이머를 깨우지 않는다.
- 툴팁의 hover·눌림·스크롤은 `tooltip_interaction`으로 분리한다. 내용과 주 화면에 같은 id가 있어도 섞이지 않으며,
  `interaction_for_surface`가 다른 표면의 툴팁을 거른다. 키보드 초점과 접근 tree는 주 화면에 남는다.
- 툴팁은 hover 동안만 살고 초점과 단추를 받지 않는다. 단추가 있는 상주 안내는 [안내 풍선](teaching-tip-design.md)이다.
- 보조 기술이 읽을 요약은 대상의 `set_tooltip`에 둔다. Windows UIA는 이 문자열을 `HelpText`로 제공한다.
  기존 접근성 이름의 우선순위는 바뀌지 않는다.

## 누름을 통과시키는 칸

표의 상태 아이콘처럼 **설명만 보이고 누름은 행의 것**이어야 하는 칸이 있다. 칸에 tooltip을 달면 그 칸이 hit가
되어 행의 누름·두 번 누름·우클릭·길게 누르기를 가로챈다. `set_tooltip_passthrough(true)`는 그 칸을 hit test에서
빼고 tooltip만 남긴다.

```cpp
auto status { std::make_unique<icon_element>(status_id, icon) };
status->set_tooltip(u8"빌드 산출물이 오래되었습니다");
status->set_tooltip_passthrough(true);
```

- 포인터 아래의 hit는 칸 아래의 행이다. hover·누름·커서·끌기는 모두 행의 것이다.
- `ui_tree::tooltip_passthrough_at`이 hit test와 같은 순서(뒤에 그린 것부터, 자르는 컨테이너 존중)로 칸을 찾는다.
  칸보다 위에서 누름을 받는 것이 먼저 걸리면 칸의 tooltip은 없다 — 위에 겹친 단추의 자리를 칸이 설명하지 않는다.
- 찾은 칸은 `interaction_snapshot::tooltip_owner`에 실린다. tooltip을 세우는 것·지연·포인터 자리·Esc 닫기는
  `hovered` 대신 이 값을 쓴다. 칸이 없으면 비어 있고 이전처럼 `hovered`의 tooltip이다.
- 행에 tooltip이 있어도 칸 위에서는 칸의 것이 이긴다. 더 좁은 자리의 설명이다.
- 칸은 자기 tooltip만 뜻이 있다. tooltip이 없는 통과 칸은 아무것도 아니다.

가상 목록 행의 설명은 `virtual_list_item::tooltip`이다. 행 전체의 것이며 흐린 행에도 뜬다 — 왜 고를 수 없는지
알리는 자리다. 보조 기술은 이 글을 행의 도움말(UIA `HelpText`)로 읽는다.

## 요소 안의 칸

트리맵·히트맵처럼 칸이 많은 요소는 칸마다 자식 요소를 짓지 않고 칸 단위 tooltip을 낸다 (`ui_element::set_regions`,
`region_at`). 칸이 바뀌면 hover가 새로 시작하고, 칸의 글이 요소의 tooltip보다 앞선다. 규칙은
[요소 안 칸의 hover와 tooltip](region-hover-design.md)에 있다.

## 컨트롤 설정의 툴팁

안쪽 요소를 앱이 만들지 않는 컨트롤은 그 요소에 `set_tooltip`을 부를 길이 없다. 그래서 설정에 글을 둔다.

- `tab_item::tooltip`: 탭 한 개의 툴팁이다. 줄어든 긴 이름의 전체나 아이콘만 보이는 탭의 이름을 보인다.
- `info_bar_config::action_tooltip`, `toast_config::action_tooltip`: 동작 단추의 툴팁이다 (단축키·결과 설명).
- `markdown_config::link_tooltip`: 도착 주소에서 링크의 툴팁을 짓는다. 빈 글을 돌려주면 그 링크는 툴팁이 없다 —
  앱 안 링크(`app:`)는 비우고 바깥 주소만 보이는 식이다.

탭과 동작 단추는 글이 비면 툴팁이 없다. 마크다운 링크만 다르다. `link_tooltip`을 비우면 주소 그대로가 툴팁이다.
마크다운은 남이 보낸 글일 수 있고 `[https://a.example](https://b.example)`처럼 보이는 글이 다른 곳을 말할 수 있어,
앱이 아무것도 정하지 않았을 때 주소가 보여야 한다. [편집 칸의 링크](text-link-design.md)와 같은 장치다. 감추는 것은 앱이
빈 글을 돌려주어 고른다. 주소는 링크의 접근 값(`value`)으로도 싣고, 감춘 링크에는 값도 없다. 툴팁이 있는 요소는 hit가
되므로 표시만 하는 링크 위의 누름은 아래 요소로 가지 않는다.

`activate_link`에 오는 주소는 scheme을 거르지 않은 원문이다. 여는 앱은 `open_url`(기본으로 http·https·mailto만 연다)을 거치거나
scheme을 확인한다. `app:` 같은 앱 scheme을 링크로 쓰는 길이 있어 파서가 버리지 않는다. 다만 `open_url`이 어떤 scheme으로도
열지 않는 글자(빈칸·따옴표·`<`·`>`·백틱·제어 문자)가 든 주소는 링크로 세우지 않고 글만 남긴다. 눌러도 아무 일이 없는
링크가 서지 않는다.

툴팁이 있으면 다른 툴팁과 같은 길(지연·배치·hover 수명)이다. 보조 기술에는 도움말(`help`)로 읽히고 이름은 그대로 보이는
글(탭 이름·단추 라벨·링크 글)이다.

## 검증

[markdown_element_tests.cpp](../tests/markdown_element_tests.cpp)가 CommonMark·엔티티·참조 링크·강조가 섞인 링크,
줄 바꿈 hit test, 100%·150%·200% DPI의 간격 통과·링크 클릭·뒤 화면 격리·Esc·입력 취소·내용 교체·스크롤을 확인한다.
[tooltip_tests.cpp](../tests/tooltip_tests.cpp)는 모양·지연·애니메이션·경계 배치·잘라내기와 100%·150%·200%의
포인터 자리 배치·가장자리 밀기·뒤집기·포인터 자리 기록 규칙을,
[uia_provider_tests.cpp](../tests/uia_provider_tests.cpp)는 HelpText 요약을 검증한다.
[tooltip_passthrough_tests.cpp](../tests/tooltip_passthrough_tests.cpp)는 통과 칸 위의 누름·두 번 누름·우클릭·터치
길게 누르기가 행에 가는 것, 칸·행·흐린 행의 tooltip 대상과 도움말, 위에 겹친 단추가 칸을 가리는 것을 확인한다.
[tooltip_fields_tests.cpp](../tests/tooltip_fields_tests.cpp)는 탭·정보 막대·토스트의 설정 툴팁과 마크다운 링크의
지은 툴팁이 요소에 붙고 도움말로 읽히는지, 이름이 그대로인지, 빈 값은 툴팁이 없는지를 확인한다.
MD4C 원본·버전·SHA-256은 [third_party/md4c/version.json](../third_party/md4c/version.json)에 고정하고 MIT 고지를 함께 설치한다.
