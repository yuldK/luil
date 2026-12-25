# SVG와 Lottie

SVG와 Lottie는 픽셀이 아니라 그림을 그리는 명령을 담은 형식이다. luil은 둘을 픽셀로 펴지 않는다. SVG는 한 번 기록한 그림(`SkPicture`)으로, Lottie는 시각을 받아 장면을 그리는 값으로 들고, 그릴 때마다 화면 배율대로 다시 그린다. 높은 배율의 창이나 [확대·축소하는 보기](zoom-view-design.md)에서 키워도 선이 날카롭다.

API는 [`include/luil/ui/image_decode.h`](../include/luil/ui/image_decode.h)의 `decode_svg_bytes`·`load_svg_file`·`decode_lottie_bytes`·`load_lottie_file`이고, 값은 [`include/luil/ui/image_element.h`](../include/luil/ui/image_element.h)의 `ui_image`와 `ui_lottie`다.

## 빌드 옵션

셋 다 Skia 패키지의 기능별 아카이브를 쓰고, 기본은 끈다 (skia-prep `docs/skia-build.md` 6장).

| 옵션 | 쓰는 아카이브 | 끈 구성 |
| --- | --- | --- |
| `LUIL_ENABLE_SVG` | `svg` `skshaper` `skresources` | `decode_svg_bytes`·`load_svg_file`이 빈 값과 `unsupported_format` |
| `LUIL_ENABLE_LOTTIE` | `skottie` `sksg` `jsonreader` `skresources` `skshaper` | `decode_lottie_bytes`·`load_lottie_file`이 빈 값과 `unsupported_format` |
| `LUIL_ENABLE_TEXT_SHAPING` | `skparagraph` `skshaper` `skunicode_icu` `skunicode_core` `harfbuzz` | SVG의 `<text>`와 Lottie의 글자 레이어가 primitive shaper로 그려진다 |

공개 API는 옵션과 무관하게 같다. 끈 기능은 아카이브를 링크하지 않고 고지에도 싣지 않는다 (고지는 패키지의 `NOTICE.json`이 기능마다 적은 것을 고른다 — [소비자 계약](concepts/consumer-contract.md)).

**켠 기능도 앱이 부르지 않으면 실행 파일에 들어오지 않는다.** 진입점이 따로 떨어진 파일(`src/ui/svg_decode.cpp`·`src/ui/lottie_decode.cpp`)에 있고, 그리기는 그 파일들을 참조하지 않기 때문이다.

- SVG의 그림은 `SkPicture`라 그리기는 Skia 본체만 쓴다.
- Lottie의 장면은 `lottie_backing`이라는 가상 함수 하나를 거쳐 그린다 (`src/ui/image_backing.h`). `image_element`가 Skottie를 직접 부르면 이미지를 그리는 모든 앱이 Skottie를 링크하게 된다.

## SVG

### 크기

`ui_image`의 `width`·`height`는 뿌리 `<svg>`의 고유 크기(CSS 픽셀)다.

1. `width`·`height`가 절대 단위면 그것이다.
2. 한 변만 적었거나 퍼센트면, 나머지 변을 `viewBox`의 비율로 채운다.
3. 둘 다 없으면 `viewBox`의 크기다. 아이콘 SVG는 대개 이 모양이다.
4. 그래도 크기가 없으면 `no_pixels`다.

고유 크기는 컨테이너 크기를 0으로 두고 잰다. 그래야 퍼센트가 0이 되어 "적지 않았다"와 같은 갈래로 온다. 한 변이 100만을 넘는 SVG는 단위를 잘못 적은 파일로 보고 거절한다.

`image_decode_options`의 `max_width`·`max_height`는 그 크기를 비율대로 줄인다. 벡터라 메모리를 아끼는 값은 아니고, 그림 자신의 좌표계(칸 맞추기의 비율, `image_config::source`의 좌표)를 정한다. 기록은 줄인 크기로 늘이거나 줄여 그린다. `max_source_pixels`는 문서가 품은 그림에 건다(아래 상한 절). `incomplete`는 뜻이 없다. 잘린 XML은 반쪽 그림이 아니라 문서가 아니므로 `unsupported_format`이다.

### 기록

문서를 풀어 `SkSVGDOM`을 세우고, 고유 크기를 컨테이너로 두어 한 번 `SkPictureRecorder`에 그린다. 값이 드는 것은 DOM이 아니라 그 기록이다.

- DOM은 그릴 때마다 상태를 바꾼다. `SkPicture`는 만들어진 뒤 바뀌지 않아, logic thread가 만든 값을 UI thread가 그려도 새 동기화가 없다 (`ui_image`의 계약).
- 기록을 다시 그리는 비용은 경로 수에 비례한다. 아이콘 수준에서는 같은 크기의 래스터와 큰 차이가 없지만, 복잡한 일러스트를 큰 목록에 수백 개 놓을 때는 `make_rgba_image`로 미리 편 그림이 싸다.

### 그리기

`image_element`는 `ui_image`가 기록을 들고 있으면 픽셀을 뽑지 않고 그 기록을 다시 그린다.

