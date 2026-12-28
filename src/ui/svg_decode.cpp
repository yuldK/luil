#include "luil/ui/image_decode.h"

#include "host/font_registry.h"
#include "ui/embedded_images.h"
#include "ui/image_backing.h"
#include "ui/image_codecs.h"
#include "ui/image_source.h"
#include "ui/text_shaping.h"
#include "ui/vector_work.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathIter.h"
#include "include/core/SkPathTypes.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkScalar.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"
#include "include/utils/SkParse.h"
#include "include/utils/SkParsePath.h"
#include "modules/skshaper/include/SkShaper_factory.h"
#include "modules/svg/include/SkSVGDOM.h"
#include "modules/svg/include/SkSVGRenderContext.h"
#include "modules/svg/include/SkSVGSVG.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

// SVG를 켠 구성이다 (`LUIL_ENABLE_SVG`). 이 파일이 Skia SVG 모듈을 끌어온다 — 앱이 SVG 진입점을
// 부르지 않으면 이 파일도, 모듈도 실행 파일에 들어오지 않는다 (docs/vector-image-design.md).
namespace luil {
    namespace {
        using image_input::borrow_image_bytes;
        using image_input::cancelled_error;
        using image_input::decode_cancelled;
        using image_input::document_element_limit;
        using image_input::make_error;
        using image_input::read_image_file;

        // 한 변의 상한이다. 벡터라 픽셀을 들지 않지만, 크기는 칸 맞추기와 조각의 좌표로
        // `int`에 담긴다. 이보다 큰 SVG는 단위를 잘못 적은 파일이다.
        constexpr float maximum_svg_extent { 1'000'000.0f };

        // 뿌리 `<svg>`의 고유 크기다 (그림 자신의 좌표계 — CSS 픽셀).
        //
        // `width`·`height`가 절대 단위면 그것이다. 퍼센트이거나 없으면(기본값이 100%다)
        // 그 변은 0으로 오고, 그때 `viewBox`의 비율로 채운다 — 아이콘 SVG는 대개 `viewBox`만
        // 적는다. 둘 다 없으면 크기가 없다.
        //  - 컨테이너 크기를 0으로 두고 재는 것이 요점이다. 그래야 퍼센트가 0이 되어 "적지
        //    않았다"와 같은 갈래로 온다.
        [[nodiscard]] SkSize intrinsic_svg_size(const SkSVGSVG& root)
        {
            const SkSVGLengthContext lengths { SkSize::Make(0.0f, 0.0f) };
            // intrinsicSize는 한 변만 적혀도 viewBox 전체를 답해 명시한 변을 잃는다.
            // 두 속성을 각각 풀어야 빠진 변만 viewBox의 비율로 채울 수 있다.
            SkSize size {
                lengths.resolve(root.getWidth(), SkSVGLengthContext::LengthType::kHorizontal),
                lengths.resolve(root.getHeight(), SkSVGLengthContext::LengthType::kVertical),
            };
            const std::optional<SkRect>& view_box { root.getViewBox() };
            if (view_box.has_value() == false || view_box->width() <= 0.0f || view_box->height() <= 0.0f)
                return size;
            const float aspect { view_box->width() / view_box->height() };
            if (size.width() <= 0.0f && size.height() > 0.0f)
                size.fWidth = size.height() * aspect;
            else if (size.height() <= 0.0f && size.width() > 0.0f)
                size.fHeight = size.width() / aspect;
            else if (size.width() <= 0.0f && size.height() <= 0.0f)
                size = SkSize::Make(view_box->width(), view_box->height());
            return size;
        }

        [[nodiscard]] bool usable_extent(const float extent) noexcept
        {
            return std::isfinite(extent) && extent > 0.0f && extent <= maximum_svg_extent;
        }

        // 문서를 풀기 전에 재는 상한이다.
        //
        // Skia SVG 모듈은 문서 tree도 참조(`<use>`, `url(#…)`)도 재귀로 따라간다. 깊게 겹치거나 길게
        // 이어 부른 문서는 작은 파일로도 stack을 넘치게 하고 — 잡을 수 있는 실패가 아니다 —, 서로를 두
        // 번씩 부르는 사슬은 그리는 수가 단마다 두 배가 된다. 그리는 안에서는 접을 자리도 없다.
        //  - 깊이는 요소가 겹친 수이고 참조를 따라간 것까지 잇는다. 요소 수는 참조를 펼쳐, 그릴 때
        //    거치는 만큼 세고, 상한은 앱이 바꾼다(`max_document_elements`). 깊이는 stack을 지키는 값이라
        //    고정이다.
        //  - 깊이 상한은 stack 512 KB인 thread에서 짓고 그려도 여유가 남는 값이다. 그 안에서 단마다 드는
        //    stack이 비슷하도록, 한 단에 많이 쓰는 자리는 여러 단으로 센다. 상한 하나를 가장 비싼 자리에
        //    맞춰 낮추면 평범하게 겹친 문서까지 거절된다.
        constexpr std::uint32_t maximum_svg_depth { 256 };
        // pattern은 그것으로 칠한 도형을 그리는 도중에 그리기 한 벌이 안에서 다시 돈다.
        constexpr std::uint32_t svg_pattern_depth { 12 };
        // `clip-path`와 `mask`는 그리는 도중에 다른 요소의 내용을 짓고, 글은 겹친 단마다 문맥을 따로 든다.
        constexpr std::uint32_t svg_clip_depth { 2 };
        constexpr std::uint32_t svg_text_depth { 2 };
        // filter의 primitive는 앞 primitive의 결과를 입력으로 들어, 이어진 만큼 재귀해 그려진다.
        constexpr std::uint32_t svg_filter_primitive_depth { 8 };
        // filter를 그릴 때 그리기 하나가 읽는 텍스처의 상한이다.
        //
        // Skia는 색을 바꾸는 primitive를 바로 그리지 않고 뒤로 미뤄 합친다. `feComponentTransfer`는 하나마다
        // 색 표를 텍스처로 더하므로, 이어 적은 수만큼이 그리기 하나에 모인다. Skia의 Direct3D 12 백엔드는
        // 그리기 하나에 텍스처 여덟까지만 다루고 넘으면 배열 밖을 읽는다 — 잡을 수 있는 실패가 아니다.
        //  - 여덟에서 둘을 뺀 값이다. 결과를 자리에 놓는 그리기에 가위의 mask와, 섞을 때 읽는 바탕이 더 들 수 있다.
        //  - 도구가 지키는 값이라 앱이 바꾸지 못한다.
        constexpr std::uint32_t maximum_filter_textures { 6 };
        // `style`의 선언으로 다시 `style`을 적은 겹침의 상한이다. 모듈은 겹친 만큼 재귀로 읽는다. CSS에는 없는
        // 표기라 정상 문서는 하나도 쓰지 않는다.
        constexpr int maximum_style_nesting { 16 };
        // 문서에 적은 양보다 일이 훨씬 많아지는 두 자리의 셈이다. 요소 몇 개만큼의 일인가로 바꾸어 요소 수에
        // 더하므로 상한은 `max_document_elements` 하나다.
        //
        // filter primitive의 결과를 여럿이 받으면 받는 만큼 다시 그린다. 앞의 것을 두 번씩 받는 사슬은 단마다 두
        // 배다. primitive마다 한 번씩 그리는 것은 적은 양 그대로라 넘는 만큼만 센다.
        constexpr double svg_filter_evaluation_elements { 32.0 };
        // 한 filter에서 이어받은 흐림이다. 하나마다 앞의 것을 더 넓어진 면에 다시 그려, 일이 이은 수의 세제곱으로 는다.
        // 그 세제곱에 이 값을 곱한 만큼을 filter를 쓰는 요소마다 더한다. Lottie의 `lottie_spread_objects`와 같은 값이다.
        constexpr double svg_blur_elements { 256.0 };
        // 윤곽을 굵히거나 깎는 `feMorphology`도 흐림처럼 이어지므로 흐림과 섞여도 한 사슬로 센다.
        // 반지름은 그릴 때의 픽셀로 정해져 문서만으로 알 수 없다. 가장 무거운 반지름에서는 한 번의 작업이
        // 넓은 흐림 여럿에 해당하므로 반지름에 관계없이 그 비용을 적용한다.
        constexpr double svg_morphology_elements { 8192.0 };
        // `feTurbulence`는 픽셀마다 옥타브의 수만큼 잡음을 셈한다. 옥타브 하나의 값이다. Skia가 받는 가장 큰 수에서 멈춘다.
        constexpr double svg_octave_elements { 64.0 };
        constexpr std::int32_t maximum_svg_octaves { 255 };
        // `clipPath`는 자식의 윤곽을 하나씩 합친다 (`vector_work.h`). 글은 윤곽을 짓지 않고 센다. 글자 하나의 윤곽에
        // 드는 점과, 겹쳐 놓은 두 글자가 서로 가로지르는 자리의 어림이다.
        constexpr double svg_letter_points { 24.0 };
        constexpr double svg_letter_crossings { 4.0 };
        // 글과 경로는 부를 때마다 다시 짓고 그리므로 요소 하나의 크기를 요소 수에 더한다. 글자(글의 바이트)는 부를 때마다 모양을
        // 다시 잡고 저마다 그려 하나가 요소 하나만큼 든다. 좌표의 수는 여덟(점 넷)이 요소 하나다.
        constexpr std::uint32_t svg_numbers_per_element { 8 };
        // 모듈은 `data:`가 아닌 그림 주소를 청할 때마다 통째로 훑고 옮긴다. 그 바이트 가운데 요소 하나로 치는 수다. 흔한
        // 주소는 이보다 짧고, 기본 상한까지 옮기는 합이 `data:` URI에 거는 합의 상한 아래다.
        constexpr std::uint32_t svg_address_bytes_per_element { 1024 };
        // 훑는 동안 접었는지를 묻는 간격이다 (요소 수).
        constexpr std::size_t svg_scan_cancel_elements { 4096 };
        constexpr std::uint32_t no_svg_index { 0xFFFFFFFFu };
        // filter의 입력이 다른 결과가 아니라 요소의 칠(`FillPaint`·`StrokePaint`)이라는 표시다. 이름의 자리에 둔다.
        constexpr std::uint32_t svg_paint_input { 0xFFFFFFFEu };

        enum class svg_reference_kind
        {
            // 이 자리의 내용이 되거나(`<use href>`) 그릴 때 한 번 거친다 (`clip-path`·`mask`·`filter`,
            // gradient·pattern의 `href`).
            content,
            // `fill`·`stroke`다. 자손이 이어받으므로 pattern은 그리는 도형마다 다시 그려진다.
            fill,
            stroke,
            // filter primitive의 `in`·`in2`다. 이름은 `id`가 아니라 같은 filter 안의 `result`이고, 이름이
            // 없으면 그리는 요소 자신(`SourceGraphic`)이다.
            input,
            second_input,
        };

        enum class svg_element_kind
        {
            other,
            pattern,
            clip,
            mask,
            text,
            filter,
            // 입력이 하나인 primitive와 입력을 받지 않는 것, 하나를 받는 것 가운데 흐림과 반지름을 적은 `feMorphology`와 색 표를
            // 쓰는 것, 입력이 둘인 primitive다.
            primitive,
            source_primitive,
            blur,
            morphology,
            transfer,
            primitive_of_two,
            merge,
            merge_node,
        };

        // `clipPath` 안에서 요소가 내는 윤곽이다. `container`는 자식의 것을 합친다.
        enum class svg_outline_kind
        {
            container,
            path,
            points,
            rectangle,
            ellipse,
            line,
            text,
            use,
        };

        struct svg_reference
        {
            std::uint32_t name { no_svg_index };
            svg_reference_kind kind { svg_reference_kind::content };
            std::uint32_t next { no_svg_index };
        };

