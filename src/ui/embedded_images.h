#pragma once

#include "ui/image_source.h"

#include "include/codec/SkCodec.h"
#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"
#include "include/core/SkTypeface.h"
#include "modules/skresources/include/SkResources.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string_view>
#include <utility>

// SVG와 Lottie가 `data:` URI로 품은 그림을 여는 자리다 (docs/vector-image-design.md).
//
// Skia의 `DataURIResourceProviderProxy`에 그림을 맡기면 머리에 적힌 크기 그대로 펴서, 작은 문서
// 하나가 수 GB를 잡게 한다. 그래서 그림은 여기서 머리를 먼저 보고 픽셀 상한을 건 뒤에 편다.
// SVG·Lottie를 켠 구성의 파일만 이 header를 끌어온다 (skresources를 링크한다).
namespace luil {
    namespace image_input {
        // 움직이는 내장 그림 하나가 들 수 있는 장 수다.
        //
        // Skia의 장 재생기는 뒤쪽 장을 청하면 필요한 앞 장을 재귀로 풀 수 있어, 픽셀이 작아도 장이
        // 끝없이 많은 그림은 stack을 다 쓴다. 장을 모두 들고 있는 쪽(Lottie)에만 건다.
        inline constexpr int maximum_embedded_frames { 1024 };
        // 그림을 청하며 건네받는 URI의 바이트를 모두 더한 상한이다.
        //
        // SVG는 그릴 때마다 청하고, 청할 때마다 URI를 처음부터 훑는다 (길이, 표식, hash). 긴 URI를 여러 번 부르는 문서는
        // 그 곱만큼 걸린다. Skia가 건네는 pointer가 언제까지 사는지는 약속되어 있지 않아 pointer로 알아보지 않는다.
        inline constexpr std::uint64_t maximum_embedded_uri_bytes { std::uint64_t { 2 } << 30 };

        class embedded_image_provider final : public skresources::ResourceProvider
        {
        public:
            // `holds_every_frame`: 움직이는 그림의 장을 재생하며 모두 들고 있는가. 참이면 장 수를 곱해
            // 셈한다. SVG는 첫 장만 그리므로 거짓이다.
            embedded_image_provider(sk_sp<SkFontMgr> fonts, const image_decode_options& options, const bool holds_every_frame)
                : fonts_ { skresources::DataURIResourceProviderProxy::Make(nullptr, skresources::ImageDecodeStrategy::kPreDecode, std::move(fonts)) }
                , options_ { options }
                , holds_every_frame_ { holds_every_frame }
            {
            }

            // `data:image/...;base64,`만 연다. 파일과 네트워크 경로는 null이라 그려지지 않는다.
            //  - 상한을 넘거나 접히면 null을 주고 까닭을 `failure()`에 남긴다. Skia는 그림이 빠진 채
            //    성공하므로 부른 쪽이 그 값을 보고 문서를 통째로 거절해야 한다.
            [[nodiscard]] sk_sp<skresources::ImageAsset> loadImageAsset(const char[], const char resource_name[], const char[]) const override
            {
                constexpr std::string_view prefix { "data:image/" };
                constexpr std::string_view mark { ";base64," };
                // 거절한 뒤에도 Skia는 남은 그림을 청한다. URI를 훑기 전에 돌려보낸다.
                if (failure_.empty() == false)
                    return nullptr;
                const std::string_view uri { resource_name };
                asked_bytes_ += uri.size();
                if (asked_bytes_ > maximum_embedded_uri_bytes)
                {
                    failure_ = make_error(image_decode_error_kind::unsupported_format, u8"The document asks for its embedded data too many times for its length (the decode limit is 2 GiB in total).");
                    return nullptr;
                }
                if (uri.starts_with(prefix) == false)
                    return nullptr;
                const std::size_t found { uri.find(mark, prefix.size()) };
                if (found == std::string_view::npos)
                    return nullptr;
                if (decode_cancelled(options_))
                {
                    failure_ = cancelled_error();
                    return nullptr;
                }

                // SVG는 그릴 때마다 청한다. 같은 URI는 한 번만 펴고 합에도 한 번만 넣는다. URI가 수 MiB라
                // 글을 복사해 두지 않고 길이와 hash로 알아본다.
                const std::pair<std::size_t, std::size_t> key { uri.size(), std::hash<std::string_view> {}(uri) };
                if (const auto known { assets_.find(key) }; known != assets_.end())
                    return known->second;
                sk_sp<skresources::ImageAsset> asset { make_asset(decode_base64(uri.substr(found + mark.size()))) };
                assets_.emplace(key, asset);
                return asset;
            }

