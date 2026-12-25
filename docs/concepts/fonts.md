# 글꼴과 아이콘 글리프

`luil/text/fonts.h` 또는 `luil/luil.h`를 포함하면 공개 API를 사용할 수 있다.

```cpp
const auto families = luil::installed_font_families();
luil::set_ui_typeface_families({ u8"Pretendard", u8"Malgun Gothic", u8"Segoe UI" });
```

목록은 DirectWrite에서 읽은 UTF-8 가족 이름이며 정렬과 중복 제거를 거친다. 조회에 실패하면 빈 목록을 반환한다. 기본 UI 글꼴은 앞에서부터 설치된 가족을 선택하며, 빈 목록이나 사용할 수 없는 이름만 지정하면 Segoe UI를 사용한다. 앱 시작 전에 설정한다. 호출 시 내부 글꼴 캐시를 비우지만 이미 만들어진 화면과 글꼴 객체를 갱신하지는 않는다.

고른 글꼴에 없는 글자(한글·한자·이모지)는 기본으로 시스템이 사용자 언어에 맞는 대체 글꼴을 고른다. PC마다 다른 대체 글꼴이 나오지 않게 하려면 `luil::set_ui_fallback_families({ u8"Pretendard", u8"Malgun Gothic" })`로 대체 가족을 앞에서부터 정한다. 그 글자를 담은 첫 가족이 답이고 모두 없으면 시스템이 고른다. 앱 가족(`register_font_family`)이 같은 이름의 설치된 가족보다 앞서고, 굵기·기울임은 가족 안에서 가장 가까운 face다. 바꾸면 글꼴 cache와 글 배치 cache를 비워 다음 배치부터 새 순서로 재고 그린다. 빈 목록이면 시스템이 고른다.

창은 만들 때 글꼴 registry의 글자 대체 해석기를 세운다 (한글·이모지처럼 고른 글꼴에 없는 글자). 창 없이 배치·그리기를 하는 프로세스는 `luil::scoped_registry_font_fallback`을 **배치 전에** 세워 같은 해석기를 얻고, 그것이 사라지면 앞의 해석기로 돌아간다 ([창 없는 frame 그리기](../frame-render-design.md)).

## 시스템 텍스트 크기

글자 크기는 `scaled_font_size`를 지나 시스템의 텍스트 크기를 따른다. Windows는 설정 > 접근성 > 텍스트 크기(`UISettings.TextScaleFactor`, 100%~225%)를 시작할 때 읽고, 바뀌면(`TextScaleFactorChanged`, 놓치면 `WM_SETTINGCHANGE`) 다시 읽는다. Android는 시스템의 비선형 글자 확대 표를 읽는다. 바뀌면 플랫폼이 모든 창의 metrics를 다시 보낸다 — 앱은 그 메시지에서 다시 배치한다. 대표 배율은 `window_metrics::text_scale`(12 논리 픽셀 글자의 배율)이다. 아이콘과 여백은 키우지 않는다. 마크다운 본문과 마크다운 툴팁도 글자 크기와 줄 높이가 같은 길을 지난다. 단추·체크 줄·메뉴 항목처럼 글이 서는 컨트롤의 줄 높이는 같은 배율로 커진다(`scaled_control_height`, 메뉴는 `menu_row_height`). 여러 줄 텍스트 칸의 줄은 배율이 1보다 클 때만 글자가 커진 만큼 커진다. 자리를 세는 앱은 `menu_item_height`나 `text_area_line_height` 같은 상수 대신 높이 함수(`menu_row_height`, `text_area_element::line_height_for`)를 쓴다. 다른 고정 높이 화면을 아직 옮기지 못한 앱은 `window_config::follow_text_scale`을 꺼 물러설 수 있다.

## 굵기와 앱 글꼴 가족

글의 굵기(`font_weight`, 100~900과 그 사이 값)와 기울임(`font_slant`)은 `text_font`·`label_config`·스타일의 `metrics.fontWeights`로 지정한다. 그 굵기의 진짜 face를 찾고, 없으면 획 덧칠·눕힘으로 메운다. 가변 글꼴은 `wght` 축으로 요청한 굵기를 그대로 낸다. 직접 `SkFont`를 짓는 element는 `apply_font_style(font, style)`로 굵기를 건다.