        struct svg_element
        {
            std::uint32_t first_child { no_svg_index };
            std::uint32_t next_sibling { no_svg_index };
            std::uint32_t first_reference { no_svg_index };
            // filter primitive가 결과에 붙인 이름이다.
            std::uint32_t result { no_svg_index };
            svg_element_kind kind { svg_element_kind::other };
            svg_outline_kind outline { svg_outline_kind::container };
            // 문서에서 속성이 시작하는 자리와, 이 요소에 바로 적은 글의 바이트 수다. 빈칸은 윤곽이 없어 빼고, 보존하는 글 요소의
            // 빈칸은 `spaces`에 따로 둔다.
            std::uint32_t attributes { 0 };
            std::uint32_t letters { 0 };
            std::uint32_t spaces { 0 };
            // 글 요소에 `xml:space="preserve"`를 적었는가. 모듈은 조상의 것을 이어받지 않는다.
            bool preserves_space { false };
            // 경로(`d`)나 점 목록(`points`)에 적은 좌표의 수다. 거듭 적은 것은 큰 쪽이다. 글 요소에는 글자의 자리 목록
            // (`x`·`y`·`dx`·`dy`·`rotate`)에 적은 수를 모두 더한다.
            std::uint32_t numbers { 0 };
            // 점선(`stroke-dasharray`)에 적은 길이의 수다. 거듭 적은 것은 큰 쪽이다.
            std::uint32_t dashes { 0 };
            // 그림(`image`·`feImage`)에 적은 `data:`가 아닌 주소의 바이트 수다.
            std::uint32_t address { 0 };
            // `feTurbulence`의 옥타브 수다. 적지 않으면 하나다.
            std::int32_t octaves { 0 };
        };

        struct svg_structure
        {
            // 훑는 글이다. 요소의 속성을 다시 읽을 때 쓴다.
            std::string_view text {};
            // 요소 수의 상한이다. 참조를 적은 수도 이 값으로 막는다.
            std::uint64_t element_limit { 0 };
            std::vector<svg_element> elements {};
            std::vector<svg_reference> references {};
            // 이름마다의 번호와, 그 이름을 `id`로 쓴 요소들이다. 같은 이름을 여러 요소가 쓰면 Skia가
            // 어느 것을 부를지 따지지 않고 모두를 잰다 — 모듈이 세우지 않는 요소의 `id`는 부르지 않는다.
            std::unordered_map<std::string, std::uint32_t> names {};
            std::vector<std::vector<std::uint32_t>> definitions {};
            // 이름마다, 빈칸을 넣어 적은 자리가 있는가다. 모듈은 그것을 빈칸이 없는 이름과 다른 이름으로 읽는다.
            std::vector<bool> spaced {};
            // `style`을 모듈과 똑같이 읽을 수 없는가 (`visit_style`).
            bool unreadable_style { false };
            // 방금 훑은 요소의 `style`에 이름이나 값이 빈 선언이 있는가.
            bool empty_declaration { false };
        };

        enum class svg_style_reading
        {
            complete,
            // 모듈과 똑같이 읽을 수 없다.
            unreadable,
            // 이름이나 값의 길이가 0인 선언이 있다.
            empty_part,
        };

        [[nodiscard]] bool xml_space(const char character) noexcept
        {
            return character == ' ' || character == '\t' || character == '\r' || character == '\n';
        }

        // 이름의 번호다. 처음 보는 이름이면 새로 낸다. 빈칸은 버려, 빈칸만 다르게 적은 이름은 같은 것으로 본다.
        // 빈칸뿐인 이름은 모듈에게도 이름이라 한 이름으로 둔다.
        [[nodiscard]] std::uint32_t name_index(svg_structure& structure, const std::string_view id)
        {
            std::string key {};
            for (const char character : id)
                if (xml_space(character) == false)
                    key.push_back(character);
            if (id.empty())
                return no_svg_index;
            const bool spaced { key.size() != id.size() };
            const auto [found, added] { structure.names.try_emplace(std::move(key), static_cast<std::uint32_t>(structure.definitions.size())) };
            if (added)
            {
                structure.definitions.emplace_back();
                structure.spaced.push_back(false);
            }
            if (spaced)
                structure.spaced[found->second] = true;
            return found->second;
        }

        [[nodiscard]] std::string_view trimmed(std::string_view text) noexcept
        {
            while (text.empty() == false && xml_space(text.front()))
                text.remove_prefix(1);
            while (text.empty() == false && xml_space(text.back()))
                text.remove_suffix(1);
            return text;
        }

        [[nodiscard]] std::string_view local_name(const std::string_view name) noexcept
        {
            const std::size_t colon { name.rfind(':') };
            return colon == std::string_view::npos ? name : name.substr(colon + 1);
        }

        // 모듈은 모르는 요소를 세우지 않는다. 특히 filter 안의 모르는 요소는 이어받는 사슬을 끊지 못하므로, primitive는
        // 모듈이 아는 이름만 고른다. 이름 공간의 접두사(`svg:use`)를 붙인 것도 모르는 요소다.
        [[nodiscard]] svg_element_kind element_kind(const std::string_view name) noexcept
        {
            if (name == "pattern")
                return svg_element_kind::pattern;
            if (name == "clipPath")
                return svg_element_kind::clip;
            if (name == "mask")
                return svg_element_kind::mask;
            if (name == "text" || name == "tspan" || name == "textPath")
                return svg_element_kind::text;
            if (name == "filter")
                return svg_element_kind::filter;
            if (name == "feBlend" || name == "feComposite" || name == "feDisplacementMap")
                return svg_element_kind::primitive_of_two;
            if (name == "feComponentTransfer")
                return svg_element_kind::transfer;
            if (name == "feMerge")
                return svg_element_kind::merge;
            if (name == "feMergeNode")
                return svg_element_kind::merge_node;
            if (name == "feGaussianBlur")
                return svg_element_kind::blur;
            if (name == "feFlood" || name == "feImage" || name == "feTurbulence")
                return svg_element_kind::source_primitive;
            constexpr std::string_view primitives[] {
                "feColorMatrix",
                "feDiffuseLighting",
                "feMorphology",
                "feOffset",
                "feSpecularLighting",
            };
            return std::ranges::find(primitives, name) != std::end(primitives) ? svg_element_kind::primitive : svg_element_kind::other;
        }

        // 모듈이 세우는 요소인가. 모르는 요소는 속성도 안의 것도 읽히지 않는다.
        [[nodiscard]] bool built_element(const std::string_view name) noexcept
        {
            constexpr std::string_view others[] {
                "a",
                "circle",
                "defs",
                "ellipse",
                "feDistantLight",
                "feFuncA",
                "feFuncB",
                "feFuncG",
                "feFuncR",
                "fePointLight",
                "feSpotLight",
                "g",
                "image",
                "line",
                "linearGradient",
                "path",
                "polygon",
                "polyline",
                "radialGradient",
                "rect",
                "stop",
                "svg",
                "use",
            };
            return element_kind(name) != svg_element_kind::other || std::ranges::find(others, name) != std::end(others);
        }

        [[nodiscard]] svg_outline_kind outline_kind(const std::string_view name) noexcept
        {
            if (name == "path")
                return svg_outline_kind::path;
            if (name == "polygon" || name == "polyline")
                return svg_outline_kind::points;
            if (name == "rect")
                return svg_outline_kind::rectangle;
            if (name == "circle" || name == "ellipse")
                return svg_outline_kind::ellipse;
            if (name == "line")
                return svg_outline_kind::line;
            if (name == "text" || name == "tspan" || name == "textPath")
                return svg_outline_kind::text;
            return name == "use" ? svg_outline_kind::use : svg_outline_kind::container;
        }

        [[nodiscard]] std::uint32_t depth_cost(const svg_element_kind kind) noexcept
        {
            if (kind == svg_element_kind::pattern)
                return svg_pattern_depth;
            if (kind == svg_element_kind::clip || kind == svg_element_kind::mask)
                return svg_clip_depth;
            return kind == svg_element_kind::text ? svg_text_depth : 1;
        }

        void append_utf8(std::string& output, const std::uint32_t code)
        {
            if (code < 0x80)
            {
                output.push_back(static_cast<char>(code));
            }
            else if (code < 0x800)
            {
                output.push_back(static_cast<char>(0xC0 | (code >> 6)));
                output.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            }
            else if (code < 0x10000)
            {
                output.push_back(static_cast<char>(0xE0 | (code >> 12)));
                output.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            }
            else
            {
                output.push_back(static_cast<char>(0xF0 | ((code >> 18) & 0x07)));
                output.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            }
        }

        // XML 해석기는 UTF-16도 읽는다. 표식을 한 벌로 찾도록 UTF-8로 옮긴다. UTF-16이 아니면 빈 값이다.
        [[nodiscard]] std::string utf8_from_utf16(const std::string_view bytes)
        {
            std::string output {};
            if (bytes.size() < 2)
                return output;
            const std::uint8_t first { static_cast<std::uint8_t>(bytes[0]) };
            const std::uint8_t second { static_cast<std::uint8_t>(bytes[1]) };
            const bool big { (first == 0xFE && second == 0xFF) || first == 0 };
            const bool little { (first == 0xFF && second == 0xFE) || second == 0 };
            if (big == false && little == false)
                return output;
            output.reserve(bytes.size() / 2);
            const auto unit_at = [bytes, big](const std::size_t index) {
                const std::uint32_t high { static_cast<std::uint8_t>(bytes[big ? index : index + 1]) };
                const std::uint32_t low { static_cast<std::uint8_t>(bytes[big ? index + 1 : index]) };
                return (high << 8) | low;
            };
            for (std::size_t index { 0 }; index + 1 < bytes.size(); index += 2)
            {
                std::uint32_t unit { unit_at(index) };
                // 대리 쌍은 글자 하나다. 반쪽씩 옮기면 같은 이름을 문자 참조로 적은 것과 달라진다.
                if (unit >= 0xD800 && unit < 0xDC00 && index + 3 < bytes.size())
                {
                    if (const std::uint32_t second_half { unit_at(index + 2) }; second_half >= 0xDC00 && second_half < 0xE000)
                    {
                        unit = 0x10000 + ((unit - 0xD800) << 10) + (second_half - 0xDC00);
                        index += 2;
                    }
                }
                if (index > 0 || unit != 0xFEFF)
                    append_utf8(output, unit);
            }
            return output;
        }

        // 머리에 ISO-8859-1로 적었다고 밝힌 문서를 UTF-8로 옮긴다. 해석기도 그렇게 옮겨 이름을 견준다. 그 밖의 문서는 빈
        // 값이다 — 해석기가 읽는 나머지 부호화는 UTF-8과 UTF-16, ASCII다.
        [[nodiscard]] std::string utf8_from_latin(const std::string_view bytes)
        {
            std::string output {};
            const std::size_t start { bytes.find("<?xml") };
            if (start > 3)
                return output;
            std::string head { bytes.substr(start, bytes.find("?>", start) - start) };
            std::ranges::transform(head, head.begin(), [](const char character) { return character >= 'A' && character <= 'Z' ? static_cast<char>(character + 32) : character; });
            if (head.find("iso-8859-1") == std::string::npos)
                return output;
            output.reserve(bytes.size());
            for (const char character : bytes)
                append_utf8(output, static_cast<std::uint8_t>(character));
            return output;
        }

