#include "luil/ui/image_decode.h"

#include "host/font_registry.h"
#include "ui/embedded_images.h"
#include "ui/image_backing.h"
#include "ui/image_codecs.h"
#include "ui/image_source.h"
#include "ui/text_shaping.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"
#include "modules/skshaper/include/SkShaper_factory.h"
#include "modules/svg/include/SkSVGDOM.h"
#include "modules/svg/include/SkSVGRenderContext.h"
#include "modules/svg/include/SkSVGSVG.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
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
        // 적기라 정상 문서는 하나도 쓰지 않는다.
        constexpr int maximum_style_nesting { 16 };
        // 훑는 동안 접었는지를 묻는 간격이다 (요소 수).
        constexpr std::size_t svg_scan_cancel_elements { 4096 };
        constexpr std::uint32_t no_svg_index { 0xFFFFFFFFu };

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
            text,
            filter,
            // 입력이 하나인 primitive, 그 가운데 색 표를 쓰는 것, 둘인 primitive다.
            primitive,
            transfer,
            primitive_of_two,
            merge,
            merge_node,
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
        };

        struct svg_structure
        {
            // 요소 수의 상한이다. 참조를 적은 수도 이 값으로 막는다.
            std::uint64_t element_limit { 0 };
            std::vector<svg_element> elements {};
            std::vector<svg_reference> references {};
            // 이름마다의 번호와, 그 이름을 `id`로 쓴 요소들이다. 같은 이름을 여러 요소가 쓰면 Skia가
            // 어느 것을 부를지 따지지 않고 모두를 잰다 — 모듈이 세우지 않는 요소의 `id`는 부르지 않는다.
            std::unordered_map<std::string, std::uint32_t> names {};
            std::vector<std::vector<std::uint32_t>> definitions {};
            // `style` 안에 `style`을 상한보다 많이 겹쳐 적었는가 (`maximum_style_nesting`).
            bool nested_style { false };
        };

        [[nodiscard]] bool xml_space(const char character) noexcept
        {
            return character == ' ' || character == '\t' || character == '\r' || character == '\n';
        }

        // 이름의 번호다. 처음 보는 이름이면 새로 낸다. 빈칸은 버려, 빈칸만 다르게 적은 이름은 같은 것으로 본다.
        [[nodiscard]] std::uint32_t name_index(svg_structure& structure, const std::string_view id)
        {
            std::string key {};
            for (const char character : id)
                if (xml_space(character) == false)
                    key.push_back(character);
            if (key.empty())
                return no_svg_index;
            const auto [found, added] { structure.names.try_emplace(std::move(key), static_cast<std::uint32_t>(structure.definitions.size())) };
            if (added)
                structure.definitions.emplace_back();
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

        [[nodiscard]] svg_element_kind element_kind(const std::string_view name) noexcept
        {
            if (name == "pattern")
                return svg_element_kind::pattern;
            if (name == "clipPath" || name == "mask")
                return svg_element_kind::clip;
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
            return name.starts_with("fe") ? svg_element_kind::primitive : svg_element_kind::other;
        }

        [[nodiscard]] std::uint32_t depth_cost(const svg_element_kind kind) noexcept
        {
            if (kind == svg_element_kind::pattern)
                return svg_pattern_depth;
            if (kind == svg_element_kind::clip)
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
            for (std::size_t index { 0 }; index + 1 < bytes.size(); index += 2)
            {
                const std::uint32_t high { static_cast<std::uint8_t>(bytes[big ? index : index + 1]) };
                const std::uint32_t low { static_cast<std::uint8_t>(bytes[big ? index + 1 : index]) };
                const std::uint32_t unit { (high << 8) | low };
                if (unit != 0xFEFF)
                    append_utf8(output, unit);
            }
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
                // `;`는 가까운 데서만 찾는다. `&`만 이어지는 값에서 훑는 시간이 길이의 제곱이 되지 않게 한다.
                const std::size_t length { value[position] == '&' ? value.substr(position, 13).find(';') : std::string_view::npos };
                if (length == std::string_view::npos)
                {
                    output.push_back(value[position]);
                    continue;
                }
                const std::size_t end { position + length };
                const std::string_view name { value.substr(position + 1, length - 1) };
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

        void add_reference(svg_structure& structure, const std::uint32_t element, const std::string_view id, const svg_reference_kind kind)
        {
            // 상한을 하나 넘긴 데서 멈춘다. 그만큼 참조를 적은 문서는 훑는 쪽이 거절한다.
            if (structure.references.size() > structure.element_limit)
                return;
            const std::uint32_t name { name_index(structure, id) };
            if (name == no_svg_index && kind < svg_reference_kind::input)
                return;
            structure.references.push_back({ name, kind, structure.elements[element].first_reference });
            structure.elements[element].first_reference = static_cast<std::uint32_t>(structure.references.size() - 1);
        }

        // 값 안의 `url(#id)`를 모두 참조로 더한다. 읽은 이름은 다시 훑지 않는다 — 닫지 않은 `url(`이
        // 이어지는 값에서 훑는 시간이 길이의 제곱이 되지 않게 한다.
        void add_url_references(svg_structure& structure, const std::uint32_t element, const std::string_view value, const svg_reference_kind kind)
        {
            std::size_t position { value.find("url(") };
            while (position != std::string_view::npos)
            {
                std::size_t next { position + 4 };
                while (next < value.size() && (xml_space(value[next]) || value[next] == '"' || value[next] == '\''))
                    ++next;
                if (next < value.size() && value[next] == '#')
                {
                    const std::size_t start { ++next };
                    while (next < value.size() && value[next] != ')' && value[next] != '"' && value[next] != '\'')
                        ++next;
                    add_reference(structure, element, value.substr(start, next - start), kind);
                }
                position = value.find("url(", next);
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
        // 넘긴다. 너무 많이 겹쳤으면 거짓이다.
        [[nodiscard]] bool visit_style(std::string_view style, const auto& visit)
        {
            while (style.empty() == false)
            {
                const std::size_t semicolon { style.find(';') };
                std::string_view declaration { style.substr(0, semicolon) };
                for (int nesting { 0 };; ++nesting)
                {
                    const std::size_t colon { declaration.find(':') };
                    if (colon == std::string_view::npos)
                        break;
                    const std::string_view name { trimmed(declaration.substr(0, colon)) };
                    declaration.remove_prefix(colon + 1);
                    if (name != "style")
                    {
                        visit(name, trimmed(declaration));
                        break;
                    }
                    if (nesting >= maximum_style_nesting)
                        return false;
                }
                style = semicolon == std::string_view::npos ? std::string_view {} : style.substr(semicolon + 1);
            }
            return true;
        }

        // 속성 하나나 `style`의 선언 하나에서 참조를 모은다. 모듈은 `style`의 선언을 이름이 같은 속성과 똑같이 읽어,
        // CSS에 없는 `in`이나 `result`도 거기에 적을 수 있다.
        void add_property(svg_structure& structure, const std::uint32_t element, const std::string_view element_name, const std::string_view name, const std::string_view value)
        {
            if (local_name(name) == "href")
            {
                // 다른 요소의 `href`(`<a>` 따위)는 그리면서 따라가지 않는다.
                const std::string_view target { trimmed(value) };
                if (target.starts_with('#') == false)
                    return;
                if (element_name == "use")
                    add_reference(structure, element, target.substr(1), svg_reference_kind::content);
                else if (element_name == "linearGradient" || element_name == "radialGradient" || element_name == "pattern" || element_name == "filter" || element_name == "textPath")
                    add_reference(structure, element, target.substr(1), svg_reference_kind::content);
            }
            else if (structure.elements[element].kind >= svg_element_kind::primitive && (name == "in" || name == "in2" || name == "result"))
            {
                const svg_reference_kind kind { name == "in2" ? svg_reference_kind::second_input : svg_reference_kind::input };
                if (name == "result")
                    structure.elements[element].result = name_index(structure, value);
                else if (value == "SourceGraphic" || value == "SourceAlpha")
                    add_reference(structure, element, {}, kind);
                else if (trimmed(value).empty() == false)
                    add_reference(structure, element, value, kind);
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
                const bool shallow {
                    visit_style(value, [&](const std::string_view property, const std::string_view declared) {
                        add_property(structure, element, element_name, property, declared);
                    }),
                };
                structure.nested_style = structure.nested_style || shallow == false;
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

        // `<!DOCTYPE …>`을 내부 subset까지 건너뛴다. 따옴표와 주석 안의 `]`·`>`는 표식이 아니다.
        [[nodiscard]] std::size_t skip_declaration(const std::string_view text, std::size_t position) noexcept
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

        // XML을 재귀 없이 훑어 요소 tree와 참조를 모은다. 문법은 Skia의 해석기가 본다. 겹친 깊이나 요소
        // 수가 여기서 이미 넘거나 앱이 접었으면 거짓이다.
        [[nodiscard]] bool scan_svg(const std::string_view text, const image_decode_options& options, svg_structure& structure)
        {
            struct open_element
            {
                std::uint32_t index { 0 };
                std::uint32_t last_child { no_svg_index };
            };

            std::vector<open_element> open {};
            std::size_t position { text.find('<') };
            for (; position != std::string_view::npos; position = text.find('<', position))
            {
                const std::string_view rest { text.substr(position) };
                if (rest.starts_with("<!--"))
                {
                    position = skip_past(text, position + 4, "-->");
                }
                else if (rest.starts_with("<![CDATA["))
                {
                    position = skip_past(text, position + 9, "]]>");
                }
                else if (rest.starts_with("<?"))
                {
                    position = skip_past(text, position + 2, "?>");
                }
                else if (rest.starts_with("<!"))
                {
                    position = skip_declaration(text, position + 2);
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
                    const auto read_name = [&text, &end] {
                        const std::size_t start { end };
                        while (end < text.size() && xml_space(text[end]) == false && text[end] != '/' && text[end] != '>' && text[end] != '=')
                            ++end;
                        return text.substr(start, end - start);
                    };
                    const auto skip_spaces = [&text, &end] {
                        while (end < text.size() && xml_space(text[end]))
                            ++end;
                    };

                    const std::string_view element_name { local_name(read_name()) };
                    const std::uint32_t index { static_cast<std::uint32_t>(structure.elements.size()) };
                    structure.elements.push_back({ .kind = element_kind(element_name) });
                    if (open.empty() == false)
                    {
                        open_element& parent { open.back() };
                        if (parent.last_child == no_svg_index)
                            structure.elements[parent.index].first_child = index;
                        else
                            structure.elements[parent.last_child].next_sibling = index;
                        parent.last_child = index;
                    }

                    bool has_content { true };
                    while (end < text.size())
                    {
                        skip_spaces();
                        if (end >= text.size() || text[end] == '>')
                            break;
                        if (text[end] == '/' || text[end] == '=')
                        {
                            has_content = text[end] != '/';
                            ++end;
                            continue;
                        }
                        has_content = true;
                        const std::string_view name { read_name() };
                        skip_spaces();
                        if (end >= text.size() || text[end] != '=')
                            continue;
                        ++end;
                        skip_spaces();
                        if (end >= text.size() || (text[end] != '"' && text[end] != '\''))
                            continue;
                        const std::size_t close { text.find(text[end], end + 1) };
                        if (close == std::string_view::npos)
                        {
                            end = text.size();
                            break;
                        }
                        add_attribute(structure, index, element_name, name, text.substr(end + 1, close - end - 1));
                        end = close + 1;
                    }
                    if (structure.references.size() > structure.element_limit || structure.nested_style)
                        return false;
                    if (has_content)
                        open.push_back({ index, no_svg_index });
                    position = end;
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
        };

        // filter의 primitive를 따라가 가장 큰 값을 잰다.
        //
        // 요소는 나란히 적히지만 입력을 적지 않은 primitive는 바로 앞의 결과를 받으므로, 겹치지 않은 문서도
        // 이어진 만큼 재귀한다. 그림자를 여럿 더한 filter처럼 갈래가 나란한 것은 가장 긴 갈래만 센다.
        //  - 이름을 모르는 입력은 바로 앞의 결과를 받는 것으로 본다. 같은 이름을 거듭 쓰면 큰 쪽이다.
        //  - 색 표는 어느 primitive를 지나도 남는 것으로 본다. 새로 그려 비우는 primitive도 값에 따라(흐림의
        //    크기가 0일 때 따위) 입력을 그대로 넘긴다.
        [[nodiscard]] svg_filter_cost measure_filter(const svg_structure& structure, const svg_element& filter)
        {
            const auto widen = [](svg_filter_cost& cost, const svg_filter_cost& other) {
                cost.depth = std::max(cost.depth, other.depth);
                cost.textures = std::max(cost.textures, other.textures);
            };
            std::unordered_map<std::uint32_t, svg_filter_cost> results {};
            svg_filter_cost previous {};
            svg_filter_cost largest {};
            for (std::uint32_t child { filter.first_child }; child != no_svg_index; child = structure.elements[child].next_sibling)
            {
                const svg_element& primitive { structure.elements[child] };
                svg_filter_cost before {};
                // 두 입력을 받는 primitive는 둘을 그리기 하나에서 함께 읽는다.
                std::uint32_t read_together { 0 };
                const auto receive = [&](const svg_filter_cost& input) {
                    widen(before, input);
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
                widen(largest, previous);
                if (primitive.kind == svg_element_kind::primitive_of_two)
                    largest.textures = std::max(largest.textures, read_together);
                if (primitive.result != no_svg_index)
                    widen(results[primitive.result], previous);
            }
            return largest;
        }

        // 참조를 펼친 요소 수와 깊이가 상한 안인가. 자기를 다시 거치는 참조는 거짓이다.
        [[nodiscard]] bool expansion_within_limits(const svg_structure& structure)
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
                std::uint64_t elements { 1 };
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
                        elements = capped(elements + other.elements);
                        shapes = capped(shapes + other.shapes);
                    }
                    else if (other.pattern == false)
                    {
                        // gradient는 내용을 그리지 않아 이어지지 않는다.
                        paint_depth = std::max(paint_depth, other.depth);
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
                // pattern의 내용은 그것으로 칠하는 도형마다 다시 그려진다.
                for_each_target(index, [&](const std::uint32_t target, const svg_reference_kind kind) {
                    const measure& other { measured[target] };
                    if (kind == svg_reference_kind::content || other.pattern == false)
                        return;
                    const std::uint64_t times { capped(shapes * (1 + (kind == svg_reference_kind::fill ? stroke_shapes : fill_shapes))) };
                    elements = capped(elements + other.elements * times);
                });
                depth = std::max(depth + fill_depth + stroke_depth, paint_depth);
                const svg_element_kind own_kind { structure.elements[index].kind };
                if (own_kind == svg_element_kind::filter)
                {
                    const svg_filter_cost cost { measure_filter(structure, structure.elements[index]) };
                    if (cost.textures > maximum_filter_textures)
                        return false;
                    depth += cost.depth;
                }
                depth += depth_cost(own_kind);
                if (elements > structure.element_limit || depth > maximum_svg_depth)
                    return false;
                own.elements = elements;
                own.shapes = capped(capped(shapes * (1 + fill_shapes)) * (1 + stroke_shapes));
                own.depth = depth;
                own.pattern = own_kind == svg_element_kind::pattern;
            }
            return true;
        }

        [[nodiscard]] bool within_svg_limits(const std::string_view text, const image_decode_options& options)
        {
            const std::string converted { utf8_from_utf16(text) };
            svg_structure structure { .element_limit = document_element_limit(options) };
            return scan_svg(converted.empty() ? text : std::string_view { converted }, options, structure) && expansion_within_limits(structure);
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
                error = make_error(image_decode_error_kind::unsupported_format, u8"The SVG nests or repeats its elements beyond the decode limit.");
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