1. 조각(`image_source_rect`)과 목적 사각형(`image_destination`)은 래스터와 같은 계산이다.
2. 목적 사각형으로 자른다. 래스터의 strict 제약이 하는 일을 벡터에서는 자르기가 한다 — 자르지 않으면 조각 밖의 그림이 칸에 그려진다.
3. 그림 자신의 좌표를 목적 사각형으로 옮겨(`translate`·`scale`) 기록을 그린다.

`image_sampling`은 뜻이 없다. 뽑을 픽셀이 없다.

### 자원과 글자

- **밖의 자원을 열지 않는다.** `<image href>`의 파일·네트워크 경로는 그리지 않는다. SVG 하나를 여는 일이 디스크와 네트워크를 건드리는 길이 되면 안 된다. `data:` URI만 풀고, 그것도 픽셀 상한을 건 뒤 디코딩 때 미리 풀어(`kPreDecode`) 기록에 픽셀로 담는다. 그릴 때 풀면 UI thread가 코덱을 돈다.
- `<text>`는 플랫폼의 글꼴 관리자(`platform_font_source().make_uncached_manager()`)로 그린다. 모양 잡기는 아래 텍스트 절을 본다.

### 범위

Skia SVG 모듈의 범위를 따른다. `<style>` 블록의 CSS, SMIL 애니메이션(`<animate>`), 스크립트는 없다. 필터는 일부만 있다. 아이콘과 일러스트 수준의 SVG는 그리지만, 웹에서 받은 임의의 SVG를 브라우저와 같게 그리는 것이 목적이라면 [웹뷰](webview-composition-design.md)가 맞다.

HTTP 응답의 `image/svg+xml`은 image가 아니라 bytes 갈래다 ([HTTP client](http-client-design.md)). image 갈래는 래스터 디코더가 푸는 몸이라, 앱이 bytes를 받아 `decode_svg_bytes`로 연다.

## Lottie

### 값

`ui_lottie`는 크기(`w`·`h`), 한 바퀴의 길이(`(op - ip) / fr`), 장 빠르기(`fr`), 바퀴 수를 들고, 장면은 참조로 나눠 든다. 파일은 바퀴 수를 나르지 않으므로 기본은 끝없이 돌고(`image_plays_forever`), 앱이 `with_play_count`로 바꾼다. 장면은 다시 읽지 않는다.

크기와 상한(`max_width`·`max_height`)의 뜻은 SVG와 같다. 길이나 장 빠르기가 없는 파일은 `no_pixels`, JSON이 Lottie가 아니면 `unsupported_format`이다.

### 재생

`image_config::lottie`에 놓고 재생은 `image_config::playback`이 정한다. 움직이는 이미지와 같은 시계이고 규칙도 같다 ([움직이는 이미지](image-anim-design.md)). Lottie가 유효하면 `image`·`animation`보다 이긴다.

어느 장면인지는 `lottie_frame_at(duration, frame_rate, play_count, elapsed)`가 정한다. 그리기와 `next_update`가 이 한 함수를 부른다.

- **시간을 `1 / frame_rate` 간격의 장으로 자른다.** Skottie는 장 사이도 보간해 그릴 수 있지만, 그러면 다음 경계가 언제나 "지금"이 되어 창이 쉬지 않는다. 파일이 적은 장 빠르기가 저작 도구가 본 그림이다. 30 fps Lottie는 초당 서른 번만 창을 깨운다.
- 한 바퀴의 장 수는 `ceil(duration × frame_rate)`다. 마지막 장은 길이의 끝 바로 앞이다 — 끝 시각에는 레이어가 이미 끝나 빈 그림일 수 있다.
- 바퀴 수가 양수면 그만큼 돈 뒤 마지막 장에 서고 예고하지 않는다. 0은 1로 본다.
- 길이나 장 빠르기가 양수가 아니거나 한 바퀴가 한 장이면 언제나 첫 장이고 예고가 없다.

### 그리기와 thread

장면은 시각으로 옮길 때마다 바뀐다(`seekFrameTime`). 구현(`skottie_scene`)은 옮기고 그리는 두 걸음을 자물쇠 하나로 묶는다. 같은 값을 두 창이 서로 다른 시각으로 함께 그려도 엉뚱한 장면이 끼지 않는다.

그리기는 SVG와 같이 목적 사각형으로 자르고 장면을 그림 자신의 좌표(`{0, 0, width, height}`)에 그린다.

자원 규칙(밖의 경로를 열지 않고 `data:` URI만 상한을 걸어 미리 푼다)과 글자 레이어의 모양 잡기는 SVG와 같다. 구조와 품은 그림의 상한은 아래 상한 절을 본다. 표현식(expressions)과 Skottie가 지원하지 않는 효과는 그리지 않는다.

## 상한

SVG와 Lottie는 받은 파일을 그대로 열 수 있어야 한다. 파일 크기 상한(256 MiB)만으로는 작은 파일 하나가 메모리와 stack을 다 쓰는 것을 막지 못하므로, 아래를 더 건다. 상한을 넘은 문서는 일부를 빼고 그리지 않고 통째로 거절한다. 반쯤 그린 그림은 원래 그런 그림과 구별되지 않는다.

앱이 바꾸는 것은 둘이다. 둘 다 0이 기본값이고, 내리는 것도 올리는 것도 된다.