        // 속성 값의 문자 참조를 푼다. `&#35;a`처럼 적은 참조가 검사를 비켜 가지 않게 한다. 문서가
        // 선언한 entity는 Skia가 거절하므로 XML이 미리 정한 다섯과 번호만 본다.
        [[nodiscard]] std::string unescaped(const std::string_view value)
        {
            std::string output {};
            output.reserve(value.size());
            for (std::size_t position { 0 }; position < value.size(); ++position)
            {
                if (value[position] != '&')
                {
                    output.push_back(value[position]);
                    continue;
                }
                // 이름이나 번호가 이어지는 데까지만 본다. `&`만 이어지는 값에서 훑는 시간이 길이의 제곱이 되지 않는다. 번호는
                // 앞에 0을 얼마든지 채울 수 있어 길이로 끊지 않는다.
                std::size_t end { position + 1 };
                while (end < value.size() && (value[end] == '#' || (value[end] >= '0' && value[end] <= '9') || (value[end] >= 'a' && value[end] <= 'z') || (value[end] >= 'A' && value[end] <= 'Z')))
                    ++end;
                if (end >= value.size() || value[end] != ';')
                {
                    output.push_back(value[position]);
                    continue;
                }
                const std::string_view name { value.substr(position + 1, end - position - 1) };
                std::uint32_t code { 0 };
                if (name == "amp")
                {
                    code = '&';
                }
                else if (name == "lt")
                {
                    code = '<';
                }
                else if (name == "gt")
                {
                    code = '>';
                }
                else if (name == "quot")
                {
                    code = '"';
                }
                else if (name == "apos")
                {
                    code = '\'';
                }
                else if (name.size() > 1 && name[0] == '#')
                {
                    const bool hexadecimal { name[1] == 'x' };
                    const std::string_view digits { name.substr(hexadecimal ? 2 : 1) };
                    const std::from_chars_result parsed { std::from_chars(digits.data(), digits.data() + digits.size(), code, hexadecimal ? 16 : 10) };
                    if (parsed.ec != std::errc {})
                        code = 0;
                }
                if (code == 0)
                {
                    output.push_back(value[position]);
                    continue;
                }
                append_utf8(output, code);
                position = end;
            }
            return output;
        }

        void add_reference(svg_structure& structure, const std::uint32_t element, const std::uint32_t name, const svg_reference_kind kind)
        {
            // 상한을 하나 넘긴 데서 멈춘다. 그만큼 참조를 적은 문서는 훑는 쪽이 거절한다.
            if (structure.references.size() > structure.element_limit || (name == no_svg_index && kind < svg_reference_kind::input))
                return;
            structure.references.push_back({ name, kind, structure.elements[element].first_reference });
            structure.elements[element].first_reference = static_cast<std::uint32_t>(structure.references.size() - 1);
        }

        void add_reference(svg_structure& structure, const std::uint32_t element, const std::string_view id, const svg_reference_kind kind)
        {
            add_reference(structure, element, name_index(structure, id), kind);
        }

        // 값 안의 `url(#id)`를 모두 참조로 더한다. 읽은 이름은 다시 훑지 않는다 — 닫지 않은 `url(`이
        // 이어지는 값에서 훑는 시간이 길이의 제곱이 되지 않게 한다.
        //  - 모듈은 `url`과 괄호 사이의 빈칸을 받고, 이름을 닫는 괄호까지 읽는다. 따옴표로 감싸지 않은 이름의 따옴표는
        //    이름의 한 글자다.
        void add_url_references(svg_structure& structure, const std::uint32_t element, const std::string_view value, const svg_reference_kind kind)
        {
            std::size_t position { value.find("url") };
            while (position != std::string_view::npos)
            {
                std::size_t next { position + 3 };
                while (next < value.size() && xml_space(value[next]))
                    ++next;
                if (next < value.size() && value[next] == '(')
                {
                    bool quoted { false };
                    for (++next; next < value.size() && (xml_space(value[next]) || value[next] == '"' || value[next] == '\''); ++next)
                        quoted = quoted || xml_space(value[next]) == false;
                    if (next < value.size() && value[next] == '#')
                    {
                        const std::size_t start { ++next };
                        while (next < value.size() && value[next] != ')' && (quoted == false || (value[next] != '"' && value[next] != '\'')))
                            ++next;
                        add_reference(structure, element, value.substr(start, next - start), kind);
                    }
                }
                position = value.find("url", next);
            }
        }

        void add_property_references(svg_structure& structure, const std::uint32_t element, const std::string_view property, const std::string_view value)
        {
            if (property == "fill")
                add_url_references(structure, element, value, svg_reference_kind::fill);
            else if (property == "stroke")
                add_url_references(structure, element, value, svg_reference_kind::stroke);
            else if (property == "clip-path" || property == "mask" || property == "filter")
                add_url_references(structure, element, value, svg_reference_kind::content);
        }

        // `style`의 선언을 `visit(이름, 값)`으로 하나씩 넘긴다. 선언의 이름이 다시 `style`이면 벗겨 안의 것을
        // 넘긴다.
        //  - 모듈은 이름 없는 선언에서 멈춘다. 그 뒤의 것을 읽으면 앞에 적은 값을 덮은 것으로 잘못 본다. 안쪽 `style`이 멈춘
        //    것은 안쪽에 그치고 바깥의 다음 선언은 읽는다.
        //  - 모듈의 Debug 판은 다듬기 전의 길이가 0인 이름이나 값에서 프로세스를 끝낸다. 안쪽 `style`은 바깥에서 다듬은 값을
        //    받으므로 단마다 그 단이 받은 글로 본다.
        //  - 모듈은 이름과 값의 양 끝에서 빈칸보다 작은 `char`를 떼어 낸다. ASCII가 아닌 바이트가 거기 드는지는 `char`의
        //    부호, 곧 플랫폼에 달렸다. 글꼴의 이름에는 흔하고, 글꼴은 여기서 읽지 않는다.
        [[nodiscard]] svg_style_reading visit_style(std::string_view style, const auto& visit)
        {
            const auto plain_ends = [](const std::string_view text) {
                return text.empty() || ((static_cast<unsigned char>(text.front()) | static_cast<unsigned char>(text.back())) & 0x80u) == 0u;
            };
            while (style.empty() == false)
            {
                const std::size_t semicolon { style.find(';') };
                std::string_view declaration { style.substr(0, semicolon) };
                for (int nesting { 0 };; ++nesting)
                {
                    const std::size_t colon { declaration.find(':') };
                    if (colon == 0 || (colon != std::string_view::npos && colon + 1 == declaration.size()))
                        return svg_style_reading::empty_part;
                    const std::string_view name { colon == std::string_view::npos ? std::string_view {} : trimmed(declaration.substr(0, colon)) };
                    if (name.empty() && nesting == 0)
                        return svg_style_reading::complete;
                    if (name.empty())
                        break;
                    const std::string_view value { trimmed(declaration.substr(colon + 1)) };
                    if (plain_ends(name) == false || (plain_ends(value) == false && name.find("font") == std::string_view::npos))
                        return svg_style_reading::unreadable;
                    if (name != "style")
                    {
                        visit(name, value);
                        break;
                    }
                    if (nesting >= maximum_style_nesting)
                        return svg_style_reading::unreadable;
                    declaration = value;
                }
                style = semicolon == std::string_view::npos ? std::string_view {} : style.substr(semicolon + 1);
            }
            return svg_style_reading::complete;
        }

        // 경로와 점 목록에 적은 수의 수다. 붙여 적은 것(`1-2`, `.5.5`)도 나눠 센다.
        //  - 모듈은 `nan`과 `inf`도 수로 읽는다 (대소문자를 가리지 않는다). 숫자가 없는 그 낱말도 하나씩 센다.
        [[nodiscard]] std::uint32_t count_numbers(const std::string_view value) noexcept
        {
            const auto named = [value](const std::size_t position) {
                const auto written = [value, position](const std::string_view word) {
                    for (std::size_t index { 0 }; index < word.size(); ++index)
                        if ((value[position + index] | 0x20) != word[index])
                            return false;
                    return true;
                };
                return value.size() - position >= 3 && (written("nan") || written("inf"));
            };
            std::uint32_t count { 0 };
            bool inside { false };
            bool pointed { false };
            for (std::size_t position { 0 }; position < value.size(); ++position)
            {
                const char character { value[position] };
                const bool point { character == '.' };
                const bool part { point || (character >= '0' && character <= '9') };
                if (part && (inside == false || (point && pointed)))
                {
                    ++count;
                    pointed = false;
                }
                else if (part == false && named(position))
                {
                    ++count;
                    position += 2;
                }
                inside = part;
                pointed = part && (pointed || point);
            }
            return count;
        }

        // 속성 하나나 `style`의 선언 하나에서 참조를 모은다. 모듈은 `style`의 선언을 이름이 같은 속성과 똑같이 읽는다.
        void add_property(svg_structure& structure, const std::uint32_t element, const std::string_view element_name, const std::string_view name, const std::string_view value)
        {
            if (local_name(name) == "href")
            {
                // 다른 요소의 `href`(`<a>` 따위)는 그리면서 따라가지 않는다. 모듈은 이름을 닫는 괄호까지만 읽는다.
                const std::size_t start { value.find_first_not_of(" \t\r\n") };
                if (start == std::string_view::npos)
                    return;
                if (value[start] != '#')
                {
                    // 밖의 그림은 열지 않지만 모듈은 청하기 전에 주소 전체를 훑고 옮긴다. 넘겨받는 것은 뒤의 이름뿐이라 청할 때
                    // 더하는 바이트로는 막지 못한다. `data:`는 넘겨받는 쪽에서 센다.
                    if ((element_name == "image" || element_name == "feImage") && value.substr(start).starts_with("data:") == false)
                        structure.elements[element].address = std::max(structure.elements[element].address, static_cast<std::uint32_t>(value.size()));
                    return;
                }
                const std::string_view target { value.substr(start + 1, value.find(')', start) - start - 1) };
                if (element_name == "use")
                    add_reference(structure, element, target, svg_reference_kind::content);
                else if (element_name == "linearGradient" || element_name == "radialGradient" || element_name == "pattern" || element_name == "filter" || element_name == "textPath")
                    add_reference(structure, element, target, svg_reference_kind::content);
            }
            else if (structure.elements[element].kind >= svg_element_kind::primitive && (name == "in" || name == "in2" || name == "result"))
            {
                const svg_reference_kind kind { name == "in2" ? svg_reference_kind::second_input : svg_reference_kind::input };
                // 약속된 이름에 다른 글을 이은 것은 읽히지 않아, 입력을 적지 않은 것과 같다.
                constexpr std::string_view sources[] { "SourceGraphic", "SourceAlpha", "BackgroundImage", "BackgroundAlpha", "FillPaint", "StrokePaint" };
                if (name == "result")
                    structure.elements[element].result = name_index(structure, value);
                else if (value == "SourceGraphic" || value == "SourceAlpha")
                    add_reference(structure, element, no_svg_index, kind);
                else if (value == "FillPaint" || value == "StrokePaint")
                    add_reference(structure, element, svg_paint_input, kind);
                else if (value.empty() == false && std::ranges::none_of(sources, [value](const std::string_view source) { return value.starts_with(source); }))
                    add_reference(structure, element, value, kind);
            }
            else if (element_name == "feMorphology" && name == "radius")
            {
                // 반지름이 0이면 모듈은 입력을 그대로 넘긴다. 거듭 적은 것은 하나라도 0이 아니면 센다.
                if (value.find_first_not_of("0., \t\r\n") != std::string_view::npos)
                    structure.elements[element].kind = svg_element_kind::morphology;
            }
            else if (element_name == "feTurbulence" && name == "numOctaves")
            {
                // 모듈은 앞의 빈칸과 `+` 하나를 지나 정수를 읽고 그 뒤의 글은 보지 않는다. 정수로 읽히지 않으면 버린다. 거듭 적은
                // 것은 큰 쪽이다.
                const std::size_t start { value.find_first_not_of(" \t\r\n") };
                const std::string written { start == std::string_view::npos ? std::string_view {} : value.substr(start + (value[start] == '+' ? 1 : 0)) };
                std::int32_t octaves { 0 };
                if (SkParse::FindS32(written.c_str(), &octaves) != nullptr)
                    structure.elements[element].octaves = std::clamp(octaves, structure.elements[element].octaves, maximum_svg_octaves);
            }
            else if ((name == "d" && structure.elements[element].outline == svg_outline_kind::path) || (name == "points" && structure.elements[element].outline == svg_outline_kind::points))
            {
                structure.elements[element].numbers = std::max(structure.elements[element].numbers, count_numbers(value));
            }
            else if (structure.elements[element].outline == svg_outline_kind::text && (name == "x" || name == "y" || name == "dx" || name == "dy" || name == "rotate"))
            {
                // 모듈은 그릴 때마다 목록 전체를 다시 푼다. 다른 요소의 `x`·`y`는 수 하나다.
                structure.elements[element].numbers += count_numbers(value);
            }
            else if (name == "xml:space")
            {
                structure.elements[element].preserves_space = trimmed(value) == "preserve";
            }
            else if (name == "stroke-dasharray")
            {
                // `none`과 `inherit`에는 수가 없다.
                structure.elements[element].dashes = std::max(structure.elements[element].dashes, count_numbers(value));
            }
            else
            {
                add_property_references(structure, element, name, value);
            }
        }

