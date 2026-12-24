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
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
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
        constexpr std::size_t maximum_lottie_depth { 256 };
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

        // JSON을 재귀 없이 훑어 깊이, 객체 수, `refId`를 모은다. 문법은 Skottie가 본다. 겹친 깊이나 객체
        // 수가 여기서 이미 넘거나 앱이 접었으면 거짓이다.
        [[nodiscard]] bool scan_lottie(const std::string_view text, const image_decode_options& options, lottie_structure& structure)
        {
            struct json_frame
            {
                bool object { false };
                bool expects_key { false };
                std::string key {};
            };

            std::vector<json_frame> stack {};
            std::size_t current { 0 };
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
                    stack.push_back({ object, object, {} });
                    if (object)
                    {
                        ++structure.units[current].objects;
                        ++objects;
                    }
                    if (stack.size() > maximum_lottie_depth || objects > structure.object_limit)
                        return false;
                    lottie_unit& unit { structure.units[current] };
                    unit.depth = std::max(unit.depth, stack.size() - (current == 0 ? 0 : 2));
                }
                else if (character == '}' || character == ']')
                {
                    if (stack.empty() == false)
                        stack.pop_back();
                    if (stack.size() == 2)
                        current = 0;
                }
                else if ((character == ':' || character == ',') && stack.empty() == false && stack.back().object)
                {
                    stack.back().expects_key = character == ',';
                }
            }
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
