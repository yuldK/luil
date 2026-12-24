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
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"
#include "modules/skottie/include/Skottie.h"
#include "modules/skshaper/include/SkShaper_factory.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

// Lottie를 켠 구성이다 (`LUIL_ENABLE_LOTTIE`). 이 파일이 Skottie를 끌어온다 — 그리기도 이 파일의
// `lottie_backing` 구현을 거치므로, 앱이 Lottie 진입점을 부르지 않으면 Skottie는 실행 파일에
// 들어오지 않는다 (docs/vector-image-design.md).
namespace luil {
    namespace {
        using image_input::borrow_image_bytes;
        using image_input::cancelled_error;
        using image_input::decode_cancelled;
        using image_input::document_element_limit;
        using image_input::make_error;
        using image_input::read_image_file;

        // 한 변의 상한이다 (svg_decode.cpp와 같은 값, 같은 이유).
        constexpr float maximum_lottie_extent { 1'000'000.0f };

        // Skottie 장면 하나다.
        //
        // 장면은 시각으로 옮길 때마다 바뀐다(`seekFrameTime`). 그래서 옮기고 그리는 두 걸음을
        // 자물쇠 하나로 묶는다 — 같은 값을 두 창이 서로 다른 시각으로 함께 그릴 수 있고,
        // 그 사이에 다른 시각이 끼면 엉뚱한 장면이 그려진다.
        class skottie_scene final : public lottie_backing
        {
        public:
            explicit skottie_scene(sk_sp<skottie::Animation> animation)
                : animation_ { std::move(animation) }
            {
            }

            void draw(SkCanvas& canvas, const double seconds, const SkRect& bounds) const override
            {
                const std::scoped_lock lock { mutex_ };
                animation_->seekFrameTime(seconds);
                animation_->render(&canvas, &bounds);
            }

        private:
            sk_sp<skottie::Animation> animation_ {};
            mutable std::mutex mutex_ {};
        };

        [[nodiscard]] bool usable_extent(const float extent) noexcept
        {
            return std::isfinite(extent) && extent > 0.0f && extent <= maximum_lottie_extent;
        }

        // 장면을 짓기 전에 문서에서 재는 상한이다.
        //
        // Skottie는 그룹과 precomp를 재귀로 짓고 그린다. 깊게 겹친 문서는 작은 파일로도 stack을 넘치게
        // 하고 — 잡을 수 있는 실패가 아니다 —, 서로를 두 번씩 부르는 precomp는 짓는 시간이 단마다 두
        // 배가 된다. 깊이는 JSON의 `{`·`[`가 겹친 수이고 `refId`를 따라간 것까지 잇는다. 객체 수도
        // `refId`를 펼쳐 세고, 그 상한은 앱이 바꾼다(`max_document_elements`). 깊이는 stack을 지키는 값이라
        // 고정이다.
        //  - 깊이 상한은 stack 512 KB인 thread에서 짓고 그려도 여유가 남는 값이다.
        //  - 나란히 적힌 것 가운데 Skottie가 재귀로 잇는 것도 깊이로 센다. 도형을 바꾸는 항목(trim path
        //    따위)과 레이어의 효과는 앞의 것을 하나씩 감싸고, `parent`는 부모의 변환을 따라간다.
        constexpr std::size_t maximum_lottie_depth { 256 };
        // 효과 하나를 몇 단으로 세는가. 그리는 도중에 그 레이어를 안에서 다시 그리는 효과가 있다.
        constexpr std::size_t lottie_effect_depth { 8 };
        // 훑는 동안 접었는지를 묻는 간격이다.
        constexpr std::size_t lottie_scan_cancel_bytes { 1u << 20 };

        // 뿌리 또는 `assets`의 원소 하나다. precomp는 그 원소를 `refId`로 부른다.
        struct lottie_unit
        {
            std::uint64_t objects { 0 };
            std::size_t depth { 0 };
            // (부른 자리의 깊이, `refId` 이름의 번호)
            std::vector<std::pair<std::size_t, std::size_t>> references {};
        };