        void add_attribute(svg_structure& structure, const std::uint32_t element, const std::string_view element_name, const std::string_view name, const std::string_view raw)
        {
            const std::string value { unescaped(raw) };
            if (name == "id")
            {
                if (const std::uint32_t index { name_index(structure, value) }; index != no_svg_index)
                    structure.definitions[index].push_back(element);
            }
            else if (name == "style")
            {
                // filter의 입력과 결과의 이름은 CSS에 없는 선언이다. 속성과 겹쳐 적으면 어느 쪽이 남는지가 차례와 값에 달려 있어
                // 가려 읽지 않고 거절한다.
                bool names_result { false };
                const svg_style_reading reading {
                    visit_style(value, [&](const std::string_view property, const std::string_view declared) {
                        names_result = names_result || property == "in" || property == "in2" || property == "result";
                        add_property(structure, element, element_name, property, declared);
                    }),
                };
                structure.empty_declaration = structure.empty_declaration || reading == svg_style_reading::empty_part;
                structure.unreadable_style = structure.unreadable_style || reading == svg_style_reading::unreadable || (names_result && structure.elements[element].kind >= svg_element_kind::primitive);
            }
            else
            {
                add_property(structure, element, element_name, name, value);
            }
        }

        // `position`부터 `marker`를 지난 자리다. 없으면 끝이다.
        [[nodiscard]] std::size_t skip_past(const std::string_view text, const std::size_t position, const std::string_view marker) noexcept
        {
            const std::size_t found { text.find(marker, position) };
            return found == std::string_view::npos ? text.size() : found + marker.size();
        }

        // `<!ATTLIST` 뒤의 글이 이름 공간만 선언하는가. 옛 도구는 `xmlns:xlink`를 여기에 적는다.
        [[nodiscard]] bool declares_only_namespaces(std::string_view text) noexcept
        {
            const auto next_word = [&text] {
                text.remove_prefix(std::min(text.find_first_not_of(" \t\r\n"), text.size()));
                const bool quoted { text.starts_with('"') || text.starts_with('\'') };
                const std::string_view word { text.substr(0, quoted ? skip_past(text, 1, text.substr(0, 1)) : text.find_first_of(" \t\r\n>")) };
                text.remove_prefix(word.size());
                return word;
            };
            static_cast<void>(next_word());
            for (std::string_view name { next_word() }; name.empty() == false; name = next_word())
            {
                if (name.starts_with("xmlns") == false || next_word() != "CDATA")
                    return false;
                const std::string_view given { next_word() };
                if (given == "#FIXED")
                    static_cast<void>(next_word());
            }
            return true;
        }

        // `<!DOCTYPE …>`을 내부 subset까지 건너뛴다. 따옴표와 주석 안의 `]`·`>`는 표식이 아니다. 해석기는 `<!ATTLIST`가
        // 정한 기본값을 요소의 속성으로 채워 넘기므로, 이름 공간 말고 다른 것을 선언하면 `adds_attributes`를 세운다.
        [[nodiscard]] std::size_t skip_declaration(const std::string_view text, std::size_t position, bool& adds_attributes) noexcept
        {
            int brackets { 0 };
            while (position < text.size())
            {
                const std::string_view rest { text.substr(position) };
                const char character { text[position] };
                if (rest.starts_with("<!--"))
                {
                    position = skip_past(text, position + 4, "-->");
                    continue;
                }
                if (rest.starts_with("<?"))
                {
                    position = skip_past(text, position + 2, "?>");
                    continue;
                }
                if (rest.starts_with("<!ATTLIST"))
                    adds_attributes = adds_attributes || declares_only_namespaces(rest.substr(9)) == false;
                if (character == '"' || character == '\'')
                {
                    position = skip_past(text, position + 1, std::string_view { &text[position], 1 });
                    continue;
                }
                if (character == '[')
                    ++brackets;
                else if (character == ']')
                    --brackets;
                else if (character == '>' && brackets <= 0)
                    return position + 1;
                ++position;
            }
            return text.size();
        }

        [[nodiscard]] std::string_view read_name(const std::string_view text, std::size_t& position) noexcept
        {
            const std::size_t start { position };
            while (position < text.size() && xml_space(text[position]) == false && text[position] != '/' && text[position] != '>' && text[position] != '=')
                ++position;
            return text.substr(start, position - start);
        }

        // 태그의 이름 뒤부터 속성을 `visit(이름, 적힌 값)`으로 하나씩 넘기고 `position`을 닫는 `>`에 둔다. 내용을
        // 여는 태그가 아니면(`/>`) 거짓이다.
        bool read_attributes(const std::string_view text, std::size_t& position, const auto& visit)
        {
            const auto skip_spaces = [&text, &position] {
                while (position < text.size() && xml_space(text[position]))
                    ++position;
            };
            bool has_content { true };
            while (position < text.size())
            {
                skip_spaces();
                if (position >= text.size() || text[position] == '>')
                    break;
                if (text[position] == '/' || text[position] == '=')
                {
                    has_content = text[position] != '/';
                    ++position;
                    continue;
                }
                has_content = true;
                const std::string_view name { read_name(text, position) };
                skip_spaces();
                if (position >= text.size() || text[position] != '=')
                    continue;
                ++position;
                skip_spaces();
                if (position >= text.size() || (text[position] != '"' && text[position] != '\''))
                    continue;
                const std::size_t close { text.find(text[position], position + 1) };
                if (close == std::string_view::npos)
                {
                    position = text.size();
                    break;
                }
                visit(name, text.substr(position + 1, close - position - 1));
                position = close + 1;
            }
            return has_content;
        }

        // XML을 재귀 없이 훑어 요소 tree와 참조를 모은다. 문법은 Skia의 해석기가 본다. 겹친 깊이나 요소
        // 수가 여기서 이미 넘거나, 모듈과 똑같이 읽을 수 없거나, 앱이 접었으면 거짓이다.
        [[nodiscard]] bool scan_svg(const std::string_view text, const image_decode_options& options, svg_structure& structure)
        {
            struct open_element
            {
                std::uint32_t index { 0 };
                std::uint32_t last_child { no_svg_index };
                std::string_view name {};
            };

            structure.text = text;
            std::vector<open_element> open {};
            // 지금 연 요소가 글이면 거기에 바로 적은 바이트를 센다. 보존하는 글의 빈칸은 글자처럼 모양을 잡는다.
            const auto count_letters = [&structure, &open](const std::string_view content) {
                if (open.empty() || structure.elements[open.back().index].outline != svg_outline_kind::text)
                    return;
                svg_element& element { structure.elements[open.back().index] };
                const std::uint32_t letters { static_cast<std::uint32_t>(std::ranges::count_if(content, [](const char character) { return xml_space(character) == false; })) };
                element.letters += letters;
                if (element.preserves_space)
                    element.spaces += static_cast<std::uint32_t>(content.size()) - letters;
            };
            std::size_t position { text.find('<') };
            std::size_t next { position };
            for (; next != std::string_view::npos; next = text.find('<', position))
            {
                count_letters(text.substr(position, next - position));
                position = next;
                const std::string_view rest { text.substr(position) };
                if (rest.starts_with("<!--"))
                {
                    position = skip_past(text, position + 4, "-->");
                }
                else if (rest.starts_with("<![CDATA["))
                {
                    const std::size_t start { position + 9 };
                    position = skip_past(text, start, "]]>");
                    count_letters(text.substr(start, position - start));
                }
                else if (rest.starts_with("<?"))
                {
                    position = skip_past(text, position + 2, "?>");
                }
                else if (rest.starts_with("<!"))
                {
                    bool adds_attributes { false };
                    position = skip_declaration(text, position + 2, adds_attributes);
                    if (adds_attributes)
                        return false;
                }
                else if (rest.starts_with("</"))
                {
                    position = skip_past(text, position + 2, ">");
                    if (open.empty() == false)
                        open.pop_back();
                }
                else
                {
                    if (structure.elements.size() >= structure.element_limit || open.size() >= maximum_svg_depth)
                        return false;
                    if (structure.elements.size() % svg_scan_cancel_elements == 0 && decode_cancelled(options))
                        return false;

                    std::size_t end { position + 1 };
                    const std::string_view element_name { read_name(text, end) };
                    const std::uint32_t index { static_cast<std::uint32_t>(structure.elements.size()) };
                    structure.elements.push_back({ .kind = element_kind(element_name), .outline = outline_kind(element_name), .attributes = static_cast<std::uint32_t>(end), .octaves = element_name == "feTurbulence" ? 1 : 0 });
                    if (open.empty() == false)
                    {
                        open_element& parent { open.back() };
                        if (parent.last_child == no_svg_index)
                            structure.elements[parent.index].first_child = index;
                        else
                            structure.elements[parent.last_child].next_sibling = index;
                        parent.last_child = index;
                    }

                    const bool has_content {
                        read_attributes(text, end, [&structure, index, element_name](const std::string_view name, const std::string_view raw) {
                            add_attribute(structure, index, element_name, name, raw);
                        }),
                    };
                    if (structure.references.size() > structure.element_limit || structure.unreadable_style)
                        return false;
                    if (std::exchange(structure.empty_declaration, false) && built_element(element_name) && std::ranges::all_of(open, built_element, &open_element::name))
                        return false;
                    if (has_content)
                        open.push_back({ index, no_svg_index, element_name });
                    position = std::min(end + 1, text.size());
                }
            }
            return true;
        }

        // filter 안에서 결과 하나를 얻는 데 드는 것이다. 첫값은 그리는 요소 자신(`SourceGraphic`)의 것이다.
        struct svg_filter_cost
        {
            // 이어받은 깊이다.
            std::uint32_t depth { 0 };
            // 이 결과를 읽는 그리기에 드는 텍스처다. 그림 하나에 뒤로 미룬 색 표를 더한다.
            std::uint32_t textures { 1 };
            // 이어받은 흐림과 morphology의 수, 하나마다의 값을 더한 것, 그 가운데 morphology의 수다.
            double spreads { 0.0 };
            double spread_weight { 0.0 };
            double morphologies { 0.0 };
            // 결과의 번호다 (`svg_filter_result`). 0이면 primitive의 결과가 아니다.
            std::uint32_t order { 0 };
            // 이 결과를 한 번 얻으며 primitive를 그리는 수다. 같은 결과를 두 번 받으면 두 번 센다.
            double evaluations { 0.0 };
            // 이 결과를 한 번 얻으며 요소의 칠을 그리는 수와, 요소 자신도 받는가다.
            double paints { 0.0 };
            bool source { true };
            // filter 전체의 값이다. primitive마다 한 번씩 그리는 것을 넘어 다시 그리는 수와, 칠을 받는 filter가 요소의 칠을
            // 모두 몇 번 그리는가다. 요소 자신은 몇 번을 받든 한 번 그린다.
            double repeated { 0.0 };
            double drawn_paints { 0.0 };
            // 이어받은 흐림과 morphology의 일이다 (요소 수로 바꾼 값).
            double spread_work { 0.0 };
            // `feTurbulence`가 잡음을 셈하는 일이다.
            double noise_work { 0.0 };
        };