| `image_decode_options`의 칸 | 기본값 | 무엇의 상한인가 |
| --- | --- | --- |
| `max_source_pixels` | 64 million 픽셀 | 품은 그림 한 장과, 문서가 품은 그림을 모두 합한 픽셀 |
| `max_document_elements` | 100만 | 참조를 펼친 SVG 요소 수와 Lottie 객체 수에, 적은 양보다 불어나는 일([불어나는 일](#불어나는-일))을 더한 값 |

올리면 그 문서가 쓰는 메모리와 시간은 앱의 책임이다. 메모리와 시간은 이 값에 비례해 늘고, Skia가 문서를 짓고 그리는 동안에는 취소를 물을 자리가 없다. 취소가 닿지 않는 그 시간을 묶는 것이 이 상한이다. `max_document_elements`는 40억에서 멈춘다. 훑으며 세는 수의 곱이 64비트를 넘지 않는 값이다. 깊이 상한은 stack을 지키는 값이라 열지 않는다. 넘긴 결과가 느린 그림이 아니라 잡을 수 없는 종료다.

### 품은 그림

`data:image/...;base64,`로 품은 래스터 그림은 luil의 provider(`src/ui/embedded_images.h`)가 연다. Skia의 `DataURIResourceProviderProxy`에 그림을 맡기면 머리에 적힌 크기 그대로 펴서, 픽셀 상한이 닿지 않는다. 잘 눌린 큰 그림은 작은 문서로도 그만큼의 메모리를 잡는다.

- 코덱으로 머리만 읽어 `max_source_pixels`(기본 64 million 픽셀)를 보고, 넘지 않으면 그 코덱으로 편다.
- **문서가 품은 그림을 모두 합한 픽셀에도 같은 상한을 건다.** 한 장씩만 보면 상한 바로 아래의 그림을 여러 장 담아 넘긴다. 같은 URI는 한 번만 펴고 한 번만 센다.
- Lottie는 움직이는 그림의 장을 재생하며 모두 들 수 있어 장 수를 곱해 세고, 장이 1024개를 넘으면 거절한다. Skia의 장 재생기가 뒤쪽 장을 청받으면 앞 장을 재귀로 풀 수 있기 때문이다. SVG는 첫 장만 그린다.
- 넘으면 `too_many_pixels`(장 수는 `animation_too_large`)다. 읽지 못하는 그림은 실패가 아니라 그리지 않는다.
- 펴기 전마다 취소를 묻는다. SVG는 그리면서 그림을 열므로 그린 뒤에도 묻는다.

### 문서의 구조

Skia의 SVG 모듈과 Skottie는 문서를 재귀로 짓고 그린다. 깊이에 상한이 없으면 작은 파일 하나가 잡을 수 없는 stack 넘침으로 앱을 끝내고, 같은 것을 두 번씩 부르는 사슬은 단마다 시간이 두 배가 된다. 그리는 안에서는 접을 자리도 없다. 그래서 Skia에 넘기기 **전에** 바이트를 재귀 없이 한 번 훑는다.

| | SVG | Lottie |
| --- | --- | --- |
| 깊이 256 | 겹친 요소에 `<use href>`, `url(#…)`, gradient·pattern·filter의 `href`를 따라간 것을 잇는다. filter 안에서는 primitive가 이어받는 것도 잇는다 | 겹친 `{`·`[`에 `refId`를 따라간 것을 잇는다. 효과, 도형을 바꾸는 항목, `parent`도 잇는다 |
| 그리기 하나에 모이는 색 표 | 한 filter에서 이어진 색 표와 그림이 여섯을 넘으면 거절 | 백엔드의 한도를 넘을 수 있으면 CPU 표면에 그린다 |
| 100만 (`max_document_elements`) | 참조를 펼친 요소 수. `fill`·`stroke`의 pattern은 이어받는 도형마다 센다. 여기에 거듭 그리는 filter와 합치는 `clipPath`의 일을 더한다 | `refId`를 펼친 객체 수. 여기에 도형 항목의 일을 더한다 |
| 순환 | 자기를 다시 거치는 참조는 거절 | 자기를 다시 부르는 precomp는 거절 |

거절은 `unsupported_format`이다. 상한은 Skia가 실제로 거치는 것보다 작게 재지 않도록 잡는다.

- **같은 `id`를 여럿이 쓰면 가장 큰 것을 잰다.** 어느 것이 불릴지는 모듈이 그 요소를 세우는지에 달렸다. 하나를 골라 재면 얕은 것 뒤에 깊은 사슬이 숨는다. 그 가운데 하나라도 자기를 다시 거치면 순환이다.
- **pattern 칠은 이어받는다.** pattern 안의 도형이 바깥 `<g>`의 `fill`·`stroke`를 받아 다음 pattern으로 들어가므로, pattern으로 칠한 요소의 깊이는 안의 겹침에 pattern의 깊이를 **더한** 것이다. gradient는 내용을 그리지 않아 더하지 않는다.

**문서를 여는 thread와 그리는 thread의 stack은 512 KB 이상이어야 한다.** 보조 thread의 기본 stack이 그 크기인 플랫폼이 있어, 깊이 상한은 그 안에서 짓고 그리고 놓아도 여유가 남게 잡았다. 앱이 stack을 더 작게 정한 thread에서는 열지 않는다. stack이 넘치면 오류 값이 아니라 프로세스가 끝난다.

한 단에 드는 stack은 자리마다 크게 다르다. 상한 하나를 가장 비싼 자리에 맞춰 낮추면 평범하게 겹친 문서까지 거절되므로, 상한은 두고 비싼 자리를 여러 단으로 센다.

| 자리 | 단 | 까닭 |
| --- | --- | --- |
| SVG `pattern` | 12 | 칠하는 도중에 그리기 한 벌이 안에서 다시 돈다 |
| 이어받는 filter primitive 하나 | 8 | 결과를 청하면 앞의 것을 재귀로 짓는다 |
| `clip-path`, `mask`, `<text>`·`<tspan>`·`<textPath>` | 2 | 그리는 도중에 다른 요소의 내용을 짓거나 단마다 글의 문맥을 든다 |
| Lottie 레이어 효과, 레이어 스타일 하나 | 8 | 레이어를 무늬로 다시 그리는 효과가 있고, 그림자는 앞의 것을 넓어진 면에 다시 그린다 |
| Lottie 도형을 바꾸는 항목(merge, trim path 따위), `parent` 하나 | 1 | 앞의 것을 하나씩 감싸거나 부모의 변환을 따라간다 |

아래 다섯은 **나란히 적혀 있어도** 이어진 만큼 재귀한다. 겹친 깊이만 재면 얕고 긴 문서가 상한을 비켜 간다. 반대로 개수를 그대로 세면 정상 파일이 거절되므로, 실제로 이어지는 것만 센다.

- **filter primitive**는 `in`·`in2`·`result`를 따라가 가장 긴 갈래를 잰다. 그림자를 여럿 겹친 filter는 그림자마다 primitive가 여럿이지만 이어지는 것은 겹치는 걸음뿐이다. 입력을 적지 않았거나 모르는 이름을 적으면 바로 앞의 결과를 받는 것으로 본다.
- **Lottie의 `parent`**는 레이어 배열마다 부모를 따라간 가장 긴 사슬을 잰다. 레이어 수백 개가 한 부모를 두어도 한 단이다. 번호를 읽지 못했거나 겹치거나 순환하면 부모를 적은 레이어를 모두 이은 것으로 본다.
- **다른 레이어를 읽는 레이어**는 읽히는 레이어를 자기 안에서 짓는다. displacement map 효과가 번호로 부르는 것과 매트가 그렇다. displacement map이 읽는 것이 다시 displacement map이면 그 수만큼 이어지고, 돌아오면 순환이다.
- **도형을 바꾸는 항목**은 같은 배열에 적은 수만큼 앞의 도형을 감싼다. 도형 자체와 칠은 몇이든 세지 않는다.
- **Lottie의 효과**는 그 레이어가 부르는 precomp까지 감싸는 것으로 본다. 표현식이 읽는 조절 값(`… Control`, `Pseudo/…`)은 그리는 것이 없어 세지 않는다.

SVG 모듈은 `style`의 선언을 이름이 같은 속성과 똑같이 읽는다. `style` 안에 다시 `style`을 적은 것은 모듈이 재귀로 읽으므로 16겹을 넘으면 거절한다.

따라가는 속성과 키의 목록, 자리마다의 단수는 지금 고정한 Skia의 동작에 맞춘 것이다. Skia 핀을 올릴 때 견주는 절차는 [의존성 버전 변경](skia-build.md#의존성-버전-변경)에 있다.

훑는 것은 상한을 재는 데 필요한 만큼만 읽고 문법은 Skia가 본다. XML은 UTF-16과 ISO-8859-1도 읽고, 속성 값의 문자 참조와 JSON 이름의 escape를 푼다. 문서가 선언한 entity는 Skia의 XML 해석기가 거절한다.

#### 다르게 읽히는 글

훑는 쪽과 Skia가 같은 글을 다르게 읽으면 잰 값이 뜻을 잃는다. 작은 문서가 상한을 비켜 가 프로세스를 끝낸다. 그래서 **Skia가 읽는 그대로 읽고, 똑같이 읽는다고 할 수 없는 문서는 거절한다**(`unsupported_format`). 정상 문서가 쓰지 않는 표기만 골랐다.

Lottie에서 거절하는 것:

- **글에 NUL이 든 문서.** Skottie는 이름을 NUL까지만 견주므로 `"mn":"ADBE Pro Levels2\u0000x"`를 levels로 읽는다. 어느 이름이 상한에 걸리는지 가리지 않고, 화면에 보일 글에 들었어도 거절한다.
- JSON에 없는 escape와, 십육진수 네 자리가 아닌 `\u`.
- `inf`·`nan`·`+1`·`0x10`처럼 JSON의 수가 아니거나 단정밀도 실수의 범위를 넘는 수. Skia의 해석기는 못 읽은 수를 플랫폼의 함수에 넘겨 받아들이기도 한다.
- 레이어의 번호(`ind`·`parent`·`tp`, displacement map이 부르는 것)와 종류(`ty`·`tt`·`mm`)를 지수나 긴 소수로 적은 것. 해석기가 단정밀도로 셈해 버리므로 어느 정수가 되는지가 끝자리에 달린다. `1.0`처럼 짧은 것은 같은 셈으로 읽는다.

SVG에서 거절하는 것:

- `<!DOCTYPE>` 안에서 이름 공간(`xmlns…`) 말고 다른 속성을 선언한 `<!ATTLIST>`. 해석기가 그 기본값을 요소의 속성으로 채워 넘긴다.
- filter primitive의 `style`에 적은 `in`·`in2`·`result`. 같은 이름의 속성과 겹치면 어느 쪽이 남는지가 차례와 값에 달린다.
- `style` 선언의 이름이나 값이 ASCII가 아닌 글자로 시작하거나 끝나는 것(글꼴 선언은 뺀다). 모듈이 그 바이트를 떼어 내는지가 `char`의 부호, 곧 플랫폼에 달렸다.

나머지는 Skia에 맞춰 읽는다. filter 안에서는 모듈이 아는 primitive만 사슬을 끊고, `url (#a)`의 빈칸과 이름 속의 따옴표와 앞에 0을 채운 문자 참조를 받고, 읽히지 않아 버려지는 값이 앞에 적은 값을 덮었다고 보지 않는다. 같은 열쇠나 같은 `id`를 거듭 적은 것은 거절하지 않고 가장 무거운 것으로 잰다.

### 그리기 하나에 모이는 텍스처

Skia는 색만 바꾸는 필터를 바로 그리지 않고 뒤로 미뤄 합친다. 그 가운데 색 표를 쓰는 것은 하나마다 텍스처를 더하므로, 이어 적은 수만큼이 그리기 하나에 모인다. **Skia의 Direct3D 12 백엔드는 그리기 하나에 텍스처 여덟까지만 다룬다.** 넘으면 Debug 패키지는 단언으로 프로세스를 끝내고, Release 패키지는 배열 밖을 읽는다. 오류로 돌아오지 않으므로 그 전에 문서에서 센다.

| | 세는 것 | 상한 | 넘으면 |
| --- | --- | --- | --- |
| SVG filter | 입력을 따라간 가장 무거운 갈래의 그림 하나와 `feComponentTransfer`의 수. 입력이 둘인 primitive(`feBlend`·`feComposite`·`feDisplacementMap`)는 두 갈래를 한 번에 읽어 더한다 | 6 | 거절 |
| Lottie 색 효과 | 레이어의 색 표 수(levels 하나에 1이나 2, tritone·toner는 1)에 그 레이어가 부르는 precomp의 것을 더한 가장 무거운 길 | Direct3D 1, Metal·Vulkan 9, 모르는 백엔드 1 | CPU 표면에 그린다 |
| Lottie 셰이더 효과 | 효과 하나가 읽는 그림과 레이어 | 6 | CPU 표면에 그린다 |

- **SVG의 여섯은 여덟에서 둘을 뺀 값이다.** filter의 결과를 자리에 놓는 그리기에 가위의 mask와, 섞을 때 읽는 바탕이 더 든다. 사이에 낀 primitive가 앞의 표를 털어 내는지는 값에 달려, 털지 않는 것으로 본다. 나란한 갈래는 저마다 따로 그려지므로 그림자를 몇 겹 겹쳐도 모이지 않는다.
- **Lottie의 상한은 백엔드가 그리기 하나에 다루는 수에서 일곱을 뺀 값이다.** 표가 없는 그리기도 작은 도형이나 글리프의 atlas 네 쪽, 정지점이 많은 gradient, 가위의 mask, 바탕을 함께 읽을 수 있다. Direct3D는 여덟에서 하나가, Metal과 Vulkan은 열여섯에서 아홉이 남는다. 판정은 [`src/ui/lottie_backend.h`](../src/ui/lottie_backend.h)에 있다.
- **SVG는 거절하고 Lottie는 우회한다.** 한 filter에 색 표를 여섯 번 잇는 SVG는 평범하지 않지만, 색 효과를 둘 건 Lottie 레이어는 흔하다. CPU 그리기에는 이 한도가 없어, `skottie_scene`이 화면에 보일 자리만큼의 메모리 표면에 같은 변환으로 그린 뒤 그림 한 장으로 얹는다. 결과는 같고 그리는 비용이 GPU에서 부르는 thread로 옮는다.
- **깊이 상한은 이것을 대신하지 못한다.** 깊이는 stack을 지키는 값이라 filter primitive를 서른한 단까지 받지만, 텍스처는 여덟에서 끝난다. 반대로 색 표를 쓰지 않는 색 필터(`feColorMatrix` 따위)는 몇이 이어져도 텍스처를 더하지 않아 깊이만 본다. 둘을 따로 재고 어느 쪽이든 먼저 넘는 것이 거절한다.
- **앱이 옮기지 못한다.** 넘긴 결과가 느린 그림이 아니라 프로세스의 종료다.
- **SVG의 상한은 플랫폼을 가리지 않고, Lottie의 우회는 그릴 때 가린다.** SVG는 열 때 거절하는데 여는 자리는 어느 렌더러가 그릴지 모른다. Lottie는 색 표의 수를 장면에 들고 있다가 `draw`가 받은 canvas의 백엔드를 보고 정한다. 메모리 표면의 canvas면 우회할 것이 없고, 명령만 적는 canvas처럼 context가 없거나 한도를 정하지 않은 백엔드(OpenGL 따위)면 가장 좁은 Direct3D의 한도로 본다. 셰이더 효과가 읽는 것은 상한을 넘었는지만 재어 두므로 백엔드를 가리지 않는다.
- Vulkan·Metal·OpenGL 백엔드는 프로그램을 세울 때 texture sampler의 수를 장치의 한도와 견주어, 넘으면 그 그리기만 뺀다. Vulkan이 보장하는 가장 작은 한도와 Metal의 한도가 16이므로 여덟 이하인 그리기는 그 안에 든다.

### 불어나는 일

요소 수에 비례하는 일은 요소 수의 상한이 묶는다. 아래는 적은 양은 그대로인데 일이 두 배씩, 또는 제곱보다 빠르게 는다. 요소 몇 개만큼의 일인지로 바꿔 요소 수(Lottie는 객체 수)에 더하므로 상한은 `max_document_elements` 하나이고, 앱이 그 값을 바꾸면 함께 움직인다.

| 자리 | 일이 느는 까닭 | 더하는 값 |
| --- | --- | --- |
| SVG filter | 한 결과를 여럿이 받으면 받는 만큼 다시 그린다. 앞의 결과를 두 번씩 받는 사슬은 단마다 두 배다 | 32 × (primitive를 그리는 수 − 적힌 primitive의 수) |
| SVG filter에서 이어받은 흐림(`feGaussianBlur`) | 하나마다 앞의 것을 더 넓어진 면에 다시 그린다 | filter를 부르는 자리마다 256 × 이은 수³ |
| Lottie 레이어에 건 흐림·그림자 효과, 그림자·바깥 빛 스타일 | 위와 같다. 효과와 스타일은 하나로 이어진다 | 레이어마다 256 × 건 수³ |
| SVG `clipPath` | 자식의 윤곽을 하나씩 합친다 | 점² × (합치는 수 + 2) ÷ 1024 + 가로지르는 자리² ÷ 65536 |
| Lottie repeater(`rp`) | 앞에 적은 칠을 사본 수만큼 곱하고, 거듭 적으면 곱이 겹친다 | 칠마다 1 + 점 ÷ 4에 사본 수(1024까지)를 곱한 것 |
| Lottie pucker(`pb`), 모서리 둥글리기(`rd`), trim(`tm`) | 윤곽의 점을 다시 짓는다. pucker는 걸 때마다 더하는 점이 두 배다 | 걸 때마다 그때까지의 점 ÷ 4 |
| Lottie offset(`op`) | 윤곽마다 제 가장자리와 합친다 | 윤곽마다 점⁴ ÷ 262144 |
| Lottie merge(`mm`), 한 레이어의 마스크 여럿 | 앞에서부터 하나씩 합친다. 이어 붙이기만 하는 `mm` 1과 윤곽이 하나뿐인 것은 뺀다 | 점⁴ ÷ 262144. 자리를 아는 윤곽이 있으면 아래처럼 센 것과 견주어 작은 쪽 |

기본값 100만에서 열리는 경계는 이렇다.

- 두 번씩 받는 filter 사슬 열네 단. 그 filter를 쓰는 요소마다 다시 세므로 열 단이면 서른 요소까지다. primitive를 한 번씩만 그리고 흐림이 없는 filter는 더하는 값이 0이다.
- 이어진 흐림과 그림자 열다섯. 셋씩이면 레이어나 요소 약 140개, 하나씩이면 약 3800개까지다. 그림자를 겹친 filter는 갈래마다 흐림이 하나라 하나로 센다.
- `clipPath`의 떨어진 사각형 약 400개, 스스로 가로지르지 않는 경로 하나면 점 약 18000개.
- 1024번 되풀이하는 repeater 두 겹은 거절되고, 1024번과 325번은 열린다.
- offset을 건 점 약 700개짜리 경로 하나, merge로 합치는 사각형 도형(`rc`) 약 90개.

이 값은 평범한 문서와 거리가 멀다. 저작 도구가 내보내는 `clipPath`는 사각형이나 경로 하나가 대부분이고, offset과 merge는 점이 많아야 수백 개인 도형에 쓴다. 정말로 더 큰 문서를 여는 앱은 `max_document_elements`를 올린다.

- **종류마다 다른 작업량을 같은 단위로 환산한다.** 위 식은 선이 여러 번 가로지르거나 사각형이 모두 겹치는 경우까지 고려한다. 실제로 만나는 점이 적은 문서에서는 작업량을 더 크게 잡을 수 있다.
- **같은 수의 흐림도 한 레이어에 이어질수록 작업량이 커진다.** 흐림 열여섯을 이은 레이어 하나는 막고, 효과를 셋씩 건 레이어가 백 개인 문서와 하나씩 건 레이어가 이천 개인 문서는 연다. 색만 바꾸는 효과, 레이어의 모양으로 잘리는 안쪽 그림자와 안쪽 빛은 자리를 넓히지 않아 세지 않는다. 흐림의 크기는 키프레임으로 움직이므로 보지 않는다.
- **윤곽을 합치는 일은 점보다 가로지르는 자리에 달렸다.** 선 n개가 서로 모두 가로지르면 자리가 n²이고, 합치는 일은 그 제곱이다. SVG는 경로의 점이 문서에 그대로 있어 실제로 센다. 곧은 선은 만나는지를, 곡선은 조절점을 감싼 사각형이 겹치는지를 본다. 다른 자식과는 자리를 알고 떨어져 있으면 0, 겹치거나 모르면(읽지 못하는 `transform`, 단위를 적은 길이, 요소에 다시 걸린 `clip-path`) 두 점 수의 곱이다. 글자는 하나를 점 24개로 보고 모두 겹친 것으로 본다. `transform`은 이어 적은 목록까지 모듈과 같은 규칙으로 읽고, 하나라도 다르게 읽힐 수 있으면 읽지 못한 것으로 친다.
- **Lottie의 merge와 마스크는 움직이지 않는 경로만 자리를 센다.** 키프레임을 따라 움직이는 점은 언제 겹칠지 알 수 없어 모두 가로지르는 것으로 본다. 경로와 그것을 감싼 묶음의 변환이 모두 고정된 값이면 합치는 배열의 좌표로 옮겨 SVG와 같은 방법([`src/ui/vector_work.h`](../src/ui/vector_work.h))으로 센다. 표현식이나 `slots`를 쓴 값, 열쇠를 거듭 적은 값, `rc`·`el`·`sr`처럼 경로로 적지 않은 도형은 자리를 모르는 것이고, 앞의 모든 선과 가로지르는 것으로 본다. 모서리 둥글리기·trim·pucker·offset을 지난 윤곽이 섞이면 세지 않고 점⁴ ÷ 262144를 쓴다.
  - 하나를 합칠 때마다 (그때까지의 점 + 앞에서 가로지른 자리)² ÷ 1024 + 새로 가로지른 자리² ÷ 65536을 더한다. 가로지른 자리는 합친 결과의 점이 되어 뒤의 합치기마다 다시 거친다.
  - 같은 자리에 겹쳐 놓인 선은 짝의 수² ÷ 16을 더한다. 합치는 쪽이 겹친 것끼리 거듭 견주어, 만나는 자리의 수보다 일이 훨씬 빠르게 는다.
  - offset은 자리를 알아도 점⁴ ÷ 262144다. 넓힌 가장자리가 어디서 만나는지는 적힌 자리로 알 수 없고, 점이 같은 고리와 톱니의 일이 크게 달라 둘을 가르는 점의 수가 없다.
- **자리를 세는 일에도 상한이 있다.** 문서마다 견주는 선의 짝을 2의 28제곱까지로 묶고, Lottie는 경로를 읽는 일과 모으는 선도 여기서 뺀다. 다 쓰면 모두 가로지르는 것으로 돌아간다.
- **키프레임이 정하는 수는 가장 큰 값으로 센다.** 사본 수와 별의 꼭짓점 수는 키프레임의 가장 큰 값이고, 곡선이 양 끝을 넘어서거나 값을 `slots`에서 가져오면 Skottie가 멈추는 값(사본 1024, 꼭짓점 10만)이다.
- 도형을 바꾸는 항목은 뒤에 올 칠뿐 아니라 앞에 적은 칠에도, 안쪽 묶음의 칠에도 따로 걸린다. 그 수만큼 더한다.
- filter와 `clipPath`의 일은 적힌 자리가 아니라 부르는 자리마다 센다.

### 남는 위험

- 걸리는 시간은 상한 안에서도 문서의 내용과 그리는 크기에 달렸다. 상한에 가까운 문서는 열거나 한 장을 그리는 데 오래 걸릴 수 있다. 짓는 동안에는 취소가 닿지 않으므로 받은 문서는 worker thread에서 열고, 더 짧게 묶으려면 `max_document_elements`를 내린다.
- **상한 안의 문서를 CPU로 그릴 때 한 장의 시간은 면의 넓이에 비례한다.** 흐림과 그림자는 수로만 세고, 면의 크기는 그릴 때 정해져 문서를 훑어서는 알 수 없다. 넓은 흐림을 건 레이어가 많은 문서를 큰 면에 그리면 한 장이 오래 걸린다. 그릴 때 해상도를 낮추면 정상 문서가 흐려지므로 낮추지 않는다.
- 흐림을 건 묶음(`<g filter>`, precomp)을 겹친 것은 묶음마다 따로 센다. 겹친 단수는 깊이의 상한이 묶는다.
- 윤곽을 굵히고 깎는 `feMorphology`의 일은 반지름에 비례한다. 반지름은 따로 세지 않는다.
- 아래는 적은 양에 비례해 이 상한이 따로 세지 않는다: 글의 모양 잡기, 품은 SkSL 셰이더의 계산.
- 점선은 획의 길이를 조각 길이로 나눈 만큼 조각이 난다. 짧은 조각을 적은 긴 획 하나가 조각 약 100만 개까지 만든다. 그 위는 Skia가 점선을 버린다.
- Lottie의 zigzag(`zz`)는 지금 Skottie가 그리지 않아 깊이로만 세고 일로는 세지 않는다. Skia 핀을 올려 그리게 되면 셈을 더한다.
- offset과 pucker가 점을 늘리는 비율, 겹친 글자가 가로지르는 자리는 어림이다. 장식이 많은 글꼴의 글자를 겹쳐 자르면 세는 것보다 일이 많다.
- 품은 글꼴(`data:font/...`)은 플랫폼의 글꼴 해석기에 그대로 간다.

## 텍스트 모양 잡기

SVG의 `<text>`와 Lottie의 글자 레이어는 공장(`SkShapers::Factory`)을 받지 않으면 primitive shaper로 그린다. 글자마다 cmap 글리프 하나라, 아랍어 이어 쓰기·bidi·인도계 문자의 재배치·ZWJ 이모지·옛한글 조합이 깨진다. skia-prep은 svg·skottie 아카이브가 HarfBuzz를 참조하지 않게 세웠으므로, 모양 잡기는 공장을 넘길 때만 선다.

`LUIL_ENABLE_TEXT_SHAPING`을 켠 구성은 `text_shaping_factory()`(`src/ui/text_shaping_harfbuzz.cpp`)가 HarfBuzz 공장을 넘긴다.

- ICU는 링크하지 않고 실행 시점에 플랫폼의 것을 연다. Windows는 System32의 `icu.dll`(Windows 10 1903)이나 `icuuc.dll`(1703), Android는 NDK의 `libicu.so`(API 31, Android 12)다. ICU 데이터를 싣지 않아 패키지와 실행 파일이 수십 MB 늘지 않는다.
- ICU가 열리지 않을 때 `LUIL_ENABLE_TEXT_SHAPING_FALLBACK`을 함께 켠 구성은 libgrapheme으로 글자소·낱말·줄을 나누고, 패키지에 컴파일된 ICU BiDi 조각으로 방향을 정한다. 모양 잡기는 계속 HarfBuzz가 맡는다. fallback은 기본으로 끄며, 끈 구성은 primitive 공장으로 내려간다.
- 두 옵션 모두 Android의 minSdk는 26 그대로다. ICU는 `dlopen`으로 열고 fallback은 데이터 파일 없이 링크된다. 텍스트 기능을 끈 상태에서 fallback만 켜면 configure가 원인을 알려 멈춘다.
- 공장은 프로세스에 하나다. shaper를 부를 때마다 새로 짓고 Unicode 래퍼만 나눠 쓰므로 여러 디코딩 thread가 함께 써도 된다.

같은 공장을 옵션 ON의 UI `text_layout`도 사용한다. 라벨·버튼의 측정/그리기와 입력 칸·문서 보기의 caret·선택·줄 넘김을 같은 glyph 결과에 연결한다 ([공통 텍스트 레이아웃](text-layout-design.md)). 옵션 OFF는 기존 UI 그리기 경로를 유지한다. 줄 나눔은 UAX #14의 후보를 쓰고([줄 나눔 규칙](line-break-design.md)), 양방향 편집은 없다.

## 검증

- [`tests/image_animation_tests.cpp`](../tests/image_animation_tests.cpp)는 `lottie_frame_at`의 장 고르기·예고·끝·빈 값을 순수 함수로 잠그고, Skottie 대신 시각으로 색을 고르는 가짜 장면(`painted_scene`)으로 그리기·우선순위·`next_update`를 잠근다. 손으로 기록한 `SkPicture`로 벡터 그림이 칸 배율로 다시 그려지는 것(경계가 섞이지 않는 것)과 조각 밖이 잘리는 것도 같은 파일에서 본다. 어느 구성에서나 돈다.
- [`tests/vector_image_tests.cpp`](../tests/vector_image_tests.cpp)는 켠 구성에서 실제 SVG·Lottie 견본을 읽어 크기·실패 갈래·취소·그린 픽셀을 보고, 끈 구성에서 `unsupported_format`을 본다. 품은 그림의 픽셀 상한과 합, 깊이 상한이 통과시키는 가장 깊은 문서들이 stack 512 KB인 thread에서 풀리고 그려지는 것, 한 단 더 이은 문서와 나란히 적은 사슬의 거절, 겹치거나 두 배로 부르는 문서·같은 이름 뒤에 숨긴 사슬·이어받은 pattern 칠의 거절도 여기서 본다. 색 표가 상한만큼 모이는 filter가 열리고 하나 더하면 거절되는 것과, 불어나는 일의 종류마다 경계 바로 아래가 열리고 넘으면 거절되는 것도 같은 파일이다. 시간이 아니라 수로 본다. [다르게 읽히는 글](#다르게-읽히는-글)은 꼴마다 거절되는 것과, 비슷하게 생긴 정상 표기가 열리는 것을 함께 본다.
- [`tests/gpu_image_tiling_tests.cpp`](../tests/gpu_image_tiling_tests.cpp)는 색 표의 상한이 통과시키는 가장 무거운 SVG와, 색 표나 셰이더 입력이 많아 CPU로 우회하는 Lottie를 창 없는 Direct3D 12 표면에 그려 CPU 표면의 그림과 견준다. 상한을 넘는 SVG는 그리지 않는다. 거절되지 않으면 시험 프로세스가 끝나기 때문이다.
- [`tests/embedded_assets_tests.cpp`](../tests/embedded_assets_tests.cpp)는 고지가 켠 기능의 구성요소(Expat·HarfBuzz·libgrapheme·libavif)만 담는지를 본다.
- [`tests/text_shaping_tests.cpp`](../tests/text_shaping_tests.cpp)는 별도 실행 파일에서 ICU를 끈 뒤 luil의 공장을 연다. fallback을 켜면 ZWJ 이모지의 글자소 경계와 아랍어의 RTL 방향이 유지되고, 끄면 primitive 공장인지 본다. Windows와 Android에서 같은 시험이 돈다.