            [[nodiscard]] sk_sp<SkTypeface> loadTypeface(const char name[], const char url[]) const override
            {
                return fonts_->loadTypeface(name, url);
            }

            [[nodiscard]] const image_decode_error& failure() const noexcept
            {
                return failure_;
            }

        private:
            [[nodiscard]] static int base64_value(const char character) noexcept
            {
                if (character >= 'A' && character <= 'Z')
                    return character - 'A';
                if (character >= 'a' && character <= 'z')
                    return character - 'a' + 26;
                if (character >= '0' && character <= '9')
                    return character - '0' + 52;
                if (character == '+')
                    return 62;
                return character == '/' ? 63 : -1;
            }

            // 빈칸과 줄바꿈은 건너뛴다 (편집기가 긴 base64를 줄로 나눠 적는다). 알파벳 밖의 글자가
            // 있으면 null이다.
            [[nodiscard]] static sk_sp<SkData> decode_base64(const std::string_view text)
            {
                const sk_sp<SkData> data { SkData::MakeUninitialized(text.size() / 4 * 3 + 3) };
                auto* const output { static_cast<std::uint8_t*>(data->writable_data()) };
                std::size_t length { 0 };
                std::uint32_t buffer { 0 };
                int bits { 0 };
                std::size_t index { 0 };
                for (; index < text.size() && text[index] != '='; ++index)
                {
                    if (static_cast<unsigned char>(text[index]) <= ' ')
                        continue;
                    const int value { base64_value(text[index]) };
                    if (value < 0)
                        return nullptr;
                    buffer = (buffer << 6) | static_cast<std::uint32_t>(value);
                    bits += 6;
                    if (bits >= 8)
                    {
                        bits -= 8;
                        output[length++] = static_cast<std::uint8_t>(buffer >> bits);
                    }
                }
                for (; index < text.size(); ++index)
                    if (text[index] != '=' && static_cast<unsigned char>(text[index]) > ' ')
                        return nullptr;
                if (length == 0)
                    return nullptr;
                return data->shareSubset(0, length);
            }

            // 머리만 읽어 상한을 본 뒤 같은 코덱으로 편다. 읽지 못하는 그림은 그리지 않을 뿐 실패가
            // 아니다.
            [[nodiscard]] sk_sp<skresources::ImageAsset> make_asset(sk_sp<SkData> data) const
            {
                if (data == nullptr)
                    return nullptr;
                std::unique_ptr<SkCodec> codec { SkCodec::MakeFromData(std::move(data)) };
                if (codec == nullptr)
                    return nullptr;
                const SkISize size { codec->dimensions() };
                if (size.width() <= 0 || size.height() <= 0)
                    return nullptr;
                const std::uint64_t width { static_cast<std::uint64_t>(size.width()) };
                const std::uint64_t height { static_cast<std::uint64_t>(size.height()) };
                image_decode_error refused {};
                if (check_source_pixels(width, height, options_, refused) == false)
                {
                    failure_ = std::move(refused);
                    return nullptr;
                }
                const int frames { holds_every_frame_ ? codec->getFrameCount() : 1 };
                if (frames > maximum_embedded_frames)
                {
                    failure_ = make_error(image_decode_error_kind::animation_too_large, u8"An animated image embedded in the document has more than 1024 frames.");
                    return nullptr;
                }
                // 그림 하나씩만 보면 상한 바로 아래의 그림을 여러 장 담아 넘긴다. 문서가 함께 들고
                // 있는 픽셀에 같은 상한을 건다.
                const std::uint64_t pixels { width * height };
                const std::uint64_t held { static_cast<std::uint64_t>(frames > 0 ? frames : 1) };
                if (held > (source_pixel_limit(options_) - used_pixels_) / pixels)
                {
                    failure_ = make_error(image_decode_error_kind::too_many_pixels, u8"The images embedded in the document are together larger than the max_source_pixels decode limit.");
                    return nullptr;
                }
                used_pixels_ += held * pixels;
                return skresources::MultiFrameImageAsset::Make(std::move(codec), skresources::ImageDecodeStrategy::kPreDecode);
            }

            sk_sp<skresources::ResourceProvider> fonts_ {};
            image_decode_options options_ {};
            bool holds_every_frame_ { false };
            mutable std::map<std::pair<std::size_t, std::size_t>, sk_sp<skresources::ImageAsset>> assets_ {};
            mutable std::uint64_t used_pixels_ { 0 };
            mutable std::uint64_t asked_bytes_ { 0 };
            mutable image_decode_error failure_ {};
        };
    }
}