        // filter 안의 결과 하나를 마지막 결과까지 몇 번 그리는지 세는 것이다.
        struct svg_filter_result
        {
            // 마지막으로 받은 결과의 번호다.
            std::uint32_t receiver { 0 };
            // 흐림이나 morphology면 사슬에 더한 일이고, 그 사슬에 morphology가 있는가다.
            double added { 0.0 };
            bool heavy { false };
            // `feTurbulence`의 옥타브 수다. 다시 받으면 잡음도 다시 셈한다.
            double octaves { 0.0 };
            double drawn { 0.0 };
        };

        // `receiver`가 `result`를 받는다.
        struct svg_filter_input
        {
            std::uint32_t receiver { 0 };
            std::uint32_t result { 0 };
        };

        // 흐림과 morphology를 이은 사슬 하나의 일이다. 모두 같은 것이면 하나의 값에 이은 수의 세제곱을 곱한 것이다.
        //  - 섞은 것은 morphology의 수를 한 번 곱한다. 앞의 morphology는 뒤의 흐림이 넓힌 면만큼 커질 뿐이라, 흐림 하나가
        //    붙었다고 morphology가 하나 더 붙은 만큼 무거워지지 않는다.
        [[nodiscard]] double spread_chain_work(const svg_filter_cost& cost) noexcept
        {
            return std::max(cost.spread_weight * cost.spreads * cost.morphologies, svg_blur_elements * cost.spreads * cost.spreads * cost.spreads);
        }

        // filter의 primitive를 따라가 가장 큰 값을 잰다.
        //
        // 요소는 나란히 적히지만 입력을 적지 않은 primitive는 바로 앞의 결과를 받으므로, 겹치지 않은 문서도
        // 이어진 만큼 재귀한다. 그림자를 여럿 더한 filter처럼 갈래가 나란한 것은 가장 긴 갈래만 센다.
        //  - 이름을 모르는 입력은 바로 앞의 결과를 받는 것으로 본다. 같은 이름을 거듭 쓰면 큰 쪽이다.
        //  - 색 표는 어느 primitive를 지나도 남는 것으로 본다. 새로 그려 비우는 primitive도 값에 따라(흐림의
        //    크기가 0일 때 따위) 입력을 그대로 넘긴다.
        //  - 흐림만 이은 것은 가장 긴 사슬 하나로 센다. morphology가 든 사슬은 하나하나가 무거워 나란한 것을 더한다.
        //  - 흐림이든 morphology든 여러 primitive가 한 결과를 받으면 받는 만큼 다시 그린다. primitive 하나가 같은 결과를 두
        //    입력으로 받는 것은 한 번이다 — Skia가 한 번 그려 함께 쓴다. 몇 번 그리는지는 모듈이 그리는 대로 마지막 결과에서
        //    거슬러 오르며 센다.
        [[nodiscard]] svg_filter_cost measure_filter(const svg_structure& structure, const svg_element& filter)
        {
            const auto widen = [](svg_filter_cost& cost, const svg_filter_cost& other) {
                cost.depth = std::max(cost.depth, other.depth);
                cost.textures = std::max(cost.textures, other.textures);
                cost.spreads = std::max(cost.spreads, other.spreads);
                cost.spread_weight = std::max(cost.spread_weight, other.spread_weight);
                cost.morphologies = std::max(cost.morphologies, other.morphologies);
                cost.evaluations = std::max(cost.evaluations, other.evaluations);
                cost.paints = std::max(cost.paints, other.paints);
                cost.source = cost.source || other.source;
            };
            std::unordered_map<std::uint32_t, svg_filter_cost> results {};
            svg_filter_cost previous {};
            svg_filter_cost largest { .source = false };
            double primitives { 0.0 };
            // 가장 무거운 사슬 하나다.
            double chained { 0.0 };
            // 결과의 번호마다의 것이다. 받는 쪽의 번호가 언제나 뒤라, `inputs`를 뒤에서부터 보면 거슬러 오르는 차례다.
            std::vector<svg_filter_result> drawings(1);
            std::vector<svg_filter_input> inputs {};
            const auto take = [&drawings, &inputs](const std::uint32_t receiver, const std::uint32_t result) {
                if (result != 0 && std::exchange(drawings[result].receiver, receiver) != receiver)
                    inputs.push_back({ receiver, result });
            };
            for (std::uint32_t child { filter.first_child }; child != no_svg_index; child = structure.elements[child].next_sibling)
            {
                const svg_element& primitive { structure.elements[child] };
                if (primitive.kind < svg_element_kind::primitive || primitive.kind == svg_element_kind::merge_node)
                    continue;
                const std::uint32_t order { static_cast<std::uint32_t>(drawings.size()) };
                drawings.push_back({ .octaves = static_cast<double>(primitive.octaves) });
                svg_filter_cost before { .source = false };
                // 두 입력을 받는 primitive는 둘을 그리기 하나에서 함께 읽는다.
                std::uint32_t read_together { 0 };
                double evaluations { 1.0 };
                double paints { 0.0 };
                const auto receive = [&](const svg_filter_cost& input) {
                    widen(before, input);
                    evaluations += input.evaluations;
                    paints += input.paints;
                    if (primitive.kind != svg_element_kind::source_primitive)
                        take(order, input.order);
                    read_together = std::min(read_together, maximum_filter_textures) + input.textures;
                };
                const auto follow = [&](const svg_element& element, const bool two_inputs) {
                    bool first { false };
                    bool second { false };
                    for (std::uint32_t index { element.first_reference }; index != no_svg_index; index = structure.references[index].next)
                    {
                        const svg_reference& reference { structure.references[index] };
                        if (reference.kind < svg_reference_kind::input)
                            continue;
                        (reference.kind == svg_reference_kind::input ? first : second) = true;
                        if (reference.name == no_svg_index)
                        {
                            receive({});
                            continue;
                        }
                        if (reference.name == svg_paint_input)
                        {
                            receive({ .paints = 1.0, .source = false });
                            continue;
                        }
                        const auto found { results.find(reference.name) };
                        receive(found == results.end() ? previous : found->second);
                    }
                    if (first == false)
                        receive(previous);
                    if (two_inputs && second == false)
                        receive(previous);
                };
                if (primitive.kind == svg_element_kind::merge)
                {
                    for (std::uint32_t node { primitive.first_child }; node != no_svg_index; node = structure.elements[node].next_sibling)
                        follow(structure.elements[node], false);
                }
                else
                {
                    follow(primitive, primitive.kind == svg_element_kind::primitive_of_two);
                }

                previous.depth = std::min(before.depth, maximum_svg_depth) + svg_filter_primitive_depth;
                previous.textures = std::min(before.textures, maximum_filter_textures) + (primitive.kind == svg_element_kind::transfer ? 1 : 0);
                previous.spreads = before.spreads;
                previous.spread_weight = before.spread_weight;
                previous.morphologies = before.morphologies + (primitive.kind == svg_element_kind::morphology ? 1.0 : 0.0);
                previous.order = order;
                if (primitive.kind == svg_element_kind::blur || primitive.kind == svg_element_kind::morphology)
                {
                    previous.spreads += 1.0;
                    previous.spread_weight += primitive.kind == svg_element_kind::blur ? svg_blur_elements : svg_morphology_elements;
                    chained = std::max(chained, spread_chain_work(previous));
                    const double added { spread_chain_work(previous) - spread_chain_work(before) };
                    drawings[order].added = added;
                    drawings[order].heavy = previous.morphologies > 0.0;
                }
                previous.evaluations = evaluations;
                previous.paints = paints;
                previous.source = before.source;
                primitives += 1.0;
                widen(largest, previous);
                if (primitive.kind == svg_element_kind::primitive_of_two)
                    largest.textures = std::max(largest.textures, read_together);
                if (primitive.result == no_svg_index)
                    continue;
                if (const auto [found, added] { results.try_emplace(primitive.result, previous) }; added == false)
                {
                    widen(found->second, previous);
                    const std::uint32_t earlier { std::exchange(found->second.order, order) };
                    // 빈칸만 다르게 적은 이름은 어느 것을 받을지 모른다. 둘을 다 받는 결과를 하나 세워 그것을 받는 것으로 본다.
                    if (structure.spaced[primitive.result])
                    {
                        found->second.order = static_cast<std::uint32_t>(drawings.size());
                        drawings.emplace_back();
                        take(found->second.order, earlier);
                        take(found->second.order, order);
                    }
                }
            }
            drawings[previous.order].drawn = 1.0;
            for (const svg_filter_input& input : std::views::reverse(inputs))
                drawings[input.result].drawn += drawings[input.receiver].drawn;
            // 가장 무거운 사슬에 다시 그리는 것을 더한 값과, morphology가 든 것을 그리는 만큼 모두 더한 값이다.
            double redrawn { chained };
            double heavy { 0.0 };
            for (const svg_filter_result& result : drawings)
            {
                redrawn += result.added * std::max(result.drawn - 1.0, 0.0);
                heavy += result.heavy ? result.added * result.drawn : 0.0;
                largest.noise_work += result.octaves * result.drawn * svg_octave_elements;
            }
            largest.repeated = std::max(largest.evaluations - primitives, 0.0);
            largest.drawn_paints = largest.paints > 0.0 && largest.source ? largest.paints + 1.0 : largest.paints;
            largest.spread_work = std::max(redrawn, heavy);
            return largest;
        }

        // `clipPath` 안의 요소 하나가 내는 윤곽의 크기다.
        struct svg_outline
        {
            bool measured { false };
            // `bounds`가 바깥 요소의 좌표에서 놓인 자리인가. 모르면 어느 것과도 겹치는 것으로 본다.
            bool placed { false };
            SkRect bounds { SkRect::MakeEmpty() };
            double points { 0.0 };
            // 선끼리 만나거나 가로지르는 자리의 수다.
            double crossings { 0.0 };
            // 그 가운데 선끼리 정말로 꿰뚫고 지나가, 합친 결과에 점으로 남는 자리의 수다.
            double crossed { 0.0 };
            // 여기까지 합치는 일이다 (요소 수로 바꾼 값).
            double work { 0.0 };
            // 바깥 요소의 좌표에 놓인 선들이다. 자리를 모르거나 모으는 상한을 다 썼으면 비어 있다.
            std::vector<outline_segment> segments {};
        };

        // 선 하나를 다른 요소로 넘기는 일이다. `maximum_outline_checks`에서 빼므로 모으는 선의 메모리도 여기서 막힌다.
        constexpr std::uint64_t svg_segment_checks { 128 };

        // 문서 하나의 윤곽을 재며 쓰는 것이다.
        struct svg_outline_budget
        {
            const image_decode_options* options { nullptr };
            // 요소 수의 상한이다.
            double limit { 0.0 };
            // 경로 하나가 스스로 만나는 자리의 수가 언제나 `clipPath`까지 올라가는가. 글 안에 적은 경로의 것은 글에서 버려진다.
            bool crossings_kept { false };
            std::uint64_t checks { maximum_outline_checks };

            // 앱이 접었는가. 접었으면 남은 윤곽도 견주지 않는다.
            [[nodiscard]] bool cancelled()
            {
                if (decode_cancelled(*options) == false)
                    return false;
                checks = 0;
                return true;
            }
        };