        struct lottie_structure
        {
            // 객체 수의 상한이다. `refId`를 적은 수도 이 값으로 막는다.
            std::uint64_t object_limit { 0 };
            std::vector<lottie_unit> units { lottie_unit {} };
            // 이름마다의 번호와, 그 이름을 `id`로 쓴 asset들이다. 같은 이름을 여럿이 쓰면 Skottie가
            // 어느 것을 부를지 따지지 않고 모두를 잰다.
            std::unordered_map<std::string, std::size_t> names {};
            std::vector<std::vector<std::size_t>> definitions {};
        };

        // 이름의 번호다. 처음 보는 이름이면 새로 낸다.
        [[nodiscard]] std::size_t name_index(lottie_structure& structure, std::string name)
        {
            const auto [found, added] { structure.names.try_emplace(std::move(name), structure.definitions.size()) };
            if (added)
                structure.definitions.emplace_back();
            return found->second;
        }

        [[nodiscard]] int hex_value(const char character) noexcept
        {
            if (character >= '0' && character <= '9')
                return character - '0';
            if (character >= 'a' && character <= 'f')
                return character - 'a' + 10;
            return character >= 'A' && character <= 'F' ? character - 'A' + 10 : -1;
        }

        // 여는 따옴표 다음부터 JSON 글 하나를 읽고 `position`을 닫는 따옴표 뒤에 둔다. `\u`를 푸는 것은
        // 이름을 escape로 적어 검사를 비켜 가지 못하게 하려는 것이다.
        [[nodiscard]] std::string read_json_string(const std::string_view text, std::size_t& position)
        {
            std::string value {};
            while (position < text.size())
            {
                const char character { text[position++] };
                if (character == '"')
                    break;
                if (character != '\\' || position >= text.size())
                {
                    value.push_back(character);
                    continue;
                }
                const char escaped { text[position++] };
                if (escaped != 'u' || position + 4 > text.size())
                {
                    value.push_back(escaped);
                    continue;
                }
                unsigned int code { 0 };
                for (int digit = 0; digit < 4; ++digit)
                {
                    const int nibble { hex_value(text[position++]) };
                    code = code * 16 + static_cast<unsigned int>(nibble < 0 ? 0 : nibble);
                }
                if (code < 0x80)
                {
                    value.push_back(static_cast<char>(code));
                }
                else if (code < 0x800)
                {
                    value.push_back(static_cast<char>(0xC0 | (code >> 6)));
                    value.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
                else
                {
                    value.push_back(static_cast<char>(0xE0 | (code >> 12)));
                    value.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    value.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
            }
            return value;
        }

        // `layers` 배열의 레이어 하나가 적은 `ind`와 `parent`다.
        struct lottie_layer_link
        {
            std::optional<int> index {};
            std::optional<int> parent {};
        };

        // 부모를 가장 멀리 따라간 수다. `tangled`면 어느 레이어를 가리키는지 알 수 없는 배열이라, 부모를
        // 적은 레이어를 모두 이은 것으로 본다. 순환도 같다 — Skottie는 돌던 자리에서 끊는다.
        [[nodiscard]] std::size_t longest_parent_chain(const std::span<const lottie_layer_link> layers, bool tangled)
        {
            std::unordered_map<int, int> parents {};
            std::size_t count { 0 };
            for (const lottie_layer_link& layer : layers)
            {
                if (layer.parent.has_value() == false)
                    continue;
                ++count;
                if (layer.index.has_value() == false)
                    continue;
                const auto [found, added] { parents.try_emplace(*layer.index, *layer.parent) };
                tangled = tangled || (added == false && found->second != *layer.parent);
            }
            if (tangled)
                return count;

            // 잰 번호의 값이다. 0은 지금 따라가는 길에 있다는 뜻이다.
            std::unordered_map<int, std::size_t> measured {};
            std::vector<int> path {};
            std::size_t longest { 0 };
            for (const lottie_layer_link& layer : layers)
            {
                if (layer.parent.has_value() == false)
                    continue;
                path.clear();
                std::size_t length { 0 };
                for (auto next { parents.find(*layer.parent) }; next != parents.end(); next = parents.find(next->second))
                {
                    const auto [known, added] { measured.try_emplace(next->first, std::size_t { 0 }) };
                    if (added == false)
                    {
                        if (known->second == 0)
                            return count;
                        length = known->second;
                        break;
                    }
                    path.push_back(next->first);
                }
                for (; path.empty() == false; path.pop_back())
                    measured[path.back()] = ++length;
                longest = std::max(longest, length + 1);
            }
            return longest;
        }

        // `position`부터의 JSON 값이 정수면 그 값이다. Skottie는 값 하나를 배열로 싼 것도 읽는다.
        [[nodiscard]] std::optional<int> read_json_integer(const std::string_view text, std::size_t position) noexcept
        {
            const auto space = [](const char character) { return character == ' ' || character == '\t' || character == '\r' || character == '\n'; };
            while (position < text.size() && (space(text[position]) || text[position] == '['))
                ++position;
            int value { 0 };
            const char* const end { text.data() + text.size() };
            const std::from_chars_result parsed { std::from_chars(text.data() + position, end, value) };
            if (parsed.ec != std::errc {} || (parsed.ptr != end && space(*parsed.ptr) == false && *parsed.ptr != ',' && *parsed.ptr != '}' && *parsed.ptr != ']'))
                return std::nullopt;
            return value;
        }

        // 앞의 도형을 감싸는 항목인가 (merge, trim, 모서리 둥글리기, offset, pucker, repeater, zigzag).
        [[nodiscard]] bool shape_modifier(const std::string_view type) noexcept
        {
            return type == "mm" || type == "tm" || type == "rd" || type == "op" || type == "pb" || type == "rp" || type == "zz";
        }

        // 표현식이 읽는 조절 값이라 그리는 것이 없는 효과의 이름인가.
        [[nodiscard]] bool effect_control(const std::string_view name) noexcept
        {
            return name.ends_with(" Control") || name.starts_with("Pseudo/");
        }

        // JSON을 재귀 없이 훑어 깊이, 객체 수, `refId`를 모은다. 문법은 Skottie가 본다. 겹친 깊이나 객체
        // 수가 여기서 이미 넘거나 앱이 접었으면 거짓이다.
        [[nodiscard]] bool scan_lottie(const std::string_view text, const image_decode_options& options, lottie_structure& structure)
        {
            enum class json_role
            {
                other,
                layers,
                layer,
                effects,
                effect,
                styles,
                style,
                shapes,
                shape,
            };
            struct json_frame
            {
                bool object { false };
                bool expects_key { false };
                json_role role { json_role::other };
                std::string key {};
                // 이 안의 것을 모두 감싸는 단수와, 이 안에서 가장 깊은 곳까지의 단수다.
                std::size_t wraps { 0 };
                std::size_t below { 0 };
                // 연 때까지 모은 `refId`와 레이어의 수다.
                std::size_t first_reference { 0 };
                std::size_t first_layer { 0 };
                // `layer`의 번호와 부모, 그리고 그 둘을 정수 하나로 읽지 못했는가. 배열까지 올라간다.
                lottie_layer_link link {};
                bool tangled { false };
                // `effect`가 그리는 것이 없는 조절 값인가 (형이 5이고 이름이 조절 값의 것).
                bool control_type { false };
                bool control_name { false };
                bool drawn_effect { false };
            };

            std::vector<json_frame> stack {};
            std::vector<lottie_layer_link> layers {};
            std::size_t current { 0 };
            const auto role_of = [&stack](const bool object) {
                if (stack.empty())
                    return json_role::other;
                const json_frame& parent { stack.back() };
                if (object)
                {
                    switch (parent.role)
                    {
                    case json_role::layers:
                        return json_role::layer;
                    case json_role::effects:
                        return json_role::effect;
                    case json_role::styles:
                        return json_role::style;
                    case json_role::shapes:
                        return json_role::shape;
                    default:
                        return json_role::other;
                    }
                }
                if (parent.object == false)
                    return json_role::other;
                if (parent.key == "layers")
                    return json_role::layers;
                if (parent.key == "shapes" || parent.key == "it")
                    return json_role::shapes;
                if (parent.role == json_role::layer && parent.key == "ef")
                    return json_role::effects;
                return parent.role == json_role::layer && parent.key == "sy" ? json_role::styles : json_role::other;
            };
            // 맨 위의 객체나 배열을 닫고 그 깊이를 바깥에 넘긴다. asset의 깊이는 그 단위의 것이다.
            const auto close = [&stack, &layers, &structure, &current] {
                json_frame frame { std::move(stack.back()) };
                stack.pop_back();
                lottie_unit& unit { structure.units[current] };
                if (frame.role == json_role::layer)
                {
                    layers.push_back(frame.link);
                    stack.back().tangled = stack.back().tangled || frame.tangled;
                }
                else if (frame.role == json_role::layers)
                {
                    // 변환은 레이어를 짓는 자리에서 따라가므로 레이어 한 단 아래에 선다.
                    if (const std::size_t chain { longest_parent_chain(std::span { layers }.subspan(frame.first_layer), frame.tangled) }; chain > 0)
                        frame.below = std::max(frame.below, 1 + chain);
                    layers.resize(frame.first_layer);
                }
                else if (frame.role == json_role::effect && (frame.drawn_effect || frame.control_type == false || frame.control_name == false))
                {
                    stack[stack.size() - 2].wraps += lottie_effect_depth;
                }
                else if (frame.role == json_role::style)
                {
                    ++stack[stack.size() - 2].wraps;
                }
                // 감싸는 것은 이 안에서 부른 precomp도 감싼다.
                if (frame.wraps > 0)
                    for (std::size_t index { frame.first_reference }; index < unit.references.size(); ++index)
                        unit.references[index].first += frame.wraps;
                const std::size_t depth { 1 + frame.wraps + frame.below };
                if (stack.empty() || (current != 0 && stack.size() == 2))
                    unit.depth = std::max(unit.depth, depth);
                else
                    stack.back().below = std::max(stack.back().below, depth);
            };
            std::uint64_t objects { 0 };
            // 한 객체에 `refId`를 거듭 적으면 객체 수보다 많아진다. 따로 센다.
            std::uint64_t references { 0 };
            std::size_t next_cancel_check { lottie_scan_cancel_bytes };
            for (std::size_t position { 0 }; position < text.size();)
            {
                if (position >= next_cancel_check)
                {
                    if (decode_cancelled(options))
                        return false;
                    next_cancel_check += lottie_scan_cancel_bytes;
                }
                // asset 안의 깊이는 `assets` 배열과 뿌리를 뺀 값이다.
                const std::size_t base { current == 0 ? std::size_t { 0 } : std::size_t { 2 } };
                const char character { text[position++] };
                if (character == '"')
                {
                    std::string value { read_json_string(text, position) };
                    if (stack.empty() || stack.back().object == false)
                        continue;
                    if (stack.back().role == json_role::shape && stack.back().expects_key == false && stack.back().key == "ty" && shape_modifier(value))
                        ++stack[stack.size() - 2].wraps;
                    if (stack.back().role == json_role::effect && stack.back().expects_key == false && stack.back().key == "mn")
                        (effect_control(value) ? stack.back().control_name : stack.back().drawn_effect) = true;
                    if (stack.back().expects_key)
                        stack.back().key = std::move(value);
                    else if (stack.back().key == "refId" && ++references > structure.object_limit)
                        return false;
                    else if (stack.back().key == "refId")
                        structure.units[current].references.emplace_back(stack.size() - base, name_index(structure, std::move(value)));
                    else if (stack.back().key == "id" && current != 0 && stack.size() == 3)
                        structure.definitions[name_index(structure, std::move(value))].push_back(current);
                }
                else if (character == '{' || character == '[')
                {
                    const bool object { character == '{' };
                    if (object && current == 0 && stack.size() == 2 && stack[0].key == "assets" && stack[1].object == false)
                    {
                        current = structure.units.size();
                        structure.units.emplace_back();
                    }
                    stack.push_back({ .object = object, .expects_key = object, .role = role_of(object), .first_reference = structure.units[current].references.size(), .first_layer = layers.size() });
                    if (object)
                    {
                        ++structure.units[current].objects;
                        ++objects;
                    }
                    if (stack.size() > maximum_lottie_depth || objects > structure.object_limit)
                        return false;
                }
                else if (character == '}' || character == ']')
                {
                    if (stack.empty() == false)
                        close();
                    if (stack.size() == 2)
                        current = 0;
                }
                else if ((character == ':' || character == ',') && stack.empty() == false && stack.back().object)
                {
                    json_frame& frame { stack.back() };
                    frame.expects_key = character == ',';
                    if (character == ':' && frame.role == json_role::layer && (frame.key == "ind" || frame.key == "parent"))
                    {
                        std::optional<int>& number { frame.key == "ind" ? frame.link.index : frame.link.parent };
                        const std::optional<int> value { read_json_integer(text, position) };
                        // 읽지 못했거나 거듭 적은 부모도 부모를 적은 레이어로 센다.
                        frame.tangled = frame.tangled || number.has_value() || value.has_value() == false;
                        number = value.value_or(0);
                    }
                    else if (character == ':' && frame.role == json_role::effect && frame.key == "ty")
                    {
                        (read_json_integer(text, position) == 5 ? frame.control_type : frame.drawn_effect) = true;
                    }
                }
            }
            while (stack.empty() == false)
                close();
            return true;
        }

        // `refId`를 펼친 객체 수와 깊이가 상한 안인가. 자기를 다시 부르는 precomp는 거짓이다.
        [[nodiscard]] bool expansion_within_limits(const lottie_structure& structure)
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
                std::uint64_t objects { 0 };
                std::size_t depth { 0 };
            };

            // 번호가 단위 수 아래면 단위이고 그 위는 이름이다. 이름은 그 이름을 쓴 asset 가운데 가장 큰 값이다.
            const std::size_t unit_count { structure.units.size() };
            std::vector<measure> measured(unit_count + structure.definitions.size());
            std::vector<std::size_t> pending { 0 };
            const auto for_each_target = [&structure, unit_count](const std::size_t index, const auto& visit_target) {
                if (index >= unit_count)
                {
                    for (const std::size_t definition : structure.definitions[index - unit_count])
                        visit_target(definition, std::size_t { 0 });
                    return;
                }
                for (const auto& [site, name] : structure.units[index].references)
                    visit_target(unit_count + name, site);
            };

            while (pending.empty() == false)
            {
                const std::size_t index { pending.back() };
                measure& own { measured[index] };
                if (own.state == visit::none)
                {
                    // 부르는 것을 먼저 잰다. 열려 있는 것을 다시 만나면 순환이다.
                    own.state = visit::open;
                    bool cycle { false };
                    for_each_target(index, [&measured, &pending, &cycle](const std::size_t target, const std::size_t) {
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

                if (index >= unit_count)
                {
                    for_each_target(index, [&measured, &own](const std::size_t target, const std::size_t) {
                        own.objects = std::max(own.objects, measured[target].objects);
                        own.depth = std::max(own.depth, measured[target].depth);
                    });
                    continue;
                }
                own.objects = structure.units[index].objects;
                own.depth = structure.units[index].depth;
                for_each_target(index, [&measured, &own, limit = structure.object_limit](const std::size_t target, const std::size_t site) {
                    own.objects = std::min(own.objects + measured[target].objects, limit + 1);
                    own.depth = std::max(own.depth, site + measured[target].depth);
                });
                if (own.objects > structure.object_limit || own.depth > maximum_lottie_depth)
                    return false;
            }
            return true;
        }

        // 읽은 바이트를 Lottie 장면으로 세운다.
        //  - 밖의 자원은 열지 않는다. 이미지 레이어의 파일·네트워크 경로는 `data:` URI만 풀고,
        //    그것도 지금 미리 푼다 (svg_decode.cpp와 같은 규칙이다).
        //  - 글자 레이어는 시스템 글꼴로 그리고, 모양 잡기는 텍스트 기능을 켠 구성만
        //    HarfBuzz다 (`text_shaping.h`).
        [[nodiscard]] ui_lottie decode_lottie(const sk_sp<SkData>& data, const image_decode_options& options, image_decode_error& error)
        {
            register_optional_image_decoders();
            const std::string_view text { static_cast<const char*>(data->data()), data->size() };
            lottie_structure structure { .object_limit = document_element_limit(options) };
            const bool within { scan_lottie(text, options, structure) && expansion_within_limits(structure) };
            // 장면을 짓기 **전에** 묻는다. 짓는 것이 이 함수에서 가장 긴 걸음이다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            if (within == false)
            {
                error = make_error(image_decode_error_kind::unsupported_format, u8"The Lottie animation nests or repeats its content beyond the decode limit.");
                return {};
            }

            const sk_sp<SkFontMgr> fonts { platform_font_source().make_uncached_manager() };
            const sk_sp<image_input::embedded_image_provider> resources { sk_make_sp<image_input::embedded_image_provider>(fonts, options, true) };
            skottie::Animation::Builder builder {};
            builder.setFontManager(fonts);
            builder.setResourceProvider(resources);
            if (sk_sp<SkShapers::Factory> shaping { text_shaping_factory() }; shaping != nullptr)
                builder.setTextShapingFactory(std::move(shaping));

            sk_sp<skottie::Animation> animation { builder.make(text.data(), text.size()) };
            // 내장 그림을 거절했거나 그 앞에서 접었으면 문서를 통째로 거절한다. Skottie는 그 그림만 뺀
            // 장면을 만들어 준다.
            if (resources->failure().empty() == false)
            {
                error = resources->failure();
                return {};
            }
            if (animation == nullptr)
            {
                error = make_error(image_decode_error_kind::unsupported_format, u8"The data is not a Lottie animation.");
                return {};
            }
            // JSON을 풀고 장면을 다 지은 자리다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }

            const SkSize intrinsic { animation->size() };
            if (usable_extent(intrinsic.width()) == false || usable_extent(intrinsic.height()) == false)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The Lottie animation has no usable size.");
                return {};
            }
            const double seconds { animation->duration() };
            const double frame_rate { animation->fps() };
            const double maximum_seconds { std::chrono::duration<double> { std::chrono::nanoseconds::max() }.count() };
            if (std::isfinite(seconds) == false || seconds <= 0.0 || seconds >= maximum_seconds || std::isfinite(frame_rate) == false || frame_rate <= 0.0)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The Lottie animation has no frames.");
                return {};
            }

            // 상한(`max_width`·`max_height`)은 그림 자신의 크기를 정한다 (svg_decode.cpp와 같다).
            // 장면은 그릴 때 그 크기로 늘이거나 줄여 그린다.
            const int width { static_cast<int>(std::lround(intrinsic.width())) };
            const int height { static_cast<int>(std::lround(intrinsic.height())) };
            const image_pixel_size size { decoded_image_size(width > 0 ? width : 1, height > 0 ? height : 1, options) };
            const std::chrono::nanoseconds duration { std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double> { seconds }) };

            ui_lottie result { image_access::lottie(std::make_shared<const skottie_scene>(std::move(animation)), size.width, size.height, duration, frame_rate) };
            if (result.valid() == false)
                error = make_error(image_decode_error_kind::internal_error, u8"Failed to build the Lottie animation.");
            return result;
        }
    }

    ui_lottie load_lottie_file(const std::u8string_view path, image_decode_error& error)
    {
        return load_lottie_file(path, image_decode_options {}, error);
    }

    ui_lottie load_lottie_file(const std::u8string_view path, const image_decode_options& options, image_decode_error& error)
    {
        const sk_sp<SkData> data { read_image_file(path, options, error) };
        if (data == nullptr)
            return {};
        return decode_lottie(data, options, error);
    }

    ui_lottie decode_lottie_bytes(const std::span<const std::uint8_t> bytes, image_decode_error& error)
    {
        return decode_lottie_bytes(bytes, image_decode_options {}, error);
    }

    ui_lottie decode_lottie_bytes(const std::span<const std::uint8_t> bytes, const image_decode_options& options, image_decode_error& error)
    {
        const sk_sp<SkData> data { borrow_image_bytes(bytes, options, error) };
        if (data == nullptr)
            return {};
        return decode_lottie(data, options, error);
    }
}