```cpp
luil::register_font_family(u8"Pretendard", {
    luil::load_typeface_file(u8"assets/Pretendard-Regular.otf"),
    luil::load_typeface_file(u8"assets/Pretendard-Bold.otf"),
});
luil::set_ui_typeface_families({ u8"Pretendard", u8"Segoe UI" });
```

`register_font_family`는 파일·바이트로 읽은 face를 OS에 설치하지 않고 한 가족 이름으로 묶는다. 등록한 이름은 설치된 가족처럼 기본 UI 글꼴 목록·설정의 글꼴 가족·설치 목록에 나오고, 같은 이름이면 설치된 가족보다 앞선다. 규칙 전체는 [글꼴 굵기와 기울임](../font-style-design.md)에 있다.

## 아이콘 폰트

`glyph_element`는 폰트의 Unicode 코드포인트 하나를 가운데 정렬해 그린다. 폰트를 생략하면 실행 파일에 내장된 Codicons를 사용한다.

```cpp
#include <luil/luil.h>
#include <luil/generated/codicons.h>
#include <memory>

auto icon = std::make_unique<luil::glyph_element>(
    luil::ui_element_id { luil::application_element_kind(0) },
    luil::glyph_config {
        .glyph = luil::codicons::icon_search,
        .font_size = 20.0f,
        .description = u8"검색",
    });
```

컨테이너에서 아이콘의 칸을 배정한다. `font_size`는 논리 픽셀이며 화면 배율이 적용된다. 글리프의 실제 윤곽을 칸 중앙에 놓고 칸 밖은 잘라낸다. 색을 생략하면 테마의 `primary_foreground`를 사용하며 `.color = luil::make_ui_color(80, 160, 240)`으로 지정할 수 있다. `description`이 비어 있으면 장식이고, 설명이 있으면 보조 기술에 이미지로 노출한다. 왼쪽 클릭 액션을 건 글리프는 단추로 노출한다([누를 수 있는 그림](../accessibility-design.md#element-설명)).

다른 TTF/OTF 아이콘 폰트는 시스템에 설치하지 않고 파일이나 바이트에서 읽는다. 반환된 `sk_sp<SkTypeface>`는 원본 데이터를 소유하고 복사 시 참조를 공유하므로, 앱에서 한 번 읽어 보관한 뒤 여러 element에 전달한다.

```cpp
const auto icons = luil::load_typeface_file(std::filesystem::path { u8"assets/내아이콘.ttf" });
if (icons != nullptr)
{
    luil::glyph_config config {
        .glyph = U'\uE001', // 해당 폰트의 매핑에 있는 Unicode 코드포인트
        .font_size = 24.0f,
        .typeface = icons,
    };
    // 이 config로 glyph_element를 만든다.
}
```

`load_typeface_bytes(std::span<const std::uint8_t>, face_index)`는 메모리의 폰트를 읽는다. 파일 로더도 선택적인 `face_index`를 받으며 기본값은 0이다. 읽기 실패·손상된 데이터·잘못된 face index는 `nullptr`를 반환한다. 로딩 성공 여부를 확인한 뒤 전달한다. `glyph_config::typeface == nullptr`는 내장 Codicons를 선택한다는 뜻이다.

`glyph`는 폰트 내부 글리프 색인이 아니다. 0이나 잘못된 Unicode 값, 지정한 폰트에 없는 문자는 그리지 않는다. 아이콘의 의미가 달라질 수 있으므로 시스템 폰트 대체는 하지 않는다.

직접 그리는 element에서는 기존 `draw_centered_glyph`와 `SkFont`를 사용할 수 있다. 내장 폰트도 공개 함수 `luil::load_codicon_typeface()`로 얻을 수 있다. 일반 텍스트처럼 기준선과 글자 전진 폭으로 그리려면 이 폰트로 `SkFont`를 만들고 기존 `draw_text`/`measure_text`에 UTF-8 문자열을 전달한다. 이 일반 텍스트 경로는 기존의 폰트 대체 규칙을 따른다. 상자에 맞춰 정렬·줄 바꿈·말줄임·테두리까지 label과 같은 규칙으로 놓으려면 `text_font::typeface`에 이 폰트를 넣고 `draw_text_block`을 쓴다 ([직접 그리는 글](../text-block-design.md)).

드래그의 기본 대상 강조를 앱에서 직접 그리려면 payload의 `suppress_drop_highlight`를 `true`로 설정한다. 대상 테두리와 목록·탭의 drop 배경이 사라지고 hit test와 drop 액션은 유지된다. ghost는 별도의 `custom_visual`로 제어한다.