        // 선 말고는 모두 옮겨 적고, 선은 상한이 남았을 때만 옮긴다. 하나를 `use` 여럿이 부르면 부를 때마다 옮긴다. 옮기지
        // 못하면 상한을 다 쓴 것이다 — 선이 빠진 채 견주면 적게 센다.
        [[nodiscard]] svg_outline borrow_outline(const svg_outline& other, std::uint64_t& checks)
        {
            svg_outline outline { .measured = other.measured, .placed = other.placed, .bounds = other.bounds, .points = other.points, .crossings = other.crossings, .crossed = other.crossed, .work = other.work };
            if (const std::uint64_t cost { svg_segment_checks * other.segments.size() }; cost <= checks)
            {
                checks -= cost;
                outline.segments = other.segments;
            }
            else
            {
                checks = 0;
            }
            return outline;
        }

        // 윤곽의 점과 스스로 가로지르는 자리를 센다. 곡선은 조절점을 감싼 사각형이 겹치면 가로지르는 것으로 본다. 한 경로가 같은
        // 선을 거듭 지나면 겹친 짝의 일을 더한다.
        //
        // 이미 상한을 넘었으면 더 견주지 않는다. 거절을 앞당길 뿐 열리는 문서는 달라지지 않는다: `clipPath`는 자식이 하나여도 점² × 3
        // ÷ 1024를 더하고, 만난 자리와 겹친 짝은 견줄수록 늘기만 하며, 겹친 선이 있으면 포개진 깊이는 2보다 작지 않다.
        void measure_path(const SkPath& path, svg_outline& outline, svg_outline_budget& budget)
        {
            std::vector<outline_segment>& segments { outline.segments };
            SkPathIter iterator { path.iter() };
            while (const std::optional<SkPathIter::Rec> part { iterator.next() })
            {
                if (part->fVerb == SkPathVerb::kMove)
                    continue;
                segments.push_back({ outline_bounds(part->fPoints), part->fPoints.front(), part->fPoints.back(), part->fVerb == SkPathVerb::kLine || part->fVerb == SkPathVerb::kClose });
            }
            outline.points = static_cast<double>(segments.size());
            outline.crossings = outline.points * outline.points / 2.0;
            outline.bounds = path.getBounds();
            outline.placed = path.isFinite();
            if (const double least { outline.points * outline.points * 3.0 / outline_points_per_element }; least > budget.limit)
            {
                outline.work = least;
                return;
            }

            std::uint64_t crossings { 0 };
            outline_overlaps overlaps { segments };
            const auto count_pair = [&](const outline_segment& one, const outline_segment& other) {
                crossings += segments_touch(one, other) ? 1 : 0;
                outline.crossed += segments_cross(one, other) ? 1.0 : 0.0;
                overlaps.add(one, other);
            };
            const auto stop = [&budget, &crossings, &overlaps] {
                const double met { static_cast<double>(crossings) };
                return budget.cancelled() || overlap_work(overlaps.pairs(), 2.0) > budget.limit || (budget.crossings_kept && met * met / outline_crossings_per_element > budget.limit);
            };
            // 멈추면 만나는 자리는 모든 짝이 가로지르는 것으로 남는다.
            if (visit_near_segments(segments, budget.checks, stop, count_pair))
                outline.crossings = static_cast<double>(crossings);
            outline.work = overlap_work(overlaps.pairs(), overlaps.depth());
            // 견주는 상한을 다 썼으면 센 것은 반쪽이다. 모든 선이 가로지르고 포개진 것으로 본다.
            if (budget.checks == 0)
            {
                outline.crossed = outline.points * outline.points / 2.0;
                outline.work = std::max(outline.work, unchecked_overlap_work(outline.points));
            }
        }

        // `transform`에 적은 변환을 차례로 이은 것이다. 모듈이 읽는 것과 같다고 할 수 없으면 빈 값이다 — 모듈은 하나라도
        // 읽지 못하면 목록을 통째로 버린다.
        //  - 변환 사이에는 빈칸이나 쉼표 하나를 받는다. 빈칸 뒤의 쉼표는 모듈이 읽지 못한다.
        [[nodiscard]] std::optional<SkMatrix> read_transform(const std::string_view value)
        {
            const std::string text { value };
            const char* cursor { text.c_str() };
            const char* const end { cursor + text.size() };
            const auto skip = [&cursor](const std::string_view characters) {
                const char* const start { cursor };
                while (*cursor != '\0' && characters.find(*cursor) != std::string_view::npos)
                    ++cursor;
                return cursor != start;
            };
            constexpr std::string_view spaces { " \t\r\n" };
            constexpr std::string_view separators { " \t\r\n,;" };
            constexpr std::string_view names[] { "matrix", "translate", "scale", "rotate", "skewX", "skewY" };

            SkMatrix result { SkMatrix::I() };
            skip(spaces);
            do
            {
                const auto name { std::ranges::find_if(names, [cursor, end](const std::string_view known) { return std::string_view { cursor, end }.starts_with(known); }) };
                if (name == std::end(names))
                    return std::nullopt;
                cursor += name->size();
                skip(spaces);
                if (*cursor++ != '(')
                    return std::nullopt;

                float values[6] {};
                std::size_t count { 0 };
                for (bool more { true }; more;)
                {
                    const char* const next { count < std::size(values) ? SkParse::FindScalar(cursor, &values[count]) : nullptr };
                    if (next == nullptr || std::isfinite(values[count]) == false)
                        return std::nullopt;
                    cursor = next;
                    ++count;
                    const bool spaced { skip(spaces) };
                    more = *cursor != ')';
                    if (more && skip(separators) == false && spaced == false)
                        return std::nullopt;
                }
                ++cursor;

                if (*name == "matrix" && count == 6)
                    result.preConcat(SkMatrix::MakeAll(values[0], values[2], values[4], values[1], values[3], values[5], 0.0f, 0.0f, 1.0f));
                else if (*name == "translate" && count <= 2)
                    result.preConcat(SkMatrix::Translate(values[0], values[1]));
                else if (*name == "scale" && count <= 2)
                    result.preConcat(SkMatrix::Scale(values[0], count == 1 ? values[0] : values[1]));
                else if (*name == "rotate" && (count == 1 || count == 3))
                    result.preConcat(SkMatrix::RotateDeg(values[0], { values[1], values[2] }));
                else if (*name == "skewX" && count == 1)
                    result.preConcat(SkMatrix::Skew(std::tan(SkDegreesToRadians(values[0])), 0.0f));
                else if (*name == "skewY" && count == 1)
                    result.preConcat(SkMatrix::Skew(0.0f, std::tan(SkDegreesToRadians(values[0]))));
                else
                    return std::nullopt;

                if (skip(spaces) == false && *cursor == ',')
                {
                    ++cursor;
                    skip(spaces);
                }
            } while (*cursor != '\0');
            return result;
        }

        // 요소가 스스로 내는 윤곽과, 요소가 놓인 변환이다. 어디에 놓이는지 읽지 못하면 변환이 없다.
        struct svg_placed_outline
        {
            svg_outline own {};
            std::optional<SkMatrix> transform { SkMatrix::I() };
        };

        [[nodiscard]] svg_placed_outline read_outline(const svg_structure& structure, const svg_element& element, svg_outline_budget& budget)
        {
            svg_placed_outline result {};
            std::vector<std::string> data {};
            // 도형의 자리다. 단위나 퍼센트를 적은 길이는 읽지 않고 자리를 모르는 것으로 본다.
            struct length
            {
                std::string_view name {};
                float value { 0.0f };
                bool given { false };
            };
            length lengths[] { { "x" }, { "y" }, { "width" }, { "height" }, { "cx" }, { "cy" }, { "r" }, { "rx" }, { "ry" }, { "x1" }, { "y1" }, { "x2" }, { "y2" } };
            // 같은 것을 속성과 `style`에 거듭 적으면 모듈은 읽히는 것 가운데 뒤의 것을 쓴다. 무엇이 읽히는지 가리지 않고, 윤곽은
            // 가장 무거운 것으로 보고 자리는 모르는 것으로 본다.
            bool plain { true };
            bool transformed { false };
            bool unplaced { false };
            const auto read = [&](const std::string_view name, const std::string_view value) {
                if (name == "transform")
                {
                    unplaced = unplaced || transformed;
                    transformed = true;
                    result.transform = read_transform(value);
                }
                else if (name == "viewBox" || name == "clipPathUnits")
                {
                    unplaced = true;
                }
                else if ((name == "d" && element.outline == svg_outline_kind::path) || (name == "points" && element.outline == svg_outline_kind::points))
                {
                    data.emplace_back(value);
                }
                for (length& entry : lengths)
                {
                    if (entry.name != name)
                        continue;
                    plain = plain && entry.given == false;
                    entry.given = true;
                    const std::string number { value };
                    const char* const end { SkParse::FindScalar(number.c_str(), &entry.value) };
                    plain = plain && end != nullptr && trimmed(end).empty();
                }
            };
            std::size_t position { element.attributes };
            read_attributes(structure.text, position, [&read](const std::string_view name, const std::string_view raw) {
                const std::string value { unescaped(raw) };
                if (name == "style")
                    static_cast<void>(visit_style(value, read));
                else
                    read(name, value);
            });
            if (unplaced)
                result.transform.reset();

            const auto at = [&lengths](const std::string_view name) {
                return std::ranges::find(lengths, name, &length::name)->value;
            };
            svg_outline& own { result.own };
            const auto place = [&own, plain](const double points, const SkPath& path) {
                const SkRect& bounds { path.getBounds() };
                own.points = points;
                own.crossings = points;
                own.bounds = bounds;
                own.placed = plain && bounds.isFinite();
                if (own.placed)
                    append_segments(path, 0, own.segments);
            };
            switch (element.outline)
            {
            case svg_outline_kind::path:
            case svg_outline_kind::points:
                for (const std::string& written : data)
                {
                    svg_outline outline {};
                    if (const std::optional<SkPath> path { SkParsePath::FromSVGString((element.outline == svg_outline_kind::points ? "M" + written : written).c_str()) }; path.has_value())
                    {
                        measure_path(*path, outline, budget);
                    }
                    else if (element.outline == svg_outline_kind::points)
                    {
                        // 모듈은 점 목록을 따로 읽으므로 여기서 읽지 못한 것도 그릴 수 있다. 적은 길이만큼으로 본다.
                        outline.points = static_cast<double>(written.size()) / 4.0;
                        outline.crossings = outline.points * outline.points / 2.0;
                    }
                    own.points = std::max(own.points, outline.points);
                    own.crossings = std::max(own.crossings, outline.crossings);
                    own.crossed = std::max(own.crossed, outline.crossed);
                    own.work = std::max(own.work, outline.work);
                    own.bounds = outline.bounds;
                    own.placed = outline.placed && data.size() == 1;
                    if (own.placed)
                        own.segments = std::move(outline.segments);
                }
                break;
            case svg_outline_kind::rectangle:
                // 모서리를 둥글리면 모서리마다 곡선이 하나씩 더 든다.
                place(at("rx") != 0.0f || at("ry") != 0.0f || plain == false ? 8.0 : 4.0, SkPath::Rect(SkRect::MakeXYWH(at("x"), at("y"), at("width"), at("height"))));
                break;
            case svg_outline_kind::ellipse:
            {
                const float across { std::max(at("r"), at("rx")) };
                const float down { std::max(at("r"), at("ry")) };
                place(4.0, SkPath::Oval(SkRect::MakeLTRB(at("cx") - across, at("cy") - down, at("cx") + across, at("cy") + down)));
                break;
            }
            case svg_outline_kind::line:
                place(1.0, SkPath::Line({ at("x1"), at("y1") }, { at("x2"), at("y2") }));
                break;
            case svg_outline_kind::text:
                own.points = element.letters * svg_letter_points;
                break;
            case svg_outline_kind::use:
            case svg_outline_kind::container:
                // `x`와 `y`는 부른 것이나 안의 좌표를 옮긴다.
                if (result.transform.has_value())
                    result.transform->preTranslate(at("x"), at("y"));
                if (plain == false)
                    result.transform.reset();
                break;
            }
            return result;
        }

