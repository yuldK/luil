#include "luil/ui/image_decode.h"

#include "host/font_registry.h"
#include "ui/embedded_images.h"
#include "ui/image_backing.h"
#include "ui/image_codecs.h"
#include "ui/image_source.h"
#include "ui/lottie_backend.h"
#include "ui/text_shaping.h"
#include "ui/vector_work.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkScalar.h"
#include "include/core/SkSize.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/GrTypes.h"
#include "modules/skottie/include/Skottie.h"
#include "modules/skshaper/include/SkShaper_factory.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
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

        // canvas가 그리는 GPU 백엔드다.
        [[nodiscard]] lottie_backend backend_of(const SkCanvas& canvas)
        {
            const GrRecordingContext* const context { canvas.recordingContext() };
            if (context == nullptr)
                return lottie_backend::unknown;
            switch (context->backend())
            {
            case GrBackendApi::kDirect3D:
                return lottie_backend::direct3d;
            case GrBackendApi::kMetal:
                return lottie_backend::metal;
            case GrBackendApi::kVulkan:
                return lottie_backend::vulkan;
            default:
                return lottie_backend::unknown;
            }
        }

        // Skottie 장면 하나다.
        //
        // 장면은 시각으로 옮길 때마다 바뀐다(`seekFrameTime`). 그래서 옮기고 그리는 두 걸음을
        // 자물쇠 하나로 묶는다 — 같은 값을 두 창이 서로 다른 시각으로 함께 그릴 수 있고,
        // 그 사이에 다른 시각이 끼면 엉뚱한 장면이 그려진다.
        //  - 그리기 하나에 GPU 백엔드가 다루지 못할 만큼의 텍스처가 모일 수 있는 장면은 CPU 표면에 그려, 그 결과를
        //    그림 한 장으로 얹는다 (`draws_lottie_on_cpu`). 한도가 백엔드마다 달라 그릴 때 정한다.
        class skottie_scene final : public lottie_backing
        {
        public:
            skottie_scene(sk_sp<skottie::Animation> animation, const std::size_t tables, const bool crowded_shader)
                : animation_ { std::move(animation) }
                , tables_ { tables }
                , crowded_shader_ { crowded_shader }
            {
            }

            void draw(SkCanvas& canvas, const double seconds, const SkRect& bounds) const override
            {
                const std::scoped_lock lock { mutex_ };
                animation_->seekFrameTime(seconds);
                // 픽셀이 메모리에 있는 canvas면 이미 CPU로 그린다.
                SkPixmap pixels {};
                if (canvas.peekPixels(&pixels) == false && draws_lottie_on_cpu(backend_of(canvas), tables_, crowded_shader_))
                    draw_on_cpu(canvas, bounds);
                else
                    animation_->render(&canvas, &bounds);
            }

        private:
            // 화면에 보일 자리만큼의 표면에 같은 변환으로 그려, 화면의 픽셀에 맞춰 얹는다. 배율이 그대로라
            // 결과가 흐려지지 않는다. 표면을 얻지 못하면 그리지 않는다.
            void draw_on_cpu(SkCanvas& canvas, const SkRect& bounds) const
            {
                const SkM44 transform { canvas.getLocalToDevice() };
                SkIRect target { transform.asM33().mapRect(bounds).roundOut() };
                if (target.intersect(canvas.getDeviceClipBounds()) == false)
                    return;
                const sk_sp<SkSurface> surface { SkSurfaces::Raster(SkImageInfo::MakeN32Premul(target.width(), target.height(), canvas.imageInfo().refColorSpace())) };
                if (surface == nullptr)
                    return;
                SkCanvas& own { *surface->getCanvas() };
                own.translate(static_cast<float>(-target.left()), static_cast<float>(-target.top()));
                own.concat(transform);
                animation_->render(&own, &bounds);

                canvas.save();
                canvas.setMatrix(SkMatrix::I());
                canvas.drawImage(surface->makeTemporaryImage(), static_cast<float>(target.left()), static_cast<float>(target.top()));
                canvas.restore();
            }

            sk_sp<skottie::Animation> animation_ {};
            // 그리기 하나에 모일 수 있는 색 표의 수와, 읽는 것이 많은 셰이더가 있는가다.
            std::size_t tables_ { 0 };
            bool crowded_shader_ { false };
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
        //    따위)과 레이어의 효과는 앞의 것을 하나씩 감싸고, `parent`는 부모의 변환을 따라간다. 효과가
        //    번호로 부른 레이어(displacement map)와 매트로 쓴 레이어는 부른 쪽 안에서 지어진다.
        constexpr std::size_t maximum_lottie_depth { 256 };
        // 효과와 레이어 스타일 하나를 몇 단으로 세는가. 그리는 도중에 그 레이어를 안에서 다시 그리는 효과가 있다.
        constexpr std::size_t lottie_effect_depth { 8 };
        // 문서가 품은 셰이더 효과 하나가 읽는 그림과 레이어의 상한이다. 넘으면 CPU 표면에 그린다
        // (`draws_lottie_on_cpu`). Direct3D가 그리기 하나에 다루는 여덟에서, 가위의 mask와 바탕이 쓰는 둘을 남긴다.
        constexpr std::size_t maximum_lottie_shader_children { 6 };
        // 문서에 적은 양보다 일이 훨씬 많아지는 도형 항목의 셈이다. 객체 몇 개만큼의 일인가로 바꾸어 객체 수에
        // 더하므로 상한은 `max_document_elements` 하나다.
        //
        // offset과 merge는 윤곽을 합친다. 그 일은 선들이 서로 가로지르는 자리의 수의 제곱인데, 점은 키프레임을
        // 따라 움직이므로 모든 선이 가로지르는 것으로 본다 — 점 수의 네제곱이다. merge와 마스크는 자리가 문서에 적혀
        // 있으면 실제로 세어(`joined_work`) 작은 쪽을 쓴다. 이 어림은 한 번 합치는 일이라, 포개진 선을 한꺼번에 합치거나
        // 얽힌 것을 거듭 합치는 일은 따로 세어 그것이 크면 그쪽을 쓴다. offset도 자리를 알면 두른 윤곽을 지어 센다
        // (`offset_work`).
        constexpr double lottie_joined_points_per_object { 262144.0 };
        // 같은 직선 위에 겹쳐 놓인 선의 짝이다. 합치는 쪽은 겹친 것끼리 다시 견주어, 일이 짝의 수의 제곱보다 빠르게 는다.
        constexpr double lottie_overlaps_per_object { 16.0 };
        // 자리를 세려고 윤곽 하나와 점 하나를 읽는 일이다. 읽는 글은 한 글자가 하나다. `maximum_outline_checks`에서 빼므로 한
        // 번에 모으는 선의 메모리도 여기서 막힌다.
        constexpr std::uint64_t lottie_outline_checks { 64 };
        constexpr std::uint64_t lottie_point_checks { 128 };
        // 점마다 한 번 거치는 일이다.
        constexpr double lottie_points_per_object { 4.0 };
        // 키프레임이 정하는 수는 읽은 값 가운데 가장 큰 것으로 보고, 알 수 없으면 Skottie가 멈추는 값이다.
        constexpr double maximum_lottie_copies { 1024.0 };
        constexpr double maximum_lottie_star_points { 100000.0 };
        constexpr double lottie_box_points { 8.0 };
        // 한 레이어에 이어 건 흐림과 그림자다. 하나마다 앞의 것을 더 넓어진 면에 다시 그려, 일이 이은 수의 세제곱으로
        // 는다. 그 세제곱에 이 값을 곱한 만큼을 객체 수에 더한다. SVG의 `svg_blur_elements`와 같은 값이다.
        constexpr double lottie_spread_objects { 256.0 };
        // 글자마다 흐리는 글은 글자 여덟이 레이어의 흐림 하나만큼이다. 흐리는 면이 글자의 크기라 그만큼 가볍다.
        constexpr double lottie_letters_per_spread { 8.0 };
        // 흐리지 않는 글도 부를 때마다 다시 짓는다. 글자 넷이 객체 하나다.
        constexpr double lottie_letters_per_object { 4.0 };
        // 훑는 동안 접었는지를 묻는 간격이다.
        constexpr std::size_t lottie_scan_cancel_bytes { 1u << 20 };
        // 도형을 바꾸는 항목이 앞의 칠과 윤곽을 다시 도는 동안 묻는 간격이다. 짧은 글로도 오래 돌아 바이트 수로는 닿지 않는다.
        constexpr std::uint64_t lottie_walk_cancel_entries { std::uint64_t { 1 } << 20 };

        // 다른 단위를 부른 자리다.
        struct lottie_reference
        {
            // 부른 자리의 깊이다.
            std::size_t depth { 0 };
            // 레이어면 단위의 번호, 아니면 `refId` 이름의 번호다.
            std::size_t target { 0 };
            bool layer { false };
        };

        // 뿌리, `assets`의 원소, 레이어 하나다. 레이어는 놓인 배열이 부르고, 효과와 매트가 한 번 더 부른다.
        // precomp는 `assets`의 원소를 `refId`로 부른다.
        struct lottie_unit
        {
            std::uint64_t objects { 0 };
            std::size_t depth { 0 };
            // 레이어의 효과가 자손의 그리기에 더하는 색 표의 수다.
            std::size_t tables { 0 };
            std::vector<lottie_reference> references {};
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
            // 셰이더 효과 하나가 `maximum_lottie_shader_children`보다 많이 읽는가.
            bool crowded_shader { false };
            // Skottie가 여기서와 다르게 읽을 수 있는 글이 있는가. 잰 값을 믿을 수 없어 거절한다.
            bool unreadable { false };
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

        // 여는 따옴표 다음부터 JSON 글 하나를 읽고 `position`을 닫는 따옴표 뒤에 둔다. escape는 Skottie와 같은 글자로
        // 푼다 — 다르게 풀면 이름을 escape로 적어 검사를 비켜 간다. 같게 읽을 수 없으면 빈 값이다.
        //  - Skottie는 이름을 NUL까지만 견준다. `\u0000` 뒤에 무엇을 이어도 그 앞의 이름으로 읽는다.
        [[nodiscard]] std::optional<std::string> read_json_string(const std::string_view text, std::size_t& position)
        {
            std::string value {};
            while (position < text.size())
            {
                const char character { text[position++] };
                if (character == '"')
                    return value;
                if (character == '\0')
                    return std::nullopt;
                if (character != '\\')
                {
                    value.push_back(character);
                    continue;
                }
                const char escaped { position < text.size() ? text[position++] : '\0' };
                if (escaped != 'u')
                {
                    constexpr std::string_view names { "\"\\/bfnrt" };
                    constexpr std::string_view characters { "\"\\/\b\f\n\r\t" };
                    const std::size_t found { names.find(escaped) };
                    if (found == std::string_view::npos)
                        return std::nullopt;
                    value.push_back(characters[found]);
                    continue;
                }
                unsigned int code { 0 };
                for (int digit = 0; digit < 4; ++digit)
                {
                    const int nibble { position < text.size() ? hex_value(text[position++]) : -1 };
                    if (nibble < 0)
                        return std::nullopt;
                    code = code * 16 + static_cast<unsigned int>(nibble);
                }
                if (code == 0)
                    return std::nullopt;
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
            return std::nullopt;
        }

        // 글이 아닌 값 하나를 어느 플랫폼의 Skottie나 같게 읽는가. 해석기는 못 읽은 수를 플랫폼의 함수에 넘겨 `inf`나
        // 십육진수까지 받고, 실수의 범위를 넘으면 무한대나 수가 아닌 것이 된다.
        [[nodiscard]] bool plain_json_value(const std::string_view value) noexcept
        {
            if (value == "true" || value == "false" || value == "null")
                return true;
            constexpr double largest { std::numeric_limits<float>::max() };
            std::size_t position { value.starts_with('-') ? std::size_t { 1 } : std::size_t { 0 } };
            const auto digit = [&value, &position] { return position < value.size() && value[position] >= '0' && value[position] <= '9'; };
            // 소수점을 뺀 자리를 모두 이은 수다. 해석기도 이 수를 먼저 모은 뒤 줄이므로 이것부터 넘치지 않아야 한다.
            double written { 0.0 };
            int decimals { 0 };
            bool digits { false };
            for (; digit(); ++position, digits = true)
                written = written * 10.0 + (value[position] - '0');
            if (position < value.size() && value[position] == '.')
            {
                for (++position; digit(); ++position, ++decimals, digits = true)
                    written = written * 10.0 + (value[position] - '0');
            }
            if (digits == false || written > largest)
                return false;
            if (position == value.size())
                return true;
            if (value[position] != 'e' && value[position] != 'E')
                return false;

            ++position;
            const bool shrinks { position < value.size() && value[position] == '-' };
            if (position < value.size() && (value[position] == '-' || value[position] == '+'))
                ++position;
            int power { 0 };
            for (digits = false; digit(); ++position, digits = true)
                power = std::min(power * 10 + (value[position] - '0'), 100000);
            return digits && position == value.size() && written * std::pow(10.0, (shrinks ? -power : power) - decimals) <= largest;
        }

        // `layers` 배열의 레이어 하나가 다른 레이어와 이어지는 것이다.
        struct lottie_layer_link
        {
            std::optional<int> index {};
            std::optional<int> parent {};
            // 매트로 쓰는가(`tt`), 그리고 매트의 번호다(`tp`). 번호가 없으면 바로 앞의 레이어다.
            bool matted { false };
            std::optional<int> matte {};
            // displacement map 효과가 읽는 레이어의 번호들이다.
            std::vector<int> displacements {};
            // 레이어의 단위와, 그 내용을 감싸는 단수다.
            std::size_t unit { 0 };
            std::size_t wraps { 0 };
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

        // `position`부터의 JSON 값이 수면 그 값이다. Skottie는 값 하나를 배열로 싼 것도 읽는다.
        [[nodiscard]] std::optional<double> read_json_number(const std::string_view text, std::size_t position) noexcept
        {
            const auto space = [](const char character) { return character == ' ' || character == '\t' || character == '\r' || character == '\n'; };
            const auto digit = [&text, &position] { return position < text.size() && text[position] >= '0' && text[position] <= '9'; };
            while (position < text.size() && (space(text[position]) || text[position] == '['))
                ++position;
            const bool negative { position < text.size() && text[position] == '-' };
            if (negative)
                ++position;
            // 표준의 실수 해석기는 갖추지 않은 플랫폼이 있고 locale을 따르는 것도 있다. 견주는 데 쓰는 값이라
            // 끝자리까지 같을 까닭이 없다.
            double value { 0.0 };
            int exponent { 0 };
            bool digits { false };
            for (; digit(); ++position, digits = true)
                value = value * 10.0 + (text[position] - '0');
            if (position < text.size() && text[position] == '.')
            {
                for (++position; digit(); ++position, digits = true)
                {
                    value = value * 10.0 + (text[position] - '0');
                    --exponent;
                }
            }
            if (digits && position < text.size() && (text[position] == 'e' || text[position] == 'E'))
            {
                ++position;
                const bool shrinks { position < text.size() && text[position] == '-' };
                if (position < text.size() && (text[position] == '-' || text[position] == '+'))
                    ++position;
                int power { 0 };
                for (digits = false; digit(); ++position, digits = true)
                    power = std::min(power * 10 + (text[position] - '0'), 100000);
                exponent += shrinks ? -power : power;
            }
            if (digits == false || (position < text.size() && space(text[position]) == false && text[position] != ',' && text[position] != '}' && text[position] != ']'))
                return std::nullopt;
            value *= std::pow(10.0, exponent);
            if (std::isfinite(value) == false)
                return std::nullopt;
            return negative ? -value : value;
        }

        // 레이어의 번호나 항목의 종류로 읽는 값이다. 글이나 배열처럼 수가 아니면 빈 값이다.
        struct json_integer
        {
            std::optional<int> value {};
            // Skottie가 이 값을 어느 정수로 읽는지 알 수 없는가.
            bool uncertain { false };
        };

        // `position`부터의 JSON 값을 Skottie와 같은 정수로 읽는다.
        //
        // 해석기는 소수점이 없는 수만 정수로 두고, 나머지는 단정밀도 실수로 셈한 뒤 소수를 버린다. 2.9999999가 3이 되듯
        // 끝자리에 달려 있어, 정수와 소수점 아래 몇 자리까지는 같은 셈을 하고 그 밖에는 알 수 없는 것으로 본다.
        [[nodiscard]] json_integer read_json_integer(const std::string_view text, std::size_t position) noexcept
        {
            constexpr float scales[] { 1.0f, 1e-1f, 1e-2f, 1e-3f, 1e-4f, 1e-5f, 1e-6f, 1e-7f, 1e-8f, 1e-9f };
            // 해석기가 32비트 정수로 모을 수 있는 가장 큰 값이다.
            constexpr std::int64_t largest { 2147483639 };
            while (position < text.size() && (text[position] == ' ' || text[position] == '\t' || text[position] == '\r' || text[position] == '\n'))
                ++position;
            const bool negative { position < text.size() && text[position] == '-' };
            if (negative)
                ++position;
            std::int64_t written { 0 };
            std::size_t decimals { 0 };
            bool digits { false };
            bool point { false };
            for (; position < text.size(); ++position)
            {
                const char character { text[position] };
                if (character == '.' && point == false)
                {
                    point = true;
                    continue;
                }
                if (character < '0' || character > '9')
                    break;
                written = std::min(written * 10 + (character - '0'), largest + 1);
                decimals += point ? 1 : 0;
                digits = true;
            }
            if (digits == false)
                return {};
            const bool ends { position >= text.size() || (text[position] != 'e' && text[position] != 'E') };
            if (ends == false || written > largest || decimals >= std::size(scales) || (point && decimals == 0))
                return { .uncertain = true };
            const int number { static_cast<int>(negative ? -written : written) };
            return { .value = point ? static_cast<int>(static_cast<float>(number) * scales[decimals]) : number };
        }

        // 도형 배열의 항목이다. 한 객체에 `ty`를 거듭 적으면 적은 것을 모두 센다.
        enum lottie_item : unsigned int
        {
            lottie_item_path = 1u << 0,
            lottie_item_box = 1u << 1,
            lottie_item_star = 1u << 2,
            lottie_item_paint = 1u << 3,
            lottie_item_trim = 1u << 4,
            lottie_item_round = 1u << 5,
            lottie_item_pucker = 1u << 6,
            lottie_item_offset = 1u << 7,
            lottie_item_merge = 1u << 8,
            lottie_item_repeater = 1u << 9,
            lottie_item_transform = 1u << 10,
        };

        [[nodiscard]] unsigned int item_of(const std::string_view type) noexcept
        {
            if (type == "sh")
                return lottie_item_path;
            if (type == "rc" || type == "el")
                return lottie_item_box;
            if (type == "sr")
                return lottie_item_star;
            if (type == "fl" || type == "st" || type == "gf" || type == "gs")
                return lottie_item_paint;
            if (type == "tm")
                return lottie_item_trim;
            if (type == "rd")
                return lottie_item_round;
            if (type == "pb")
                return lottie_item_pucker;
            if (type == "op")
                return lottie_item_offset;
            if (type == "mm")
                return lottie_item_merge;
            if (type == "tr")
                return lottie_item_transform;
            return type == "rp" ? lottie_item_repeater : 0u;
        }

        // 도형 배열에 모인 윤곽들의 점이다.
        struct lottie_outlines
        {
            double points { 0.0 };
            // 처음 적은 점과, pucker를 한 번 걸 때 더해지는 점이다.
            double written { 0.0 };
            double ends { 0.0 };
            // 윤곽마다 점 수의 네제곱을 더한 것과, 칠마다 그때까지의 점을 모두 합쳐 네제곱한 것을 더한 것이다.
            double each { 0.0 };
            double joined { 0.0 };
            // 윤곽이 둘 이상인가. 하나는 합칠 것이 없다.
            bool several { false };
        };

        struct lottie_shapes
        {
            // 뒤에 올 칠이 받을 윤곽과, 이미 적은 칠들이 받은 윤곽이다. 도형을 바꾸는 항목은 앞에 적은 칠에도 걸린다.
            lottie_outlines open {};
            lottie_outlines painted {};
            // 그리는 수다. repeater가 곱한다.
            double drawn { 0.0 };
            // 아직 어느 칠도 받지 않은 윤곽의 점이다. 칠하지 않아도 장면을 지을 때마다 읽는다.
            double unpainted { 0.0 };
            // 윤곽을 바꾸고 합치는 일이다.
            double work { 0.0 };
            // 여기서부터의 윤곽과 칠이 이 배열의 것이고(`lottie_outline_list`), 자리는 이 배열의 좌표에서 견준다.
            std::size_t first_outline { 0 };
            std::size_t first_paint { 0 };
            std::size_t group { 0 };
            // 여기까지의 윤곽은 이미 합쳤거나 모양을 바꾼 것으로 적었다. 항목이 많아도 윤곽마다 한 번만 적는다.
            std::size_t joined_end { 0 };
            std::size_t reshaped_end { 0 };
        };

        // 문서에 적힌 자리가 없는가다.
        constexpr std::size_t no_lottie_position { std::numeric_limits<std::size_t>::max() };

        // 도형 배열에 적은 윤곽 하나다.
        struct lottie_outline
        {
            double points { 0.0 };
            // 경로의 값이나 사각형·타원 항목(`box`)이 문서에 적힌 자리와, 그것을 품은 배열이다. 자리가 없으면 모든 선과
            // 가로지르는 것으로 본다.
            std::size_t position { no_lottie_position };
            bool box { false };
            std::size_t group { 0 };
            // 이미 다른 것과 합쳤는가, 모양을 바꾸는 항목이 걸렸는가.
            bool joined { false };
            bool reshaped { false };
        };

        // 칠이 받는 윤곽의 범위다. 합칠 것이 여럿이면(`several`) 뒤에 오는 merge가 합친다.
        struct lottie_paint
        {
            std::size_t first { 0 };
            std::size_t last { 0 };
            std::size_t group { 0 };
            bool several { false };
        };

        // merge 하나가 묶은 윤곽의 범위다.
        struct lottie_span
        {
            std::size_t first { 0 };
            std::size_t last { 0 };
        };

        // 도형 배열 하나의 변환이다. 바깥 배열의 좌표로 옮긴다. 움직이거나 읽지 못하면 빈 값이다.
        struct lottie_group
        {
            std::size_t outer { 0 };
            std::optional<SkMatrix> transform { SkMatrix::I() };
            bool transformed { false };
        };

        // 지금 연 도형 배열들의 윤곽을 적은 순서대로 모은 것이다. 묶음의 것은 바깥 배열의 것과 이어져 있어, 배열이든 칠이든
        // 받는 윤곽은 늘 이어진 범위다.
        struct lottie_outline_list
        {
            std::string_view text {};
            double limit { 0.0 };
            const image_decode_options* options { nullptr };
            std::uint64_t checks { maximum_outline_checks };
            std::vector<lottie_outline> outlines {};
            std::vector<lottie_paint> paints {};
            std::vector<lottie_group> groups {};
            // 합쳐서 하나가 된 것과, `mm` 1이 이어 붙여 한 경로가 된 것이다. 범위끼리는 겹치지 않는다.
            std::vector<lottie_span> united {};
            std::vector<lottie_span> glued {};

            // `first`부터의 윤곽을 한 범위로 묶는다.
            void bind(std::vector<lottie_span>& spans, const std::size_t first) const
            {
                while (spans.empty() == false && spans.back().first >= first)
                    spans.pop_back();
                if (first < outlines.size())
                    spans.push_back({ first, outlines.size() });
            }

            // 이 배열의 것을 모두 버린다.
            void forget(const lottie_shapes& shapes)
            {
                outlines.resize(shapes.first_outline);
                paints.resize(shapes.first_paint);
                groups.resize(shapes.group);
                for (std::vector<lottie_span>* const spans : { &united, &glued })
                    while (spans->empty() == false && spans->back().first >= shapes.first_outline)
                        spans->pop_back();
            }

            // 견줄 것이 남았으면 `cost`만큼 빼고 참이다.
            [[nodiscard]] bool spend(const std::uint64_t cost) noexcept
            {
                const bool enough { checks >= cost };
                checks = enough ? checks - cost : 0;
                return enough;
            }

            // 앱이 접었는가. 접었으면 남은 윤곽도 견주지 않고, 훑는 것도 멈춘다.
            [[nodiscard]] bool cancelled()
            {
                if (decode_cancelled(*options) == false)
                    return false;
                checks = 0;
                abandoned = true;
                return true;
            }

            // 칠과 윤곽을 `entries`개 돌기 전에 부른다. 앱이 접었으면 거짓이다.
            [[nodiscard]] bool walk(const std::uint64_t entries)
            {
                walked += entries;
                if (walked >= lottie_walk_cancel_entries)
                {
                    walked = 0;
                    static_cast<void>(cancelled());
                }
                return abandoned == false;
            }

            std::uint64_t walked { 0 };
            bool abandoned { false };
        };

        [[nodiscard]] double fourth_power(const double value) noexcept
        {
            return value * value * value * value;
        }

        // 다른 묶음의 것을 더한다. 둘 다 윤곽이 있어 여럿이 되는지는 부르는 쪽이 본다 — 칠끼리는 합쳐지지 않는다.
        void add_outlines(lottie_outlines& target, const lottie_outlines& other) noexcept
        {
            target.points += other.points;
            target.written += other.written;
            target.ends += other.ends;
            target.each += other.each;
            target.joined += other.joined;
            target.several = target.several || other.several;
        }

        // 점이 `added`만큼 는 윤곽이다. 네제곱은 늘어난 비율로 어림한다.
        void grow_outlines(lottie_outlines& outlines, const double added) noexcept
        {
            if (outlines.points <= 0.0)
                return;
            const double ratio { fourth_power((outlines.points + added) / outlines.points) };
            outlines.points += added;
            outlines.each *= ratio;
            outlines.joined *= ratio;
        }

        // 이미 훑은 글에서 JSON 값을 차례로 읽는다. 경로와 변환이 아는 꼴로 적혔는지만 가리면 되므로, 조금이라도 다르면
        // 읽지 못한 것으로 친다.
        struct json_cursor
        {
            std::string_view text {};
            std::size_t position { 0 };

            [[nodiscard]] std::string_view rest() noexcept
            {
                position = std::min(text.find_first_not_of(" \t\r\n", position), text.size());
                return text.substr(position);
            }

            [[nodiscard]] bool take(const std::string_view mark) noexcept
            {
                if (rest().starts_with(mark) == false)
                    return false;
                position += mark.size();
                return true;
            }

            // 배열로 싸지 않은 수다.
            [[nodiscard]] std::optional<float> number() noexcept
            {
                if (rest().starts_with('['))
                    return std::nullopt;
                const std::optional<double> value { read_json_number(text, position) };
                position = std::min(text.find_first_of(",]} \t\r\n", position), text.size());
                return value.has_value() ? std::optional<float> { static_cast<float>(*value) } : std::nullopt;
            }

            // 글, 수, 객체, 배열을 읽지 않고 지난다.
            [[nodiscard]] bool skip_value() noexcept
            {
                std::size_t depth { 0 };
                do
                {
                    const std::string_view left { rest() };
                    if (left.empty())
                        return false;
                    if (left.front() == '"')
                    {
                        std::size_t end { 1 };
                        while (end < left.size() && left[end] != '"')
                            end += left[end] == '\\' ? 2 : 1;
                        position += std::min(end + 1, left.size());
                    }
                    else if (left.front() == '{' || left.front() == '[')
                    {
                        ++depth;
                        ++position;
                    }
                    else if (depth > 0 && (left.front() == '}' || left.front() == ']'))
                    {
                        --depth;
                        ++position;
                    }
                    else if (depth > 0 && (left.front() == ',' || left.front() == ':'))
                    {
                        ++position;
                    }
                    else
                    {
                        const std::size_t length { std::min(left.find_first_of(",:]} \t\r\n"), left.size()) };
                        if (length == 0)
                            return false;
                        position += length;
                    }
                } while (depth > 0);
                return true;
            }

            // 배열의 값마다 `visit()`를 부른다. 값은 `visit`가 읽고, 읽지 못하면 거짓이다.
            [[nodiscard]] bool each_value(const auto& visit)
            {
                if (take("[") == false)
                    return false;
                if (take("]"))
                    return true;
                do
                {
                    if (visit() == false)
                        return false;
                } while (take(","));
                return take("]");
            }

            // 객체의 열쇠마다 `visit(열쇠)`를 부른다. escape로 적은 열쇠는 아는 이름과 같아지지 않는다.
            [[nodiscard]] bool each_member(const auto& visit)
            {
                if (take("{") == false)
                    return false;
                if (take("}"))
                    return true;
                do
                {
                    if (take("\"") == false)
                        return false;
                    const std::size_t end { text.find('"', position) };
                    if (end == std::string_view::npos)
                        return false;
                    const std::string_view key { text.substr(position, end - position) };
                    position = end + 1;
                    if (take(":") == false || visit(key) == false)
                        return false;
                } while (take(","));
                return take("}");
            }
        };

        // 움직이지 않는 값(`{"a":0,"k":…}`)이다. `read`가 `k`의 값을 읽는다. 키프레임, 표현식, `slots`에서 가져온 값과 열쇠를
        // 거듭 적은 것은 거짓이다.
        [[nodiscard]] bool read_still_value(json_cursor& cursor, const auto& read)
        {
            bool marked { false };
            bool valued { false };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    if (key == "a" && marked == false)
                    {
                        marked = true;
                        return cursor.number() == 0.0f;
                    }
                    if (key == "k" && valued == false)
                    {
                        valued = true;
                        return read();
                    }
                    return (key == "ix" || key == "l") && cursor.skip_value();
                }),
            };
            return known && valued;
        }

        [[nodiscard]] bool read_json_points(json_cursor& cursor, std::vector<SkPoint>& points)
        {
            points.clear();
            return cursor.each_value([&cursor, &points] {
                if (cursor.take("[") == false)
                    return false;
                const std::optional<float> x { cursor.number() };
                const std::optional<float> y { cursor.take(",") ? cursor.number() : std::nullopt };
                if (x.has_value() == false || y.has_value() == false)
                    return false;
                points.push_back({ *x, *y });
                return cursor.take("]");
            });
        }

        // 움직이지 않는 수 하나나 둘이다. 둘째 수 뒤의 것은 쓰지 않는다.
        [[nodiscard]] bool read_still_numbers(json_cursor& cursor, const bool pair, SkPoint& value)
        {
            return read_still_value(cursor, [&cursor, &value, pair] {
                if (pair == false)
                {
                    const std::optional<float> number { cursor.number() };
                    value.set(number.value_or(0.0f), 0.0f);
                    return number.has_value();
                }
                float values[2] {};
                std::size_t count { 0 };
                const bool read {
                    cursor.each_value([&] {
                        const std::optional<float> number { cursor.number() };
                        if (count < std::size(values))
                            values[count] = number.value_or(0.0f);
                        ++count;
                        return number.has_value();
                    }),
                };
                value.set(values[0], values[1]);
                return read && count >= std::size(values);
            });
        }

        // 도형 묶음의 변환(`tr`)이다. 움직이거나 아는 꼴이 아니면 빈 값이다. Skottie와 같은 차례로 곱한다.
        [[nodiscard]] std::optional<SkMatrix> read_group_transform(json_cursor cursor)
        {
            struct channel
            {
                std::string_view name {};
                bool pair { false };
                SkPoint value {};
                bool given { false };
            };
            channel channels[] { { "p", true }, { "a", true }, { "s", true, { 100.0f, 100.0f } }, { "r" }, { "sk" }, { "sa" } };
            const auto read_channel = [&cursor](channel& own) {
                own.given = true;
                return read_still_numbers(cursor, own.pair, own.value);
            };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    const auto found { std::ranges::find(channels, key, &channel::name) };
                    if (found != std::end(channels))
                        return found->given == false && read_channel(*found);
                    if (key == "hd")
                        return cursor.take("false");
                    constexpr std::string_view ignored[] { "ty", "o", "nm", "mn", "ix", "cix", "bm" };
                    return std::ranges::find(ignored, key) != std::end(ignored) && cursor.skip_value();
                }),
            };
            if (known == false)
                return std::nullopt;

            const auto& [place, anchor, scale, rotation, skew, axis] { channels };
            SkMatrix skewed { SkMatrix::I() };
            if (skew.value.x() != 0.0f)
            {
                constexpr float largest_skew { 85.0f };
                const float slope { std::tan(-SkDegreesToRadians(std::clamp(skew.value.x(), -largest_skew, largest_skew))) };
                skewed = SkMatrix::RotateDeg(axis.value.x()) * SkMatrix::Skew(slope, 0.0f) * SkMatrix::RotateDeg(-axis.value.x());
            }
            return SkMatrix::Translate(place.value.x(), place.value.y()) * SkMatrix::RotateDeg(rotation.value.x()) * skewed
                * SkMatrix::Scale(scale.value.x() / 100.0f, scale.value.y() / 100.0f) * SkMatrix::Translate(-anchor.value.x(), -anchor.value.y());
        }

        // 경로의 값 하나에 적힌 점과 조절점이다.
        struct lottie_vertices
        {
            std::vector<SkPoint> points {};
            std::vector<SkPoint> in {};
            std::vector<SkPoint> out {};
            bool closed { false };

            // `index`째 점에서 다음 점으로 가는 선의 조절점이다. 마지막 점의 다음은 첫 점이다.
            [[nodiscard]] std::array<SkPoint, 4> curve(const std::size_t index) const
            {
                const std::size_t next { index + 1 < points.size() ? index + 1 : 0 };
                const SkPoint leaving { index < out.size() ? points[index] + out[index] : points[index] };
                const SkPoint arriving { next < in.size() ? points[next] + in[next] : points[next] };
                // 닫지 않은 윤곽도 합칠 때는 곧은 선으로 닫힌다.
                return next != 0 || closed ? std::array { points[index], leaving, arriving, points[next] } : std::array { points[index], points[index], points[next], points[next] };
            }
        };

        [[nodiscard]] bool read_vertices(json_cursor& cursor, lottie_vertices& vertices)
        {
            bool given[3] {};
            bool ends { false };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    if (key == "c" && ends == false)
                    {
                        ends = true;
                        vertices.closed = cursor.take("true");
                        return vertices.closed || cursor.take("false");
                    }
                    const std::size_t index { std::string_view { "vio" }.find(key) };
                    if (key.size() != 1 || index == std::string_view::npos || given[index])
                        return false;
                    given[index] = true;
                    return read_json_points(cursor, index == 0 ? vertices.points : index == 1 ? vertices.in : vertices.out);
                }),
            };
            return known && given[0];
        }

        [[nodiscard]] std::optional<lottie_vertices> read_still_vertices(json_cursor& cursor)
        {
            lottie_vertices vertices {};
            const bool known { read_still_value(cursor, [&cursor, &vertices] { return read_vertices(cursor, vertices); }) };
            return known ? std::optional<lottie_vertices> { std::move(vertices) } : std::nullopt;
        }

        // 움직이지 않는 사각형(`rc`)과 타원(`el`)의 윤곽이다.
        [[nodiscard]] std::optional<SkPath> read_still_box(json_cursor& cursor)
        {
            struct channel
            {
                std::string_view name {};
                bool pair { false };
                SkPoint value {};
                bool given { false };
            };
            channel channels[] { { "p", true }, { "s", true }, { "r" } };
            bool kind { false };
            bool round { false };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    const auto found { std::ranges::find(channels, key, &channel::name) };
                    if (found != std::end(channels))
                    {
                        const bool first { found->given == false };
                        found->given = true;
                        return first && read_still_numbers(cursor, found->pair, found->value);
                    }
                    if (key == "ty")
                    {
                        const bool first { kind == false };
                        kind = true;
                        round = cursor.take("\"el\"");
                        return first && (round || cursor.take("\"rc\""));
                    }
                    if (key == "hd")
                        return cursor.take("false");
                    constexpr std::string_view ignored[] { "d", "nm", "mn", "ix", "cix", "bm" };
                    return std::ranges::find(ignored, key) != std::end(ignored) && cursor.skip_value();
                }),
            };
            const auto& [place, size, corner] { channels };
            const SkRect bounds { SkRect::MakeXYWH(place.value.x() - size.value.x() / 2.0f, place.value.y() - size.value.y() / 2.0f, size.value.x(), size.value.y()) };
            if (known == false || kind == false || bounds.isFinite() == false)
                return std::nullopt;
            return round ? SkPath::Oval(bounds.makeSorted()) : SkPath::RRect(SkRRect::MakeRectXY(bounds, corner.value.x(), corner.value.x()));
        }

        // 키프레임을 따라 움직이는 값(`{"a":1,"k":[{"t":…,"s":…},…]}`)이다. `read`가 키프레임마다 `s`와 `e`의 값을 읽는다.
        //
        // 참이면 값은 언제나 읽은 두 값의 사이에 있다. Skottie가 이 가운데 하나라도 읽지 못하면 값을 통째로 버리고 0으로 두므로,
        // 틀림없이 읽히는 꼴만 받는다. 표현식, `slots`에서 가져온 값, 휘어 가는 길(`ti`·`to`), 양 끝을 넘어서는 곡선, 뒤로 가는
        // 시각과 열쇠를 거듭 적은 것은 거짓이다.
        [[nodiscard]] bool read_moving_value(json_cursor& cursor, const auto& read)
        {
            const auto once = [](bool& given) { return std::exchange(given, true) == false; };
            const auto each_number = [&cursor](const auto& accepts) {
                const auto take_number = [&cursor, &accepts] {
                    const std::optional<float> number { cursor.number() };
                    return number.has_value() && accepts(*number);
                };
                return cursor.rest().starts_with('[') ? cursor.each_value(take_number) : take_number();
            };
            bool marked { false };
            bool valued { false };
            float time { std::numeric_limits<float>::lowest() };
            // 바로 앞의 키프레임에 `s`와 `e`가 있는가다. 옛 표기는 마지막 키프레임의 값을 앞의 `e`에서 가져온다.
            bool started { true };
            bool ended { false };
            const auto read_keyframe = [&] {
                if (started == false)
                    return false;
                const bool inherited { ended };
                bool given[7] {};
                const bool known {
                    cursor.each_member([&](const std::string_view key) {
                        if (key == "t")
                        {
                            const std::optional<float> next { cursor.number() };
                            const bool forward { next.has_value() && *next >= time };
                            time = next.value_or(time);
                            return once(given[0]) && forward;
                        }
                        if (key == "s")
                            return once(given[1]) && read();
                        if (key == "e")
                            return once(given[2]) && read();
                        if (key == "i" || key == "o")
                        {
                            return once(given[key == "i" ? 3 : 4]) && cursor.each_member([&](const std::string_view axis) {
                                return (axis == "x" || axis == "y") && each_number([axis](const float value) { return axis == "x" || (value >= 0.0f && value <= 1.0f); });
                            });
                        }
                        if (key == "ti" || key == "to")
                            return once(given[key == "ti" ? 5 : 6]) && each_number([](const float value) { return value == 0.0f; });
                        return (key == "h" || key == "n") && cursor.skip_value();
                    }),
                };
                started = given[1];
                ended = given[2];
                return known && given[0] && (started || inherited);
            };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    if (key == "a")
                        return once(marked) && cursor.number() == 1.0f;
                    if (key == "k")
                        return once(valued) && cursor.rest().starts_with("[]") == false && cursor.each_value(read_keyframe);
                    return (key == "ix" || key == "l") && cursor.skip_value();
                }),
            };
            return known && marked && valued;
        }

        // 점들을 감싼 사각형이다. 점이 하나여도 비지 않는다.
        struct lottie_reach
        {
            SkPoint least { std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
            SkPoint most { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };

            void add(const SkPoint point) noexcept
            {
                least.set(std::min(least.x(), point.x()), std::min(least.y(), point.y()));
                most.set(std::max(most.x(), point.x()), std::max(most.y(), point.y()));
            }

            // 움직이거나 움직이지 않는 수 하나나 둘(`pair`)을 읽어 지나는 값을 모두 감싼다.
            [[nodiscard]] bool read_numbers(json_cursor& cursor, const bool pair)
            {
                json_cursor still { cursor };
                SkPoint value {};
                if (read_still_numbers(still, pair, value))
                {
                    cursor = still;
                    add(value);
                    return true;
                }
                return read_moving_value(cursor, [this, &cursor, pair] {
                    float values[2] {};
                    std::size_t count { 0 };
                    const auto take_number = [&] {
                        const std::optional<float> number { cursor.number() };
                        if (count < std::size(values))
                            values[count] = number.value_or(0.0f);
                        ++count;
                        return number.has_value();
                    };
                    // 수 하나는 배열로 싸지 않기도 한다.
                    const bool read { pair || cursor.rest().starts_with('[') ? cursor.each_value(take_number) : take_number() };
                    add({ values[0], pair ? values[1] : 0.0f });
                    return read && count >= (pair ? std::size(values) : 1);
                });
            }
        };

        // 움직이는 윤곽이 지나는 자리를 모두 감싼 사각형이다. 키프레임의 값으로 묶을 수 없으면 빈 값이다.
        //  - 키프레임 하나의 자리만 보지 않는다. 자리가 저마다 다른 윤곽도 가는 길에 한자리를 지난다.
        [[nodiscard]] std::optional<SkRect> read_moving_bounds(json_cursor& cursor, const bool box)
        {
            lottie_reach reach {};
            if (box)
            {
                lottie_reach size {};
                bool given[3] {};
                const bool known {
                    cursor.each_member([&](const std::string_view key) {
                        if (key == "p" || key == "s")
                            return std::exchange(given[key == "p" ? 0 : 1], true) == false && (key == "p" ? reach : size).read_numbers(cursor, true);
                        if (key == "ty")
                            return std::exchange(given[2], true) == false && (cursor.take("\"el\"") || cursor.take("\"rc\""));
                        if (key == "hd")
                            return cursor.take("false");
                        // 둥근 모서리는 사각형을 넘지 않는다.
                        constexpr std::string_view ignored[] { "r", "d", "nm", "mn", "ix", "cix", "bm" };
                        return std::ranges::find(ignored, key) != std::end(ignored) && cursor.skip_value();
                    }),
                };
                if (known == false || given[0] == false || given[1] == false || given[2] == false)
                    return std::nullopt;
                const SkPoint half { std::max(std::abs(size.least.x()), std::abs(size.most.x())) / 2.0f, std::max(std::abs(size.least.y()), std::abs(size.most.y())) / 2.0f };
                reach.least -= half;
                reach.most += half;
            }
            else
            {
                const auto read_path = [&cursor, &reach] {
                    lottie_vertices vertices {};
                    if (read_vertices(cursor, vertices) == false)
                        return false;
                    for (std::size_t index { 0 }; index < vertices.points.size(); ++index)
                        for (const SkPoint point : vertices.curve(index))
                            reach.add(point);
                    return true;
                };
                // 경로의 값은 하나짜리 배열로 싸기도 한다.
                const auto read_wrapped = [&cursor, &read_path] {
                    return cursor.take("[") ? read_path() && cursor.take("]") : read_path();
                };
                if (read_moving_value(cursor, read_wrapped) == false)
                    return std::nullopt;
            }
            const SkRect bounds { SkRect::MakeLTRB(reach.least.x(), reach.least.y(), reach.most.x(), reach.most.y()) };
            return bounds.isFinite() && bounds.left() <= bounds.right() ? std::optional<SkRect> { bounds } : std::nullopt;
        }

        // 가장자리를 흐리거나(`f`) 비치게(`o`) 한 마스크다. 하나라도 있으면 Skottie는 그 레이어의 마스크를 합치지 않고 하나씩
        // 그린다. 그렇게 읽히는 것이 틀림없을 때만 참이다 — Skottie가 건너뛰는 마스크(`mode`가 `n`이거나 모르는 것)에 적은 값은
        // 합치는 것을 막지 않는다.
        [[nodiscard]] bool separates_masks(json_cursor cursor)
        {
            // 단정밀도로 읽으며 사라지는 차이는 다르지 않은 것으로 본다.
            constexpr float visible { 0.01f };
            bool given[3] {};
            bool separates { false };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    const std::size_t index { std::string_view { "fo" }.find(key) };
                    if (key.size() == 1 && index != std::string_view::npos)
                    {
                        const bool feather { index == 0 };
                        lottie_reach reach {};
                        if (std::exchange(given[index], true) || reach.read_numbers(cursor, feather) == false)
                            return false;
                        separates = separates || (feather ? std::max({ std::abs(reach.least.x()), std::abs(reach.least.y()), std::abs(reach.most.x()), std::abs(reach.most.y()) }) >= visible : reach.least.x() <= 100.0f - visible);
                        return true;
                    }
                    if (key == "mode")
                        return std::exchange(given[2], true) == false && (cursor.take("\"a\"") || cursor.take("\"s\"") || cursor.take("\"i\"") || cursor.take("\"f\""));
                    constexpr std::string_view ignored[] { "pt", "x", "inv", "cl", "nm", "mn", "ix", "hd" };
                    return std::ranges::find(ignored, key) != std::end(ignored) && cursor.skip_value();
                }),
            };
            return known && given[2] && separates;
        }

        // 마스크의 feather(`f`)나 글 애니메이터의 blur(`bl`)에 0이 아닌 값을 적었는가. 키프레임이면 하나라도 그런 것이고, 값을 읽을
        // 수 없는 꼴은 흐리는 것으로 본다.
        [[nodiscard]] bool blurs(const json_cursor cursor)
        {
            for (const bool pair : { true, false })
            {
                json_cursor value { cursor };
                lottie_reach reach {};
                if (reach.read_numbers(value, pair))
                    return reach.least != SkPoint {} || reach.most != SkPoint {};
            }
            return true;
        }

        // 볼록한가. 합치는 쪽도 가리므로 틀림없는 것만 답하고, 둘 사이는 모르는 것이다.
        enum class outline_bend
        {
            unknown,
            convex,
            concave,
        };

        // 조절점을 차례로 이은 다각형이 도는 쪽을 본다.
        [[nodiscard]] outline_bend bend_of(const lottie_vertices& vertices)
        {
            std::vector<SkPoint> corners {};
            bool straight { true };
            for (std::size_t index { 0 }; index < vertices.points.size(); ++index)
            {
                const std::array<SkPoint, 4> curve { vertices.curve(index) };
                straight = straight && curve[0] == curve[1] && curve[2] == curve[3];
                for (const SkPoint point : std::span { curve }.first(3))
                    if (corners.empty() || corners.back() != point)
                        corners.push_back(point);
            }
            while (corners.size() > 1 && corners.back() == corners.front())
                corners.pop_back();
            if (corners.size() < 3)
                return outline_bend::unknown;

            // 끝자리의 오차로 꺾인 것은 어느 쪽인지 모르는 것이고, 눈에 띄게 꺾인 것만 오목하다고 본다.
            constexpr double noise { 1e-7 };
            constexpr double visible { 1e-3 };
            double turned { 0.0 };
            double left { 0.0 };
            double right { 0.0 };
            for (std::size_t index { 0 }; index < corners.size(); ++index)
            {
                const SkPoint before { corners[index] };
                const SkPoint corner { corners[(index + 1) % corners.size()] };
                const SkPoint after { corners[(index + 2) % corners.size()] };
                const double across { side_of_line(before, corner, after) };
                const double along { (double { corner.x() } - before.x()) * (double { after.x() } - corner.x()) + (double { corner.y() } - before.y()) * (double { after.y() } - corner.y()) };
                const double turn { std::atan2(across, along) };
                turned += turn;
                left = std::max(left, turn);
                right = std::max(right, -turn);
            }
            if (straight && left > visible && right > visible)
                return outline_bend::concave;
            // 같은 쪽으로만 돌아 한 바퀴다. 별이나 거듭 도는 것은 더 돈다.
            constexpr double full { 6.283185307179586 };
            return std::min(left, right) <= noise && std::abs(std::abs(turned) - full) < visible ? outline_bend::convex : outline_bend::unknown;
        }

        // 자리를 아는 윤곽을 읽어 `transform`으로 옮긴 선들을 더하고 볼록한지를 답한다. 움직이거나 아는 꼴이 아니면 더하지
        // 않고 빈 값이다.
        [[nodiscard]] std::optional<outline_bend> read_still_outline(json_cursor& cursor, const bool box, const SkMatrix& transform, const std::uint32_t outline, std::vector<outline_segment>& segments)
        {
            const std::size_t before { segments.size() };
            if (box)
            {
                const std::optional<SkPath> path { read_still_box(cursor) };
                if (path.has_value())
                    append_segments(path->makeTransform(transform), outline, segments);
                return path.has_value() ? std::optional<outline_bend> { outline_bend::convex } : std::nullopt;
            }
            const std::optional<lottie_vertices> vertices { read_still_vertices(cursor) };
            if (vertices.has_value() == false)
                return std::nullopt;
            for (std::size_t index { 0 }; index < vertices->points.size(); ++index)
            {
                std::array<SkPoint, 4> points { vertices->curve(index) };
                const bool straight { points[0] == points[1] && points[2] == points[3] };
                transform.mapPoints(points);
                if (std::ranges::all_of(points, [](const SkPoint point) { return point.isFinite(); }) == false)
                {
                    segments.resize(before);
                    return std::nullopt;
                }
                segments.push_back({ outline_bounds(points), points[0], points[3], straight, outline, static_cast<std::uint32_t>(index) });
            }
            return bend_of(*vertices);
        }

        // `home` 배열의 좌표로 옮기는 변환이다. 움직이거나 읽지 못한 것을 지나거나, 따라가는 상한을 다 썼으면 빈 값이다.
        [[nodiscard]] std::optional<SkMatrix> outline_transform(lottie_outline_list& list, const lottie_outline& outline, const std::size_t home)
        {
            std::optional<SkMatrix> transform { SkMatrix::I() };
            for (std::size_t group { outline.group }; group != home && transform.has_value(); group = list.groups[group].outer)
            {
                const std::optional<SkMatrix>& outer { list.groups[group].transform };
                transform = list.spend(lottie_outline_checks) && outer.has_value() ? std::optional<SkMatrix> { *outer * *transform } : std::nullopt;
            }
            return transform;
        }

        // 윤곽마다 어느 범위에 드는가다. 들지 않으면 저마다 다른 번호다. `first`째 윤곽부터 `count`개를 본다.
        [[nodiscard]] std::vector<std::size_t> span_of_each(const std::vector<lottie_span>& spans, const std::size_t first, const std::size_t count)
        {
            std::vector<std::size_t> owners(count);
            auto span { std::ranges::partition_point(spans, [first](const lottie_span& part) { return part.last <= first; }) };
            for (std::size_t index { 0 }; index < count; ++index)
            {
                const std::size_t own { first + index };
                while (span != spans.end() && span->last <= own)
                    ++span;
                owners[index] = span != spans.end() && span->first <= own ? span->first : own;
            }
            return owners;
        }

        // 자리를 모르는 윤곽끼리 볼록하게 포개졌다고 볼 때 겹치는 짝의 수다. 둘마다 점이 적은 쪽의 선이 모두 겹친다.
        [[nodiscard]] double stacked_pairs(std::vector<double> points)
        {
            std::ranges::sort(points, std::ranges::greater {});
            double pairs { 0.0 };
            for (std::size_t index { 0 }; index < points.size(); ++index)
                pairs += points[index] * static_cast<double>(index);
            return pairs;
        }

        // 합칠 것 하나가 지나는 자리다. 자리를 모르고 묶을 수도 없으면 어디든 지나는 것이다.
        constexpr SkRect everywhere { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };

        struct lottie_body
        {
            double points { 0.0 };
            // 자리를 아는가.
            bool placed { false };
            SkRect bounds { everywhere };
        };

        // 자리를 모르는 것이 하나라도 낀 짝 가운데 지나는 자리가 겹치는 것마다 `visit(앞의 번호, 뒤의 번호)`를 부른다. 견주는 상한을
        // 다 쓰면 거짓이다.
        [[nodiscard]] bool visit_meetings(lottie_outline_list& list, const std::vector<lottie_body>& bodies, const auto& visit)
        {
            std::vector<outline_segment> places {};
            for (std::size_t index { 0 }; index < bodies.size(); ++index)
                places.push_back({ .bounds = bodies[index].bounds, .outline = static_cast<std::uint32_t>(index) });
            const auto stop = [&list] { return list.cancelled(); };
            return visit_near_segments(places, list.checks, stop, [&bodies, &visit](const outline_segment& one, const outline_segment& other) {
                if (bodies[one.outline].placed == false || bodies[other.outline].placed == false)
                    visit(std::min(one.outline, other.outline), std::max(one.outline, other.outline));
            });
        }

        // 윤곽을 합치는 일이다.
        struct lottie_join
        {
            // 자리를 알고 센 것이다. 견줄 것이 너무 많거나 모양이 바뀐 것이 있으면 빈 값이다.
            std::optional<double> counted {};
            // 포개진 선을 한꺼번에 합치는 일과, 앞에서 가로지른 자리를 뒤의 걸음마다 다시 거치는 일이다. 점의 네제곱으로 어림한
            // 것이 이보다 훨씬 작을 수 있어 따로 둔다.
            double folded { 0.0 };
        };

        // `first`부터 `last` 앞까지의 윤곽을 하나로 합치는 일이다. `unites`면 `mm` 2나 마스크처럼 더하기만 하는 것이고,
        // `growth`는 앞의 항목이 점을 몇 배로 늘렸는가다.
        //
        // Skottie는 앞에서부터 하나씩 합친다. 그래서 걸음마다 그때까지의 점과, 앞 걸음이 가로지른 자리에서 새로 생긴 점을 다시
        // 거친다. 자리를 아는 윤곽은 실제로 가로지르는 자리를 세고, 모르는 것은 앞의 모든 선과 가로지르는 것으로 본다.
        //  - 더하기만 할 때 움직이는 것은 키프레임이 묶는 자리(`read_moving_bounds`)가 겹치는 것끼리만 만난다.
        //  - 더하기만 하고 모두 볼록하면 걸음 없이 한꺼번에 합친다. 이때 포개진 변의 짝이 모두 만난다. 하나씩 합치면 포개진
        //    변이 걸음마다 하나로 줄어, 한 윤곽이나 이어 붙인 것 안에서 겹친 짝만 남는다.
        [[nodiscard]] lottie_join joined_work(lottie_outline_list& list, const std::size_t first, const std::size_t last, const std::size_t home, const bool unites, const double growth)
        {
            const std::span<const lottie_outline> outlines { std::span { list.outlines }.subspan(first, last - first) };
            bool readable { list.spend(lottie_outline_checks * outlines.size()) };
            bool whole { readable };
            double total { 0.0 };
            for (const lottie_outline& outline : outlines)
                total += outline.points;
            // 가로지르는 자리가 없어도 드는 일이다. 이것만으로 넘으면 읽지 않는다.
            if (const double least { total * total / outline_points_per_element }; least > list.limit)
                return { .counted = least };

            struct step
            {
                double points { 0.0 };
                double crossings { 0.0 };
                double crossed { 0.0 };
                // 자리를 모르는 것이 낀 짝의 점이다. 앞의 것과 만날 수 있는 점의 짝을 두 번씩 센다.
                double met { 0.0 };
                bool placed { false };
                outline_bend bend { outline_bend::unknown };
            };
            std::vector<step> steps(outlines.size());
            std::vector<lottie_body> bodies(outlines.size());
            bool bounded { false };
            std::vector<outline_segment> segments {};
            bool joined { false };
            bool convex { unites };
            double unplaced { 0.0 };
            double before { 0.0 };
            for (std::size_t index { 0 }; index < outlines.size(); ++index)
            {
                const lottie_outline& outline { outlines[index] };
                step& own { steps[index] };
                readable = readable && list.spend(lottie_point_checks * static_cast<std::uint64_t>(outline.points));
                whole = whole && readable && outline.reshaped == false;
                joined = joined || outline.joined;
                const std::size_t count { segments.size() };
                if (readable && outline.position < list.text.size())
                {
                    if (const std::optional<SkMatrix> transform { outline_transform(list, outline, home) }; transform.has_value())
                    {
                        json_cursor cursor { list.text, outline.position };
                        const std::optional<outline_bend> bend { read_still_outline(cursor, outline.box, *transform, static_cast<std::uint32_t>(index), segments) };
                        own.placed = bend.has_value();
                        own.bend = bend.value_or(outline_bend::unknown);
                        readable = list.spend(cursor.position - outline.position);
                        // 모양을 바꾸는 항목은 윤곽을 적힌 자리 밖으로 넓히기도 한다.
                        if (unites && outline.reshaped == false && own.placed)
                        {
                            bodies[index].bounds = segments.size() > count ? segments[count].bounds : SkRect::MakeEmpty();
                            for (const outline_segment& segment : std::span { segments }.subspan(count))
                                bodies[index].bounds.joinPossiblyEmptyRect(segment.bounds);
                        }
                        else if (unites && outline.reshaped == false && readable)
                        {
                            cursor.position = outline.position;
                            if (const std::optional<SkRect> bounds { read_moving_bounds(cursor, outline.box) }; bounds.has_value() && transform->mapRect(*bounds).isFinite())
                            {
                                const SkRect moved { transform->mapRect(*bounds) };
                                const SkPoint corners[] { { moved.left(), moved.top() }, { moved.right(), moved.bottom() } };
                                bodies[index].bounds = outline_bounds(corners);
                                bounded = true;
                            }
                            readable = list.spend(cursor.position - outline.position);
                        }
                    }
                }
                convex = convex && own.bend == outline_bend::convex && outline.reshaped == false && outline.joined == false;
                own.points = own.placed ? static_cast<double>(segments.size() - count) : outline.points;
                own.crossings = own.points * (own.placed ? unplaced : before + own.points / 2.0);
                own.met = own.points * (own.placed ? 2.0 * unplaced : 2.0 * before + own.points);
                bodies[index].points = own.points;
                bodies[index].placed = own.placed;
                unplaced += own.placed ? 0.0 : own.points;
                before += own.points;
            }
            if (bounded)
            {
                std::vector<double> met(steps.size());
                for (std::size_t index { 0 }; index < steps.size(); ++index)
                    met[index] = steps[index].placed ? 0.0 : steps[index].points * steps[index].points;
                const auto meet = [&met, &steps](const std::size_t earlier, const std::size_t later) { met[later] += 2.0 * steps[earlier].points * steps[later].points; };
                bounded = visit_meetings(list, bodies, meet);
                for (std::size_t index { 0 }; bounded && index < steps.size(); ++index)
                    steps[index].met = met[index];
            }

            const std::vector<std::size_t> united { span_of_each(list.united, first, outlines.size()) };
            const std::vector<std::size_t> glued { span_of_each(list.glued, first, outlines.size()) };
            double overlaps { 0.0 };
            outline_overlaps folds { segments };
            const auto count_pair = [&](const outline_segment& one, const outline_segment& other) {
                const bool same { one.outline == other.outline };
                overlaps += segments_overlap(one, other) ? 1.0 : 0.0;
                // 이미 합친 것끼리는 포개진 변이 없다. 볼록하지 않은 둘이 겹치면 하나씩 합친다.
                const bool together { unites && (steps[one.outline].bend != outline_bend::concave || steps[other.outline].bend != outline_bend::concave) };
                if (same || (united[one.outline] != united[other.outline] && (together || glued[one.outline] == glued[other.outline])))
                    folds.add(one, other);
                step& later { steps[std::max(one.outline, other.outline)] };
                if (segments_cross(one, other))
                    later.crossed += 1.0;
                // 한 윤곽에서 이웃한 선은 끝이 닿을 뿐이다.
                const std::uint32_t distance { one.order > other.order ? one.order - other.order : other.order - one.order };
                if (same && (distance == 1 || static_cast<double>(distance) + 1.0 == steps[one.outline].points))
                    return;
                if (segments_touch(one, other))
                    later.crossings += 1.0;
            };
            // 견주는 상한을 다 썼으면 여기서 센 것은 반쪽이다. 부른 쪽(`add_item`)이 모든 선이 포개진 것으로 바꾼다.
            whole = visit_near_segments(segments, list.checks, [&list] { return list.cancelled(); }, count_pair) && whole;

            // 자리를 모르는 것은 더하기만 할 때, 지나는 자리가 겹치는 것끼리 모두 포개진 것으로 본다.
            double pairs { folds.pairs() * growth * growth };
            double depth { folds.depth() };
            if (unites && unplaced > 0.0)
            {
                std::vector<lottie_body> merged {};
                std::vector<double> all {};
                std::vector<double> known {};
                for (std::size_t index { 0 }; index < steps.size();)
                {
                    lottie_body body { .placed = true, .bounds = bodies[index].bounds };
                    const std::size_t owner { united[index] };
                    for (; index < steps.size() && united[index] == owner; ++index)
                    {
                        body.points += steps[index].points;
                        body.placed = body.placed && steps[index].placed;
                        body.bounds.joinPossiblyEmptyRect(bodies[index].bounds);
                    }
                    all.push_back(body.points);
                    if (body.placed)
                        known.push_back(body.points);
                    merged.push_back(body);
                }
                // 하나마다, 만날 수 있는 것 가운데 자리를 모르는 것의 수다. 자기도 센다.
                std::vector<double> stacked(merged.size());
                for (std::size_t index { 0 }; index < stacked.size(); ++index)
                    stacked[index] = merged[index].placed ? 0.0 : 1.0;
                double met { 0.0 };
                const auto stack = [&](const std::size_t earlier, const std::size_t later) {
                    met += std::min(merged[earlier].points, merged[later].points);
                    stacked[earlier] += merged[later].placed ? 0.0 : 1.0;
                    stacked[later] += merged[earlier].placed ? 0.0 : 1.0;
                };
                if (bounded && visit_meetings(list, merged, stack))
                {
                    depth += 1.0 + std::ranges::max(stacked);
                    pairs += met;
                }
                else
                {
                    depth += 1.0 + static_cast<double>(all.size() - known.size());
                    pairs += stacked_pairs(std::move(all)) - stacked_pairs(std::move(known));
                }
            }

            double work { overlaps * overlaps / lottie_overlaps_per_object };
            double folded { overlap_work(pairs, depth) };
            double points { 0.0 };
            double crossings { 0.0 };
            // 앞에서 정말로 가로지른 자리다. 모두 볼록해 한꺼번에 합치면 다시 거칠 걸음이 없다. 자리를 모르는 것은 점의
            // 네제곱을 나누는 수가 뜻하는 만큼, 점의 제곱의 16분의 1로 본다.
            double crossed { 0.0 };
            double loose { 0.0 };
            for (std::size_t index { 0 }; index < steps.size(); ++index)
            {
                const double knots { crossed + loose / 16.0 };
                // 한 번 합친 것을 다시 합칠 때는 하나로 친다.
                if (convex == false && (index > 1 || (index == 1 && joined)) && united[index] != united[index - 1])
                    folded += knots * knots / outline_points_per_element;
                crossed += steps[index].crossed;
                loose += steps[index].met;

                points += steps[index].points;
                // 첫 윤곽은 둘째와 합칠 때 비로소 풀린다. 앞에서 이미 합친 것이 있으면 모두 풀린 것으로 본다.
                const double settled { joined ? crossings + steps[index].crossings : (index > 1 ? crossings : 0.0) };
                crossings += steps[index].crossings;
                if (index == 0)
                    continue;
                const double met { crossings - settled };
                work += (points + settled) * (points + settled) / outline_points_per_element + met * met / outline_crossings_per_element;
            }
            return { .counted = whole ? std::optional<double> { work } : std::nullopt, .folded = folded };
        }

        // offset 항목(`op`)에 적힌 것이다. 크기가 움직이면 가장 큰 것이다 — 넓힐수록 더 많이 얽힌다.
        struct lottie_offset
        {
            float amount { 0.0f };
            float miter { 0.0f };
            SkPaint::Join join { SkPaint::kMiter_Join };
        };

        [[nodiscard]] std::optional<float> read_largest_amount(json_cursor& cursor)
        {
            float largest { 0.0f };
            bool valued { false };
            const auto take_number = [&cursor, &largest] {
                const std::optional<float> number { cursor.number() };
                largest = std::max(largest, std::abs(number.value_or(0.0f)));
                return number.has_value();
            };
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    if (key == "a")
                        return cursor.number().has_value();
                    if (key != "k")
                        return (key == "ix" || key == "l") && cursor.skip_value();
                    if (std::exchange(valued, true))
                        return false;
                    if (cursor.rest().starts_with('[') == false)
                        return take_number();
                    return cursor.each_value([&] {
                        return cursor.each_member([&](const std::string_view part) {
                            if (part != "s" && part != "e")
                                return cursor.skip_value();
                            return cursor.rest().starts_with('[') ? cursor.each_value(take_number) : take_number();
                        });
                    });
                }),
            };
            return known && valued ? std::optional<float> { largest } : std::nullopt;
        }

        [[nodiscard]] std::optional<lottie_offset> read_offset(json_cursor cursor)
        {
            lottie_offset offset {};
            SkPoint miter {};
            bool given[3] {};
            const bool known {
                cursor.each_member([&](const std::string_view key) {
                    if (key == "a")
                    {
                        const std::optional<float> amount { read_largest_amount(cursor) };
                        offset.amount = amount.value_or(0.0f);
                        return amount.has_value() && std::exchange(given[0], true) == false;
                    }
                    if (key == "ml")
                        return read_still_numbers(cursor, false, miter) && std::exchange(given[1], true) == false;
                    if (key == "lj")
                    {
                        const std::optional<float> join { cursor.number() };
                        offset.join = join == 2.0f ? SkPaint::kRound_Join : join == 3.0f ? SkPaint::kBevel_Join : SkPaint::kMiter_Join;
                        return (join == 1.0f || join == 2.0f || join == 3.0f) && std::exchange(given[2], true) == false;
                    }
                    constexpr std::string_view ignored[] { "ty", "nm", "mn", "ix", "cix", "hd", "bm" };
                    return std::ranges::find(ignored, key) != std::end(ignored) && cursor.skip_value();
                }),
            };
            offset.miter = miter.x();
            return known ? std::optional<lottie_offset> { offset } : std::nullopt;
        }

        // 자리를 아는 윤곽을 배열의 좌표로 옮긴 경로다.
        [[nodiscard]] std::optional<SkPath> read_still_path(lottie_outline_list& list, const lottie_outline& outline, const std::size_t home)
        {
            if (outline.position >= list.text.size() || list.spend(lottie_point_checks * static_cast<std::uint64_t>(outline.points)) == false)
                return std::nullopt;
            const std::optional<SkMatrix> transform { outline_transform(list, outline, home) };
            if (transform.has_value() == false)
                return std::nullopt;

            json_cursor cursor { list.text, outline.position };
            std::optional<SkPath> path {};
            if (outline.box)
            {
                path = read_still_box(cursor);
            }
            else if (const std::optional<lottie_vertices> vertices { read_still_vertices(cursor) }; vertices.has_value())
            {
                SkPathBuilder builder {};
                for (std::size_t index { 0 }; index < vertices->points.size(); ++index)
                {
                    const auto [from, leaving, arriving, to] { vertices->curve(index) };
                    if (index == 0)
                        builder.moveTo(from);
                    if (index + 1 == vertices->points.size() && vertices->closed == false)
                        break;
                    if (from == leaving && arriving == to)
                        builder.lineTo(to);
                    else
                        builder.cubicTo(leaving, arriving, to);
                }
                if (vertices->closed)
                    builder.close();
                path = builder.detach();
            }
            if (path.has_value() == false || list.spend(cursor.position - outline.position) == false)
                return std::nullopt;
            SkPath moved { path->makeTransform(*transform) };
            return moved.isFinite() ? std::optional<SkPath> { std::move(moved) } : std::nullopt;
        }

        // offset이 경로 하나를 제 가장자리와 합치는 일이다. 가장자리를 Skottie와 같이 획으로 지어, 경로와 함께 만나는 자리와
        // 포개진 변을 센다. 톱니를 톱니의 틈보다 넓게 두르면 두른 변들이 한 직선에 포개지고, 매끈한 고리는 그렇지 않다. 견주는
        // 상한을 다 쓰면 빈 값이다.
        [[nodiscard]] std::optional<double> widened_work(lottie_outline_list& list, const SkPath& path, const lottie_offset& offset)
        {
            SkPaint paint {};
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(offset.amount * 2.0f);
            paint.setStrokeMiter(offset.miter);
            paint.setStrokeJoin(offset.join);
            std::vector<outline_segment> segments {};
            append_segments(path, 0, segments);
            append_segments(skpathutils::FillPathWithPaint(path, paint), 1, segments);
            const double points { static_cast<double>(segments.size()) };
            const double least { points * points / outline_points_per_element };
            if (least > list.limit)
                return least;
            if (list.spend(lottie_point_checks * segments.size()) == false)
                return std::nullopt;

            double crossings { 0.0 };
            outline_overlaps overlaps { segments };
            const auto count_pair = [&](const outline_segment& one, const outline_segment& other) {
                crossings += segments_touch(one, other) ? 1.0 : 0.0;
                overlaps.add(one, other);
            };
            if (visit_near_segments(segments, list.checks, [&list] { return list.cancelled(); }, count_pair) == false)
                return std::nullopt;
            return least + crossings * crossings / outline_crossings_per_element + overlap_work(overlaps.pairs(), overlaps.depth());
        }

        // 도형 배열에 모인 윤곽과 앞에 적은 칠이 받은 윤곽에 offset을 거는 일이다. `estimated`는 점의 네제곱으로 어림한 것이다.
        //  - 모두 자리를 알면 센 것을 쓴다. 하나라도 모르면 어림이 더 가벼울 때만 센 것을 쓴다.
        //  - 앞의 항목이 모양을 바꾼 것과 합친 것은 바꾸기 전의 윤곽으로 센다.
        [[nodiscard]] double offset_work(lottie_outline_list& list, const lottie_shapes& shapes, const std::size_t position, const double estimated)
        {
            const std::optional<lottie_offset> offset { read_offset({ list.text, position }) };
            const std::size_t count { list.outlines.size() - shapes.first_outline };
            if (offset.has_value() == false || list.spend(lottie_outline_checks * count) == false)
                return estimated;
            // 뒤에 올 칠이 받는 것과, 앞의 칠마다 받는 것이 저마다 다시 걸린다.
            std::vector<double> times(count + 1, 0.0);
            times[0] = 1.0;
            for (const lottie_paint& paint : std::span { list.paints }.subspan(shapes.first_paint))
            {
                times[paint.first - shapes.first_outline] += 1.0;
                times[paint.last - shapes.first_outline] -= 1.0;
            }

            const std::vector<std::size_t> glued { span_of_each(list.glued, shapes.first_outline, count) };
            bool whole { true };
            double counted { 0.0 };
            double used { 0.0 };
            for (std::size_t index { 0 }; index < count && counted <= list.limit;)
            {
                SkPathBuilder builder {};
                double most { 0.0 };
                const std::size_t owner { glued[index] };
                for (; index < count && glued[index] == owner; ++index)
                {
                    const lottie_outline& outline { list.outlines[shapes.first_outline + index] };
                    const std::optional<SkPath> path { read_still_path(list, outline, shapes.group) };
                    if (path.has_value())
                        builder.addPath(*path);
                    whole = whole && path.has_value() && outline.reshaped == false && outline.joined == false;
                    used += times[index];
                    most = std::max(most, used);
                }
                const std::optional<double> work { widened_work(list, builder.detach(), *offset) };
                whole = whole && work.has_value();
                counted += most * work.value_or(0.0);
            }
            return whole ? counted : std::max(estimated, counted);
        }

        // `first`부터의 칠마다 받는 윤곽을 합치는 일이다. 하나라도 세지 못하면 빈 값이고, 상한을 넘으면 거기서 멈춘다.
        [[nodiscard]] std::optional<double> painted_work(lottie_outline_list& list, const std::size_t first)
        {
            double work { 0.0 };
            // 채우기와 획은 흔히 같은 윤곽을 받는다. 바로 앞의 것과 같으면 다시 세지 않는다.
            const lottie_paint* previous { nullptr };
            std::optional<double> counted { 0.0 };
            for (const lottie_paint& paint : std::span { list.paints }.subspan(first))
            {
                if (paint.several == false)
                    continue;
                if (previous == nullptr || previous->first != paint.first || previous->last != paint.last)
                    counted = joined_work(list, paint.first, paint.last, paint.group, false, 1.0).counted;
                if (counted.has_value() == false)
                    return std::nullopt;
                previous = &paint;
                work += *counted;
                if (work > list.limit)
                    break;
            }
            return work;
        }

        // 도형 배열에 더할 항목 하나다.
        struct lottie_shape_item
        {
            unsigned int items { 0 };
            // 경로에 적은 점과, 그 경로가 적힌 자리다.
            double points { 0.0 };
            std::size_t path { no_lottie_position };
            // 항목이 적힌 자리다.
            std::size_t start { no_lottie_position };
            // 별의 꼭짓점이나 repeater의 사본 수다.
            double amount { 0.0 };
            // merge가 이어 붙이지 않고 합치는가, 그 가운데 더하기만 하는 것일 수 있는가다.
            bool joins { false };
            bool unites { false };
            // Skottie가 건너뛸 수 있는가 (`hd`).
            bool hidden { false };
        };

        // 항목 하나를 적은 순서대로 도형 배열에 더한다.
        void add_item(lottie_shapes& shapes, lottie_outline_list& list, const lottie_shape_item& item)
        {
            const unsigned int items { item.items };
            const auto add_outline = [&shapes, &list](const double count, const std::size_t written = no_lottie_position, const bool box = false) {
                add_outlines(shapes.open, { .points = count, .written = count, .ends = 2.0, .each = fourth_power(count), .several = shapes.open.points > 0.0 });
                list.outlines.push_back({ .points = count, .position = written, .box = box, .group = shapes.group });
                shapes.unpainted += count;
            };
            if ((items & lottie_item_path) != 0u)
                add_outline(item.points, item.path);
            if ((items & lottie_item_box) != 0u)
                add_outline(lottie_box_points, item.start, true);
            if ((items & lottie_item_star) != 0u)
                add_outline(2.0 * std::clamp(item.amount, 1.0, maximum_lottie_star_points));
            if ((items & lottie_item_paint) != 0u)
            {
                shapes.drawn += 1.0 + shapes.open.points / lottie_points_per_object;
                // 칠은 그때까지의 윤곽을 모두 받는다. 그 점은 위에서 센다.
                shapes.unpainted = 0.0;
                lottie_outlines painted { shapes.open };
                painted.joined = fourth_power(painted.points);
                add_outlines(shapes.painted, painted);
                list.paints.push_back({ shapes.first_outline, list.outlines.size(), shapes.group, shapes.open.several });
            }

            if ((items & (lottie_item_trim | lottie_item_round | lottie_item_pucker | lottie_item_offset | lottie_item_merge)) != 0u)
                shapes.work += (shapes.open.points + shapes.painted.points) / lottie_points_per_object;
            // 이미 상한을 넘었으면 더 견주지 않는다. 앱이 접었어도 같다.
            const bool walks { (items & (lottie_item_offset | lottie_item_merge)) != 0u && list.walk(list.outlines.size() - shapes.first_outline + list.paints.size() - shapes.first_paint) };
            if ((items & lottie_item_offset) != 0u && walks && shapes.work <= list.limit)
            {
                shapes.work += offset_work(list, shapes, item.start, (shapes.open.each + shapes.painted.each) / lottie_joined_points_per_object);
                // 견주는 상한을 다 썼으면 두른 선이 포개지는지 세지 못했다.
                if (list.checks == 0)
                    shapes.work += unchecked_overlap_work(shapes.open.points + shapes.painted.points);
            }
            const auto mark = [&list](std::size_t& end, bool lottie_outline::* const flag) {
                for (; end < list.outlines.size(); ++end)
                    list.outlines[end].*flag = true;
            };
            if ((items & (lottie_item_trim | lottie_item_round | lottie_item_pucker | lottie_item_offset)) != 0u)
                mark(shapes.reshaped_end, &lottie_outline::reshaped);
            for (lottie_outlines* const outlines : { &shapes.open, &shapes.painted })
            {
                if ((items & (lottie_item_round | lottie_item_offset)) != 0u)
                    grow_outlines(*outlines, outlines->written);
                if ((items & lottie_item_pucker) != 0u)
                {
                    grow_outlines(*outlines, outlines->ends);
                    outlines->ends *= 2.0;
                }
                if ((items & lottie_item_merge) != 0u)
                {
                    const double joined { outlines == &shapes.open ? fourth_power(outlines->points) : outlines->joined };
                    if (item.joins && outlines->several && walks && shapes.work <= list.limit)
                    {
                        const double growth { outlines->written > 0.0 ? std::max(outlines->points / outlines->written, 1.0) : 1.0 };
                        const lottie_join join { outlines == &shapes.open ? joined_work(list, shapes.first_outline, list.outlines.size(), shapes.group, item.unites, growth) : lottie_join { .counted = painted_work(list, shapes.first_paint) } };
                        const double estimated { joined / lottie_joined_points_per_object };
                        // 견주는 상한을 다 썼으면 포개진 짝을 센 데까지만 안다. 모든 선이 포개진 것으로 본다.
                        const double folded { list.checks == 0 ? unchecked_overlap_work(outlines->points) : join.folded };
                        shapes.work += std::max(std::min(estimated, join.counted.value_or(estimated)), folded);
                    }
                    // 숨긴 merge는 일만 센다. 합친 것으로 적으면 뒤의 진짜 merge가 합칠 것이 없어 보인다.
                    if (item.hidden)
                        continue;
                    outlines->each = joined;
                    outlines->several = false;
                }
            }
            if ((items & lottie_item_merge) != 0u && item.hidden == false)
            {
                if (item.joins)
                    mark(shapes.joined_end, &lottie_outline::joined);
                list.bind(item.joins ? list.united : list.glued, shapes.first_outline);
                // 이제 칠마다 윤곽이 하나다.
                list.paints.resize(shapes.first_paint);
            }
            if ((items & lottie_item_repeater) != 0u)
                shapes.drawn *= std::clamp(item.amount + 0.5, 1.0, maximum_lottie_copies);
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

        // 효과가 그리기에 더하는 색 표의 수다. 값에 따라 덜 쓰기도 하지만 많은 쪽으로 센다.
        [[nodiscard]] std::size_t effect_tables(const std::string_view name) noexcept
        {
            if (name == "ADBE Pro Levels2")
                return 2;
            return name == "ADBE Easy Levels2" || name == "ADBE Tritone" || name == "CC Toner" ? 1 : 0;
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
                // 효과의 값 목록, 그 첫 값과 나머지 값, 첫 값이 든 것(`v`)이다.
                properties,
                first_property,
                property,
                first_value,
                styles,
                style,
                shapes,
                shape,
                // 도형 항목의 수 하나(별의 `pt`, repeater의 `c`)와 그 키프레임이다.
                amount,
                masks,
                mask,
                // 글 레이어의 글(`t`)과 그 문서(`d`), 애니메이터(`a`)의 목록과 하나와 그 값이다.
                text,
                text_document,
                animators,
                animator,
                animator_values,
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
                // 단위 하나를 여는 객체인가, 그 가운데 `assets`의 원소인가. 닫을 때 바깥 단위로 돌아간다.
                bool unit_root { false };
                bool asset { false };
                std::size_t outer_unit { 0 };
                std::size_t outer_base { 0 };
                // 지금까지 연 자식 객체의 수다 (`properties`).
                std::size_t children { 0 };
                // `layer`의 이음과, 번호나 부모를 정수 하나로 읽지 못했는가. 배열까지 올라간다.
                lottie_layer_link link {};
                bool tangled { false };
                // `effect`가 그리는 것이 없는 조절 값인가 (형이 5이고 이름이 조절 값의 것).
                bool control_type { false };
                bool control_name { false };
                bool drawn_effect { false };
                // `effect`와 `style`이 놓일 자리를 밖으로 넓히는가와, `layer`에 건 그런 것의 수다.
                bool spreads { false };
                std::size_t spread_count { 0 };
                // `text`의 가장 긴 글의 글자 수와, 글자마다 흐리는가다. 레이어까지 올라간다.
                std::size_t letters { 0 };
                bool blurred { false };
                // `effect`가 더하는 색 표, 셰이더가 읽는 그림과 레이어의 수, 그리고 그 효과의 이름이다.
                std::size_t tables { 0 };
                std::size_t shader_children { 0 };
                bool shader { false };
                bool displacement { false };
                json_integer displaced {};
                // 이 안에 적은 경로의 점과, `amount`에서 읽은 가장 큰 수다. 도형 항목과 마스크까지 올라간다.
                double points { 0.0 };
                double amount { 0.0 };
                // 이것을 연 자리와, `shape`나 `mask`가 품은 경로의 값이 적힌 자리다. 경로를 거듭 적으면 자리를 모르는 것이다.
                std::size_t start { 0 };
                std::size_t path { no_lottie_position };
                bool path_repeated { false };
                // `shape`의 항목, merge가 합치는가와 더하기만 하는 것일 수 있는가, 숨긴 것일 수 있는가, 그리고 도형 배열이나 묶음에
                // 모인 것이다.
                unsigned int items { 0 };
                bool joins { false };
                bool unites { false };
                bool hidden { false };
                lottie_shapes shapes {};
                // `masks`의 마스크를 합치지 않고 하나씩 그리는가.
                bool separate { false };
            };

            std::vector<json_frame> stack {};
            std::vector<lottie_layer_link> layers {};
            lottie_outline_list outlines { .text = text, .limit = static_cast<double>(structure.object_limit), .options = &options };
            // 지금 든 단위와, 그 단위 밖에서 연 것의 수다.
            std::size_t current { 0 };
            std::size_t base { 0 };
            const auto role_of = [&stack](const bool object) {
                if (stack.empty())
                    return json_role::other;
                const json_frame& parent { stack.back() };
                if (parent.role == json_role::amount || parent.role == json_role::text_document)
                    return parent.role;
                if (object)
                {
                    switch (parent.role)
                    {
                    case json_role::shape:
                        return parent.key == "pt" || parent.key == "c" ? json_role::amount : json_role::other;
                    case json_role::masks:
                        return json_role::mask;
                    case json_role::layers:
                        return json_role::layer;
                    case json_role::effects:
                        return json_role::effect;
                    case json_role::styles:
                        return json_role::style;
                    case json_role::shapes:
                        return json_role::shape;
                    case json_role::properties:
                        return parent.children == 0 ? json_role::first_property : json_role::property;
                    case json_role::first_property:
                        return parent.key == "v" ? json_role::first_value : json_role::other;
                    case json_role::layer:
                        return parent.key == "t" ? json_role::text : json_role::other;
                    case json_role::text:
                        return parent.key == "d" ? json_role::text_document : json_role::other;
                    case json_role::animators:
                        return json_role::animator;
                    case json_role::animator:
                        return parent.key == "a" ? json_role::animator_values : json_role::other;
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
                if (parent.role == json_role::layer && parent.key == "masksProperties")
                    return json_role::masks;
                if (parent.role == json_role::effect && parent.key == "ef")
                    return json_role::properties;
                if (parent.role == json_role::text && parent.key == "a")
                    return json_role::animators;
                return parent.role == json_role::layer && parent.key == "sy" ? json_role::styles : json_role::other;
            };
            // 배열 하나의 레이어가 서로를 부르는 자리를 단위에 더한다. 번호가 겹치면 Skottie처럼 뒤의 것이다.
            //  - 자기를 가리키는 displacement map은 Skottie가 비워 둔다. 여럿이 도는 것은 순환으로 거절된다.
            //  - 부르는 것은 상대의 내용이라, 상대가 쓰는 매트까지 이어지지는 않는다.
            const auto link_layers = [&structure](const std::span<const lottie_layer_link> links, const std::size_t container, const std::size_t depth) {
                std::unordered_map<int, std::size_t> units {};
                for (const lottie_layer_link& link : links)
                    if (link.index.has_value() && *link.index >= 0)
                        units.insert_or_assign(*link.index, link.unit);
                const lottie_layer_link* previous { nullptr };
                for (const lottie_layer_link& link : links)
                {
                    for (const int displacement : link.displacements)
                        if (const auto found { units.find(displacement) }; found != units.end() && found->second != link.unit)
                            structure.units[link.unit].references.push_back({ 1 + link.wraps, found->second, true });
                    const int before { previous != nullptr ? previous->index.value_or(-1) : -1 };
                    const int matte { link.matte.value_or(-1) };
                    if (const auto found { units.find(matte < 0 ? before : matte) }; link.matted && found != units.end())
                        structure.units[container].references.push_back({ depth + 1, found->second, true });
                    previous = &link;
                }
            };
            // 맨 위의 객체나 배열을 닫고 그 깊이를 바깥에 넘긴다. 단위를 연 객체의 깊이는 그 단위의 것이다.
            const auto close = [&stack, &layers, &outlines, &structure, &current, &base, &link_layers] {
                json_frame frame { std::move(stack.back()) };
                stack.pop_back();
                lottie_unit& unit { structure.units[current] };
                // 셈이 넘쳐 수가 아니게 된 것도 상한을 넘은 것이다.
                const auto count_work = [&unit, limit = structure.object_limit](const double work) {
                    unit.objects += work <= static_cast<double>(limit) ? static_cast<std::uint64_t>(work) : limit + 1;
                };
                // 묶음의 윤곽과 칠은 바깥 배열의 뒤에 오는 항목도 받는다.
                const auto add_group = [](lottie_shapes& shapes, const lottie_shapes& group) {
                    const bool several { shapes.open.points > 0.0 && group.open.points > 0.0 };
                    add_outlines(shapes.open, group.open);
                    shapes.open.several = shapes.open.several || several;
                    add_outlines(shapes.painted, group.painted);
                    shapes.drawn += group.drawn;
                    shapes.unpainted += group.unpainted;
                    shapes.work += group.work;
                };
                if (frame.role == json_role::layer)
                {
                    frame.link.unit = current;
                    frame.link.wraps = frame.wraps;
                    unit.tables = frame.tables;
                    const double spreads { static_cast<double>(frame.spread_count) };
                    count_work(spreads * spreads * spreads * lottie_spread_objects);
                    // 글은 레이어를 지을 때마다 글자의 수만큼 모양을 잡는다. 글자마다 흐리면 그 값이 훨씬 크다.
                    count_work(static_cast<double>(frame.letters) * (frame.blurred ? lottie_spread_objects / lottie_letters_per_spread : 1.0 / lottie_letters_per_object));
                    layers.push_back(std::move(frame.link));
                    stack.back().tangled = stack.back().tangled || frame.tangled;
                }
                else if (frame.role == json_role::layers)
                {
                    const std::span<const lottie_layer_link> links { std::span { layers }.subspan(frame.first_layer) };
                    // 변환은 레이어를 짓는 자리에서 따라가므로 레이어 한 단 아래에 선다.
                    if (const std::size_t chain { longest_parent_chain(links, frame.tangled) }; chain > 0)
                        frame.below = std::max(frame.below, 1 + chain);
                    link_layers(links, current, stack.size() - base + 1);
                    layers.resize(frame.first_layer);
                }
                else if (frame.role == json_role::effect && (frame.drawn_effect || frame.control_type == false || frame.control_name == false))
                {
                    json_frame& layer { stack[stack.size() - 2] };
                    layer.wraps += lottie_effect_depth;
                    layer.tables += frame.tables;
                    layer.spread_count += frame.spreads ? 1 : 0;
                    if (frame.displacement && frame.displaced.value.has_value())
                        layer.link.displacements.push_back(*frame.displaced.value);
                    // 다른 효과의 첫 값은 번호가 아니라 흔히 실수다.
                    structure.unreadable = structure.unreadable || (frame.displacement && frame.displaced.uncertain);
                    structure.crowded_shader = structure.crowded_shader || (frame.shader && frame.shader_children > maximum_lottie_shader_children);
                }
                else if (frame.role == json_role::style)
                {
                    json_frame& layer { stack[stack.size() - 2] };
                    layer.wraps += lottie_effect_depth;
                    layer.spread_count += frame.spreads ? 1 : 0;
                }
                else if (frame.role == json_role::shape)
                {
                    add_group(stack.back().shapes, frame.shapes);
                    // 이 배열을 감싼 항목과 그 안에서 지금까지 겹친 것이 깊이 상한을 넘으면 문서는 깊이로 거절된다. 윤곽을 더 견주지
                    // 않는다 — 항목마다 앞의 칠을 모두 도는 일이 문서의 크기에 비례한다.
                    if (stack.back().wraps + stack.back().below >= maximum_lottie_depth)
                        stack.back().shapes.work = std::numeric_limits<double>::max();
                    add_item(stack.back().shapes, outlines, { .items = frame.items, .points = frame.points, .path = frame.path_repeated ? no_lottie_position : frame.path, .start = frame.start, .amount = frame.amount, .joins = frame.joins, .unites = frame.unites, .hidden = frame.hidden });
                    if ((frame.items & lottie_item_transform) != 0u)
                    {
                        lottie_group& group { outlines.groups[stack.back().shapes.group] };
                        group.transform = group.transformed ? std::nullopt : read_group_transform({ outlines.text, frame.start });
                        group.transformed = true;
                    }
                }
                else if (frame.role == json_role::shapes)
                {
                    // 한 묶음에 `it`을 거듭 적으면 어느 것이 그려질지 따지지 않고 모두 센다.
                    if (stack.back().role == json_role::shape)
                    {
                        add_group(stack.back().shapes, frame.shapes);
                        // 윤곽이 없는 묶음의 변환은 쓸 데가 없다.
                        if (outlines.outlines.size() == frame.shapes.first_outline)
                            outlines.forget(frame.shapes);
                    }
                    else
                    {
                        count_work(frame.shapes.drawn + frame.shapes.work + frame.shapes.unpainted / lottie_points_per_object);
                        // 바깥 배열이 없는 것을 닫으면 그 윤곽을 더 견줄 일이 없다.
                        outlines.forget(frame.shapes);
                    }
                }
                else if (frame.role == json_role::mask)
                {
                    add_item(stack.back().shapes, outlines, { .items = lottie_item_path, .points = frame.points, .path = frame.path_repeated ? no_lottie_position : frame.path });
                    stack.back().separate = stack.back().separate || separates_masks({ outlines.text, frame.start });
                    // 마스크마다 제 윤곽을 따로 흐린다. 이어지지 않아 수에 비례한다.
                    if (frame.blurred)
                        count_work(lottie_spread_objects);
                }
                else if (frame.role == json_role::masks)
                {
                    // 마스크가 여럿이면 merge처럼 합친다. 어떻게 합치는지는 가리지 않고 더하기로 본다.
                    add_item(frame.shapes, outlines, { .items = lottie_item_merge, .joins = frame.separate == false, .unites = true });
                    count_work(frame.shapes.work);
                    outlines.forget(frame.shapes);
                }
                else if (frame.role == json_role::text || frame.role == json_role::text_document || frame.role == json_role::animators || frame.role == json_role::animator || frame.role == json_role::animator_values)
                {
                    stack.back().letters = std::max(stack.back().letters, frame.letters);
                    stack.back().blurred = stack.back().blurred || frame.blurred;
                }
                if (stack.empty() == false && frame.role != json_role::shape && frame.role != json_role::mask)
                {
                    json_frame& outer { stack.back() };
                    const bool vertices { frame.object == false && outer.object && outer.key == "v" };
                    outer.points = std::max({ outer.points, frame.points, vertices ? static_cast<double>(frame.children) : 0.0 });
                    if (frame.role == json_role::amount)
                        outer.amount = std::max(outer.amount, frame.amount);
                }
                // 감싸는 것은 이 안에서 부른 precomp도 감싼다.
                if (frame.wraps > 0)
                    for (std::size_t index { frame.first_reference }; index < unit.references.size(); ++index)
                        unit.references[index].depth += frame.wraps;
                const std::size_t depth { 1 + frame.wraps + frame.below };
                if (frame.unit_root)
                {
                    unit.depth = std::max(unit.depth, depth);
                    current = frame.outer_unit;
                    base = frame.outer_base;
                }
                else
                {
                    stack.back().below = std::max(stack.back().below, depth);
                }
            };
            // 어느 정수로 읽히는지 알 수 없는 수가 있으면 문서를 거절한다.
            const auto read_integer = [&text, &structure](const std::size_t position) {
                const json_integer number { read_json_integer(text, position) };
                structure.unreadable = structure.unreadable || number.uncertain;
                return number.value;
            };
            const auto unreadable = [&structure] {
                structure.unreadable = true;
                return false;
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
                const char character { text[position++] };
                if (character == '"')
                {
                    std::optional<std::string> read { read_json_string(text, position) };
                    if (read.has_value() == false)
                        return unreadable();
                    if (stack.empty() || stack.back().object == false)
                        continue;
                    std::string& value { *read };
                    if (stack.back().role == json_role::shape && stack.back().expects_key == false && stack.back().key == "ty")
                    {
                        if (shape_modifier(value))
                            ++stack[stack.size() - 2].wraps;
                        stack.back().items |= item_of(value);
                    }
                    if (stack.back().role == json_role::text_document && stack.back().expects_key == false && stack.back().key == "t")
                    {
                        // UTF-8에서 앞 바이트를 뒤따르는 바이트(`10xxxxxx`)는 글자의 시작이 아니다.
                        const auto letters { std::ranges::count_if(value, [](const char byte) { return (static_cast<unsigned char>(byte) & 0xc0u) != 0x80u; }) };
                        stack.back().letters = std::max(stack.back().letters, static_cast<std::size_t>(letters));
                    }
                    if (stack.back().role == json_role::effect && stack.back().expects_key == false && stack.back().key == "mn")
                    {
                        json_frame& effect { stack.back() };
                        (effect_control(value) ? effect.control_name : effect.drawn_effect) = true;
                        effect.tables = std::max(effect.tables, effect_tables(value));
                        effect.spreads = effect.spreads || value == "ADBE Gaussian Blur 2" || value == "ADBE Motion Blur" || value == "ADBE Drop Shadow";
                        effect.shader = effect.shader || value == "SkSL Shader";
                        effect.displacement = effect.displacement || value == "ADBE Displacement Map";
                    }
                    // 값을 문서의 다른 자리(`slots`)에서 가져온다. 그 값을 찾아가지 않고 가장 큰 것으로 본다. 경로면 문서가
                    // 담을 수 있는 만큼의 점(`[0,0],`)이다.
                    if (stack.back().expects_key && value == "sid")
                    {
                        stack.back().amount = std::numeric_limits<double>::max();
                        stack.back().points = static_cast<double>(text.size()) / 6.0;
                    }
                    if (stack.back().expects_key)
                        stack.back().key = std::move(value);
                    else if (stack.back().key == "refId" && ++references > structure.object_limit)
                        return false;
                    else if (stack.back().key == "refId")
                        structure.units[current].references.push_back({ stack.size() - base, name_index(structure, std::move(value)), false });
                    else if (stack.back().key == "id" && stack.back().asset)
                        structure.definitions[name_index(structure, std::move(value))].push_back(current);
                }
                else if (character == '{' || character == '[')
                {
                    const bool object { character == '{' };
                    const bool asset { object && stack.size() == 2 && stack[0].key == "assets" && stack[1].object == false };
                    json_frame frame { .object = object, .expects_key = object, .role = role_of(object), .first_layer = layers.size(), .unit_root = stack.empty(), .asset = asset, .outer_unit = current, .outer_base = base, .start = position - 1 };
                    if (stack.empty() == false)
                    {
                        json_frame& outer { stack.back() };
                        ++outer.children;
                        if ((outer.role == json_role::shape && outer.key == "ks") || (outer.role == json_role::mask && outer.key == "pt"))
                        {
                            outer.path_repeated = outer.path != no_lottie_position;
                            outer.path = frame.start;
                        }
                    }
                    if (frame.role == json_role::shapes || frame.role == json_role::masks)
                    {
                        const std::size_t group { outlines.groups.size() };
                        const bool nested { frame.role == json_role::shapes && stack.back().role == json_role::shape };
                        frame.shapes.first_outline = outlines.outlines.size();
                        frame.shapes.joined_end = outlines.outlines.size();
                        frame.shapes.reshaped_end = outlines.outlines.size();
                        frame.shapes.first_paint = outlines.paints.size();
                        frame.shapes.group = group;
                        outlines.groups.push_back({ .outer = nested ? stack[stack.size() - 2].shapes.group : group });
                    }
                    if (asset || frame.role == json_role::layer)
                    {
                        const std::size_t unit { structure.units.size() };
                        if (asset == false)
                            structure.units[current].references.push_back({ stack.size() - base, unit, true });
                        structure.units.emplace_back();
                        frame.unit_root = true;
                        current = unit;
                        base = stack.size();
                    }
                    frame.first_reference = structure.units[current].references.size();
                    stack.push_back(std::move(frame));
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
                    if (outlines.abandoned)
                        return false;
                }
                else if ((character == ':' || character == ',') && stack.empty() == false && stack.back().object)
                {
                    json_frame& frame { stack.back() };
                    frame.expects_key = character == ',';
                    if (character == ':' && frame.role == json_role::layer && (frame.key == "ind" || frame.key == "parent"))
                    {
                        const bool own { frame.key == "ind" };
                        std::optional<int>& number { own ? frame.link.index : frame.link.parent };
                        const std::optional<int> value { read_integer(position) };
                        // 읽지 못했거나 거듭 적은 부모도 부모를 적은 레이어로 센다. 읽지 못한 자기 번호는 번호가 없는 것이다.
                        // 아무 번호나 주면 그 번호를 진짜로 쓰는 레이어를 가린다.
                        frame.tangled = frame.tangled || number.has_value() || value.has_value() == false;
                        number = own ? value : std::optional<int> { value.value_or(0) };
                    }
                    else if (character == ':' && frame.role == json_role::layer && frame.key == "tt")
                    {
                        frame.link.matted = read_integer(position).value_or(0) != 0;
                    }
                    else if (character == ':' && frame.role == json_role::layer && frame.key == "tp")
                    {
                        frame.link.matte = read_integer(position);
                    }
                    else if (character == ':' && frame.role == json_role::effect && frame.key == "ty")
                    {
                        const std::optional<int> type { read_integer(position) };
                        (type == 5 ? frame.control_type : frame.drawn_effect) = true;
                        // 이름 없이 번호만 적은 tritone이다.
                        if (type == 23)
                            frame.tables = std::max<std::size_t>(frame.tables, 1);
                        // 그림자와 흐림이다. 이름이 있어도 Skottie가 모르는 이름이면 번호로 고른다.
                        frame.spreads = frame.spreads || type == 25 || type == 29;
                    }
                    else if (character == ':' && frame.role == json_role::style && frame.key == "ty")
                    {
                        // 그림자와 바깥 빛이다. 안쪽 그림자와 안쪽 빛은 레이어의 모양으로 잘려 자리가 넓어지지 않는다.
                        const std::optional<int> type { read_integer(position) };
                        frame.spreads = frame.spreads || type == 1 || type == 3;
                    }
                    else if (character == ':' && (frame.role == json_role::property || frame.role == json_role::first_property) && frame.key == "ty")
                    {
                        // 셰이더에 넘기는 그림(98)과 레이어 자신(99)이다.
                        if (const std::optional<int> type { read_integer(position) }; type == 98 || type == 99)
                            ++stack[stack.size() - 3].shader_children;
                    }
                    else if (character == ':' && ((frame.role == json_role::mask && frame.key == "f") || (frame.role == json_role::animator_values && frame.key == "bl")))
                    {
                        frame.blurred = frame.blurred || blurs({ text, position });
                    }
                    else if (character == ':' && frame.role == json_role::shape && frame.key == "mm")
                    {
                        const std::optional<int> mode { read_integer(position) };
                        frame.joins = frame.joins || mode != 1;
                        frame.unites = frame.unites || mode.value_or(2) == 2;
                    }
                    else if (character == ':' && frame.role == json_role::shape && frame.key == "hd")
                    {
                        // 값을 읽는 법을 따지지 않고 `false`가 아니면 숨긴 것일 수 있다고 본다.
                        frame.hidden = frame.hidden || json_cursor { text, position }.take("false") == false;
                    }
                    else if (character == ':' && frame.role == json_role::shape && (frame.key == "pt" || frame.key == "c"))
                    {
                        frame.amount = std::max(frame.amount, read_json_number(text, position).value_or(0.0));
                    }
                    else if (character == ':' && frame.role == json_role::amount && (frame.key == "k" || frame.key == "s" || frame.key == "e"))
                    {
                        frame.amount = std::max(frame.amount, read_json_number(text, position).value_or(0.0));
                    }
                    else if (character == ':' && frame.role == json_role::amount && frame.key == "y")
                    {
                        // 키프레임 사이의 곡선이 양 끝의 값을 넘어선다.
                        const double overshoot { read_json_number(text, position).value_or(0.0) };
                        if (overshoot < 0.0 || overshoot > 1.0)
                            frame.amount = std::numeric_limits<double>::max();
                    }
                    else if (character == ':' && frame.role == json_role::first_value && frame.key == "k")
                    {
                        stack[stack.size() - 4].displaced = read_json_integer(text, position);
                    }
                }
                else if (character != ',' && character != ':' && character != ' ' && character != '\t' && character != '\r' && character != '\n')
                {
                    const std::size_t start { position - 1 };
                    position = std::min(text.find_first_of(",:[]{}\" \t\r\n", position), text.size());
                    if (plain_json_value(text.substr(start, position - start)) == false)
                        return unreadable();
                }
            }
            while (stack.empty() == false)
                close();
            return structure.unreadable == false;
        }

        // 부르는 것을 펼친 객체 수와 깊이가 상한 안이면, 그리기 하나에 모일 수 있는 색 표의 수다. 상한을
        // 넘거나 자기를 다시 부르면 빈 값이다.
        [[nodiscard]] std::optional<std::size_t> measure_expansion(const lottie_structure& structure)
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
                std::size_t tables { 0 };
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
                for (const lottie_reference& reference : structure.units[index].references)
                    visit_target(reference.layer ? reference.target : unit_count + reference.target, reference.depth);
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
                        return std::nullopt;
                    continue;
                }
                pending.pop_back();
                if (own.state == visit::done)
                    continue;
                own.state = visit::done;

                // 색 효과는 부르는 것의 그리기까지 내려간다. 나란한 것끼리는 모이지 않는다.
                for_each_target(index, [&measured, &own](const std::size_t target, const std::size_t) { own.tables = std::max(own.tables, measured[target].tables); });
                if (index >= unit_count)
                {
                    for_each_target(index, [&measured, &own](const std::size_t target, const std::size_t) {
                        own.objects = std::max(own.objects, measured[target].objects);
                        own.depth = std::max(own.depth, measured[target].depth);
                    });
                    continue;
                }
                own.tables += structure.units[index].tables;
                own.objects = structure.units[index].objects;
                own.depth = structure.units[index].depth;
                for_each_target(index, [&measured, &own, limit = structure.object_limit](const std::size_t target, const std::size_t site) {
                    own.objects = std::min(own.objects + measured[target].objects, limit + 1);
                    own.depth = std::max(own.depth, site + measured[target].depth);
                });
                if (own.objects > structure.object_limit || own.depth > maximum_lottie_depth)
                    return std::nullopt;
            }
            return measured.front().tables;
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
            const std::optional<std::size_t> tables { scan_lottie(text, options, structure) ? measure_expansion(structure) : std::nullopt };
            // 장면을 짓기 **전에** 묻는다. 짓는 것이 이 함수에서 가장 긴 걸음이다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            if (structure.unreadable)
            {
                error = make_error(image_decode_error_kind::unsupported_format, u8"The data is not a Lottie animation, or holds text or numbers that readers disagree on.");
                return {};
            }
            if (tables.has_value() == false)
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

            ui_lottie result { image_access::lottie(std::make_shared<const skottie_scene>(std::move(animation), *tables, structure.crowded_shader), size.width, size.height, duration, frame_rate) };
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