        // 자식이나 부른 것의 윤곽을 모듈이 합치는 순서대로 모은다.
        //  - 묶음은 자식마다 한 번씩 합치고(`SkSVGContainer`), 요소에 걸린 `clip-path`도 한 번 더 자른다.
        //  - 자리를 아는 둘이 떨어져 있으면 서로 가로지르지 않는다. 그 밖에는 모든 선이 가로지르는 것으로 본다.
        //  - 앞에서 정말로 가로지른 자리는 합친 결과의 점이 되어, 뒤의 합치기마다 다시 거친다. 이것은 만나는 자리를 하나씩 견주어
        //    세고, 자리를 모르는 것끼리는 세지 않는다.
        [[nodiscard]] svg_outline join_outlines(const svg_element& element, const svg_placed_outline& placed, std::vector<svg_outline>& parts, svg_outline_budget& budget)
        {
            svg_outline joined { .placed = placed.transform.has_value() };
            for (const svg_outline& part : parts)
            {
                joined.points += part.points;
                joined.crossings += part.crossings;
                joined.crossed += part.crossed;
                joined.work += part.work;
                joined.placed = joined.placed && part.placed;
                // 선처럼 넓이가 없는 자리도 빼지 않는다.
                if (&part == &parts.front())
                    joined.bounds = part.bounds;
                else
                    joined.bounds.joinPossiblyEmptyRect(part.bounds);
            }
            if (joined.placed)
                joined.bounds = placed.transform->mapRect(joined.bounds);
            if (element.outline == svg_outline_kind::text)
            {
                // 글은 글자의 윤곽을 합치지 않고 잇는다. 글자의 자리는 재지 않으므로 모두 겹친 것으로 본다.
                const double letters { joined.points / svg_letter_points };
                joined.crossings = letters * letters * svg_letter_crossings;
                joined.placed = false;
                return joined;
            }

            // 선들을 모아 바깥 요소의 좌표로 옮긴다.
            const auto gather = [&joined, &parts](const bool numbered) {
                for (std::size_t index { 0 }; index < parts.size(); ++index)
                {
                    std::vector<outline_segment>& segments { parts[index].segments };
                    if (parts[index].placed == false)
                        continue;
                    if (numbered)
                        for (outline_segment& segment : segments)
                            segment.outline = static_cast<std::uint32_t>(index);
                    if (joined.segments.empty())
                        joined.segments = std::move(segments);
                    else
                        joined.segments.insert(joined.segments.end(), segments.begin(), segments.end());
                }
            };
            const auto leave = [&joined, &placed] {
                if (joined.placed == false)
                    joined.segments.clear();
                else if (placed.transform->isIdentity() == false)
                    for (outline_segment& segment : joined.segments)
                        segment = { placed.transform->mapRect(segment.bounds), placed.transform->mapPoint(segment.from), placed.transform->mapPoint(segment.to), segment.straight };
            };
            // 선처럼 넓이가 없는 자리도 닿으면 떨어진 것이 아니다.
            const auto apart = [](const svg_outline& one, const svg_outline& other) {
                return one.bounds.left() > other.bounds.right() || other.bounds.left() > one.bounds.right() || one.bounds.top() > other.bounds.bottom() || other.bounds.top() > one.bounds.bottom();
            };
            const double operations { static_cast<double>(parts.size()) - (element.outline == svg_outline_kind::container ? 0.0 : 1.0) };
            if (operations <= 0.0)
            {
                gather(false);
                leave();
                return joined;
            }
            joined.work += joined.points * joined.points * (operations + 2.0) / outline_points_per_element;
            if (joined.work > budget.limit)
                return joined;

            for (std::size_t first { 0 }; first < parts.size(); ++first)
            {
                for (std::size_t second { first + 1 }; second < parts.size(); ++second)
                {
                    const svg_outline& one { parts[first] };
                    const svg_outline& other { parts[second] };
                    if (one.placed == false || other.placed == false || apart(one, other) == false)
                        joined.crossings += one.points * other.points;
                }
            }
            joined.work += joined.crossings * joined.crossings / outline_crossings_per_element;
            // 이것만으로 넘으면 선끼리 견주지 않는다.
            if (joined.work > budget.limit)
                return joined;

            gather(true);
            std::vector<double> crossed(parts.size());
            const auto count_pair = [&crossed](const outline_segment& one, const outline_segment& other) {
                if (one.outline != other.outline && segments_cross(one, other))
                    crossed[std::max(one.outline, other.outline)] += 1.0;
            };
            static_cast<void>(visit_near_segments(joined.segments, budget.checks, [&budget] { return budget.cancelled(); }, count_pair));
            // 견주는 상한을 다 썼으면 자리를 아는 윤곽 가운데 겹치는 것은 모든 선이 가로지르는 것으로 본다.
            if (budget.checks == 0)
            {
                for (std::size_t first { 0 }; first < parts.size(); ++first)
                {
                    for (std::size_t second { first + 1 }; second < parts.size(); ++second)
                    {
                        if (parts[first].placed && parts[second].placed && apart(parts[first], parts[second]) == false)
                            crossed[second] += parts[first].points * parts[second].points;
                    }
                }
            }
            double points { 0.0 };
            double settled { 0.0 };
            for (std::size_t index { 0 }; index < parts.size(); ++index)
            {
                points += parts[index].points;
                joined.work += settled * (settled + 2.0 * points) / outline_points_per_element;
                settled += parts[index].crossed + crossed[index];
            }
            joined.crossed = settled;
            leave();
            return joined;
        }

        // 참조를 펼친 요소 수와 깊이가 상한 안인가. 자기를 다시 거치는 참조는 거짓이다.
        [[nodiscard]] bool expansion_within_limits(const svg_structure& structure, const image_decode_options& options)
        {
            enum class visit
            {
                none,
                open,
                done,
            };
            struct measure
            {
                visit state { visit::none };
                std::uint32_t depth { 0 };
                // 펼친 요소 수와, 이것을 그릴 때의 도형 그리기 수다.
                std::uint64_t elements { 0 };
                std::uint64_t shapes { 0 };
                // `elements` 가운데 filter나 `clipPath`가 불릴 때마다 드는 일이다.
                std::uint64_t called { 0 };
                // `elements` 가운데 이 요소가 칠로 적은 pattern 한 벌이다. filter는 안의 primitive가 적은 것을 더한다.
                std::uint64_t patterns { 0 };
                bool pattern { false };
            };

            if (structure.elements.empty())
                return true;
            // 번호가 요소 수 아래면 요소이고 그 위는 이름이다. 이름은 그 이름을 쓴 요소들 가운데 가장 큰 값이다.
            const std::uint32_t element_count { static_cast<std::uint32_t>(structure.elements.size()) };
            std::vector<measure> measured(structure.elements.size() + structure.definitions.size());
            std::vector<std::uint32_t> pending { 0 };
            // 자식, 참조한 이름, 이름을 쓴 요소를 하나씩 넘긴다.
            const auto for_each_target = [&structure, element_count](const std::uint32_t index, const auto& visit_target) {
                if (index >= element_count)
                {
                    for (const std::uint32_t definition : structure.definitions[index - element_count])
                        visit_target(definition, svg_reference_kind::content);
                    return;
                }
                const svg_element& element { structure.elements[index] };
                for (std::uint32_t child { element.first_child }; child != no_svg_index; child = structure.elements[child].next_sibling)
                    visit_target(child, svg_reference_kind::content);
                for (std::uint32_t reference { element.first_reference }; reference != no_svg_index; reference = structure.references[reference].next)
                    if (structure.references[reference].kind < svg_reference_kind::input)
                        visit_target(element_count + structure.references[reference].name, structure.references[reference].kind);
            };
            const auto capped = [limit = structure.element_limit](const std::uint64_t value) {
                return std::min(value, limit + 1);
            };
            const auto capped_work = [limit = structure.element_limit](const double work) {
                return work <= static_cast<double>(limit) ? static_cast<std::uint64_t>(work) : limit + 1;
            };

            // `clipPath`가 합치는 윤곽을 아래에서 위로 잰다. 여기 닿는 것은 모두 위에서 순환이 없다고 본 뒤다.
            std::vector<svg_outline> outlines {};
            svg_outline_budget budget { .options = &options, .limit = static_cast<double>(structure.element_limit) };
            // 글이 글 아닌 것을 품거나 부르면 참이다.
            const auto text_holds_outline = [&structure, &for_each_target, element_count] {
                bool holds { false };
                for (std::uint32_t index { 0 }; index < element_count && holds == false; ++index)
                {
                    if (structure.elements[index].outline != svg_outline_kind::text)
                        continue;
                    for_each_target(index, [&structure, &holds, element_count](const std::uint32_t target, const svg_reference_kind kind) {
                        holds = holds || (kind == svg_reference_kind::content && (target >= element_count || structure.elements[target].outline != svg_outline_kind::text));
                    });
                }
                return holds;
            };
            const auto outline_work = [&](const std::uint32_t root) {
                if (outlines.empty())
                    budget.crossings_kept = text_holds_outline() == false;
                outlines.resize(measured.size());
                std::vector<std::uint32_t> waiting { root };
                std::vector<svg_outline> parts {};
                while (waiting.empty() == false)
                {
                    const std::uint32_t index { waiting.back() };
                    svg_outline& outline { outlines[index] };
                    const std::size_t count { waiting.size() };
                    if (outline.measured == false)
                    {
                        for_each_target(index, [&outlines, &waiting](const std::uint32_t target, const svg_reference_kind kind) {
                            if (kind == svg_reference_kind::content && outlines[target].measured == false)
                                waiting.push_back(target);
                        });
                    }
                    if (waiting.size() != count)
                        continue;
                    waiting.pop_back();
                    if (outline.measured)
                        continue;

                    if (index >= element_count)
                    {
                        // 이름을 여럿이 쓰면 어느 것이 불릴지 모르므로 가장 큰 값을 모으고 자리는 버린다.
                        const std::vector<std::uint32_t>& definitions { structure.definitions[index - element_count] };
                        for (const std::uint32_t definition : definitions)
                        {
                            const svg_outline& other { outlines[definition] };
                            if (definitions.size() == 1)
                                outline = borrow_outline(other, budget.checks);
                            outline.points = std::max(outline.points, other.points);
                            outline.crossings = std::max(outline.crossings, other.crossings);
                            outline.crossed = std::max(outline.crossed, other.crossed);
                            outline.work = std::max(outline.work, other.work);
                            outline.bounds = other.bounds;
                            outline.placed = other.placed && definitions.size() == 1;
                        }
                    }
                    else
                    {
                        const svg_element& element { structure.elements[index] };
                        svg_placed_outline placed { read_outline(structure, element, budget) };
                        parts.clear();
                        if (placed.own.points > 0.0)
                            parts.push_back(std::move(placed.own));
                        bool called { false };
                        for_each_target(index, [&](const std::uint32_t target, const svg_reference_kind kind) {
                            if (kind != svg_reference_kind::content || outlines[target].points <= 0.0)
                                return;
                            parts.push_back(borrow_outline(outlines[target], budget.checks));
                            if (target < element_count)
                                return;
                            // `use`가 부른 것은 그 자리에 놓이지만, 자르는 윤곽은 요소의 변환을 다르게 받는다.
                            if (element.outline != svg_outline_kind::use || called)
                                parts.back().placed = false;
                            called = true;
                        });
                        outline = join_outlines(element, placed, parts, budget);
                    }
                    outline.measured = true;
                }
                return outlines[root].work;
            };

            while (pending.empty() == false)
            {
                const std::uint32_t index { pending.back() };
                measure& own { measured[index] };
                if (own.state == visit::none)
                {
                    // 가리키는 것을 먼저 잰다. 열려 있는 것을 다시 만나면 순환이다.
                    own.state = visit::open;
                    bool cycle { false };
                    for_each_target(index, [&measured, &pending, &cycle](const std::uint32_t target, const svg_reference_kind) {
                        if (measured[target].state == visit::open)
                            cycle = true;
                        else if (measured[target].state == visit::none)
                            pending.push_back(target);
                    });
                    if (cycle)
                        return false;
                    continue;
                }
                pending.pop_back();
                if (own.state == visit::done)
                    continue;
                own.state = visit::done;

                if (index >= element_count)
                {
                    for_each_target(index, [&measured, &own](const std::uint32_t target, const svg_reference_kind) {
                        const measure& other { measured[target] };
                        own.depth = std::max(own.depth, other.depth);
                        own.elements = std::max(own.elements, other.elements);
                        own.shapes = std::max(own.shapes, other.shapes);
                        own.pattern = own.pattern || other.pattern;
                    });
                    continue;
                }

                // pattern 칠은 자손이 이어받는다. 가장 깊은 도형에서 pattern으로 들어갈 수 있어 깊이를
                // 잇고, pattern 안의 도형도 다른 쪽 칠(`fill`·`stroke`)을 이어받아 그만큼 더 그린다.
                const svg_element& written { structure.elements[index] };
                std::uint64_t elements { capped(std::uint64_t { 1 } + written.letters + written.spaces + written.numbers / svg_numbers_per_element + written.address / svg_address_bytes_per_element) };
                std::uint64_t shapes { 0 };
                std::uint32_t depth { 0 };
                std::uint32_t paint_depth { 0 };
                std::uint32_t fill_depth { 0 };
                std::uint32_t stroke_depth { 0 };
                std::uint64_t fill_shapes { 0 };
                std::uint64_t stroke_shapes { 0 };
                for_each_target(index, [&](const std::uint32_t target, const svg_reference_kind kind) {
                    const measure& other { measured[target] };
                    if (kind == svg_reference_kind::content)
                    {
                        depth = std::max(depth, other.depth);
                        // filter와 `clipPath`는 적힌 자리에서 그려지지 않는다.
                        elements = capped(elements + other.elements - (target < element_count ? other.called : 0));
                        shapes = capped(shapes + other.shapes);
                        if (target < element_count && structure.elements[index].kind == svg_element_kind::filter)
                            own.patterns = capped(own.patterns + other.patterns);
                    }
                    else if (other.pattern == false)
                    {
                        // gradient는 내용을 그리지 않아 깊이를 잇지 않는다. 수는 아래에서 칠하는 도형마다 센다.
                        paint_depth = std::max(paint_depth, other.depth);
                        if (kind != svg_reference_kind::fill && kind != svg_reference_kind::stroke)
                            elements = capped(elements + other.elements);
                    }
                    else if (kind == svg_reference_kind::fill)
                    {
                        fill_depth = std::max(fill_depth, other.depth);
                        fill_shapes = capped(fill_shapes + other.shapes);
                    }
                    else
                    {
                        stroke_depth = std::max(stroke_depth, other.depth);
                        stroke_shapes = capped(stroke_shapes + other.shapes);
                    }
                });
                shapes = std::max<std::uint64_t>(shapes, 1);
                // pattern의 내용은 그것으로 칠하는 도형마다 다시 그려지고, gradient의 정지점은 도형마다 다시 읽힌다. 칠은 자손이
                // 이어받으므로 묶음에 적어도 도형마다 적은 것과 같이 센다.
                for_each_target(index, [&](const std::uint32_t target, const svg_reference_kind kind) {
                    const measure& other { measured[target] };
                    if (kind != svg_reference_kind::fill && kind != svg_reference_kind::stroke)
                        return;
                    const std::uint64_t times { capped(shapes * (1 + (kind == svg_reference_kind::fill ? stroke_shapes : fill_shapes))) };
                    elements = capped(elements + other.elements * times);
                    if (other.pattern)
                        own.patterns = capped(own.patterns + other.elements);
                });
                depth = std::max(depth + fill_depth + stroke_depth, paint_depth);
                const svg_element_kind own_kind { structure.elements[index].kind };
                if (own_kind == svg_element_kind::filter)
                {
                    const svg_filter_cost cost { measure_filter(structure, structure.elements[index]) };
                    if (cost.textures > maximum_filter_textures)
                        return false;
                    depth += cost.depth;
                    // filter나 primitive가 칠을 정하면 그것이 요소의 칠을 덮는다. 한 벌은 위에서 세었다.
                    const double own_paints { static_cast<double>(own.patterns) * std::max(cost.drawn_paints - 1.0, 0.0) };
                    own.called = capped_work(cost.repeated * svg_filter_evaluation_elements + cost.spread_work + cost.noise_work + own_paints);
                    // 요소의 칠은 filter가 그리는 도형 수만큼 센다. 칠을 받는 수가 primitive의 수보다 많으면 그만큼으로 올린다.
                    shapes = std::max(shapes, capped_work(cost.drawn_paints));
                }
                else if (own_kind == svg_element_kind::clip)
                {
                    own.called = capped_work(outline_work(index));
                }
                elements = capped(elements + own.called);
                depth += depth_cost(own_kind);
                own.shapes = capped(capped(shapes * (1 + fill_shapes)) * (1 + stroke_shapes));
                // 점선의 목록은 획을 칠하는 도형마다 새 점선으로 옮겨지고 그린 것이 들고 있다. 자손이 이어받으므로 적은 요소
                // 아래의 도형 수만큼 센다. 짧은 목록은 내림해 더하지 않는다.
                //  - 이어받는 속성을 바꾸는 자손은 그리는 동안 이어받은 것 전체를 한 벌씩 따로 든다. 도형이 적어도 겹친 단수만큼은
                //    목록이 함께 살아 있으므로 깊이보다 적게 곱하지 않는다.
                elements = capped(elements + written.dashes / svg_numbers_per_element * std::max<std::uint64_t>(own.shapes, depth));
                if (elements > structure.element_limit || depth > maximum_svg_depth)
                    return false;
                own.elements = elements;
                own.depth = depth;
                own.pattern = own_kind == svg_element_kind::pattern;
            }
            return true;
        }

        [[nodiscard]] bool within_svg_limits(const std::string_view text, const image_decode_options& options)
        {
            std::string converted { utf8_from_utf16(text) };
            if (converted.empty())
                converted = utf8_from_latin(text);
            svg_structure structure { .element_limit = document_element_limit(options) };
            return scan_svg(converted.empty() ? text : std::string_view { converted }, options, structure) && expansion_within_limits(structure, options);
        }

        // 읽은 바이트를 SVG로 세워 한 번 기록한다.
        //
        // DOM이 아니라 기록한 그림(`SkPicture`)을 내준다. DOM은 그릴 때마다 상태를 바꾸지만
        // 그림은 만들어진 뒤 바뀌지 않아 thread 사이로 나눠 그려도 된다 (image_backing.h).
        //  - 밖의 자원은 열지 않는다. `<image href>`의 파일·네트워크 경로는 SVG 파일 하나를
        //    여는 일이 디스크와 네트워크를 건드리는 길이 된다 — 그래서 `data:` URI만 푼다.
        //    그것도 픽셀 상한을 건 뒤 지금 미리 풀어(`kPreDecode`) 그림에 픽셀로 담는다
        //    (`embedded_images.h`). 그릴 때 풀면 UI thread가 코덱을 돈다.
        //  - 글자는 시스템 글꼴로 그린다. 모양 잡기는 텍스트 기능을 켠 구성만 HarfBuzz이고,
        //    끈 구성은 모듈의 기본(primitive)이다 (`text_shaping.h`).
        [[nodiscard]] ui_image decode_svg(sk_sp<SkData> data, const image_decode_options& options, image_decode_error& error)
        {
            register_optional_image_decoders();
            const bool within { within_svg_limits({ static_cast<const char*>(data->data()), data->size() }, options) };
            // 문서를 풀기 **전에** 묻는다. 훑다가 접은 것도 여기서 `cancelled`가 된다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            if (within == false)
            {
                error = make_error(image_decode_error_kind::unsupported_format, u8"The SVG nests or repeats its elements beyond the decode limit, or is written in a way readers disagree on.");
                return {};
            }

            const sk_sp<SkFontMgr> fonts { platform_font_source().make_uncached_manager() };
            const sk_sp<image_input::embedded_image_provider> resources { sk_make_sp<image_input::embedded_image_provider>(fonts, options, false) };
            SkSVGDOM::Builder builder {};
            builder.setFontManager(fonts);
            builder.setResourceProvider(resources);
            if (sk_sp<SkShapers::Factory> shaping { text_shaping_factory() }; shaping != nullptr)
                builder.setTextShapingFactory(std::move(shaping));

            SkMemoryStream stream { std::move(data) };
            const sk_sp<SkSVGDOM> document { builder.make(stream) };
            if (document == nullptr || document->getRoot() == nullptr)
            {
                error = make_error(image_decode_error_kind::unsupported_format, u8"The data is not an SVG document.");
                return {};
            }
            // XML을 다 푼 자리다. 큰 문서는 여기까지가 시간의 대부분이다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }

            const SkSize intrinsic { intrinsic_svg_size(*document->getRoot()) };
            if (usable_extent(intrinsic.width()) == false || usable_extent(intrinsic.height()) == false)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The SVG has no usable size: its root needs width and height or a viewBox.");
                return {};
            }

            // 고유 크기를 정수로 옮긴 뒤 상한(`max_width`·`max_height`)을 건다. 벡터라 픽셀을
            // 아끼는 값은 아니고, 그림 자신의 좌표계 크기를 정한다 — 칸 맞추기의 비율과
            // 조각의 좌표가 이 크기다. 기록은 이 크기로 늘이거나 줄여 그린다.
            const int width { static_cast<int>(std::lround(intrinsic.width())) };
            const int height { static_cast<int>(std::lround(intrinsic.height())) };
            const image_pixel_size size { decoded_image_size(width > 0 ? width : 1, height > 0 ? height : 1, options) };

            document->setContainerSize(intrinsic);
            SkPictureRecorder recorder {};
            SkCanvas* const canvas { recorder.beginRecording(SkRect::MakeIWH(size.width, size.height)) };
            canvas->scale(static_cast<float>(size.width) / intrinsic.width(), static_cast<float>(size.height) / intrinsic.height());
            document->render(canvas);
            sk_sp<SkPicture> picture { recorder.finishRecordingAsPicture() };
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            // 내장 그림은 그리면서 연다. 거절했으면 그 그림만 빠진 기록이라 문서를 통째로 거절한다.
            if (resources->failure().empty() == false)
            {
                error = resources->failure();
                return {};
            }
            ui_image image { image_access::picture_image(std::move(picture), size.width, size.height) };
            if (image.valid() == false)
                error = make_error(image_decode_error_kind::internal_error, u8"Failed to record the SVG.");
            return image;
        }
    }

    ui_image load_svg_file(const std::u8string_view path, image_decode_error& error)
    {
        return load_svg_file(path, image_decode_options {}, error);
    }

    ui_image load_svg_file(const std::u8string_view path, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { read_image_file(path, options, error) };
        if (data == nullptr)
            return {};
        return decode_svg(std::move(data), options, error);
    }

    ui_image decode_svg_bytes(const std::span<const std::uint8_t> bytes, image_decode_error& error)
    {
        return decode_svg_bytes(bytes, image_decode_options {}, error);
    }

    ui_image decode_svg_bytes(const std::span<const std::uint8_t> bytes, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { borrow_image_bytes(bytes, options, error) };
        if (data == nullptr)
            return {};
        return decode_svg(std::move(data), options, error);
    }
}
