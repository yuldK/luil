#include "luil/ui/image_decode.h"

#include "ui/image_backing.h"
#include "ui/image_codecs.h"
#include "ui/image_resample.h"
#include "ui/image_source.h"

#include "include/codec/SkCodec.h"
#include "include/codec/SkEncodedOrigin.h"
#include "include/core/SkAlphaType.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkColorType.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <new>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace luil {
    namespace {
        // 파일·바이트를 받아 코덱에 물릴 바이트로 만드는 자리와 실패를 짓는 자리는
        // SVG·Lottie와 함께 쓴다 (`image_source.h`).
        using image_input::borrow_image_bytes;
        using image_input::cancelled_error;
        using image_input::decode_cancelled;
        using image_input::make_error;
        using image_input::read_image_file;

        // 원본 한 장의 픽셀 수 **기본** 상한이다 (64 M 픽셀 = RGBA로 256 MiB).
        //
        // 파일은 밖에서 오는 값이라 상한이 필요하다 — 100 KB짜리 png가
        // 40000×40000으로 펴지면 6 GB를 잡으려 든다(압축 폭탄). 축소를 청해도
        // 상한은 **원본**에 건다: png는 코덱이 줄여 주지 못해(`SkPngCodecBase`가
        // `onGetScaledDimensions`를 재정의하지 않는다) 실제로 원본을 펴기 때문이다.
        //  - 앱이 갈아 끼운다 (`max_source_pixels`). 앱은 자기가 무엇을 열려는지 알고, 그
        //    판단은 그림 하나에서 끝난다 — 어느 상한을 열지 않았고 왜인지는
        //    image_decode.h가 든다.
        constexpr std::uint64_t maximum_image_pixels { 64u * 1024u * 1024u };

        // **들고 있을** 픽셀의 합 상한이다 (같은 64 M 픽셀).
        //
        // 한 장에만 걸면 300장짜리 gif가 상한을 하나도 넘기지 않고 몇 GB를 잡는다.
        //  - 이 상한은 **줄인 뒤의** 크기에 건다. 그래야 `max_width`·`max_height`로
        //    줄여 받으라는 오류 글이 실제로 통한다 — 원본에 걸면 앱이 손에 쥔
        //    손잡이로 할 수 있는 일이 없어진다.
        //  - 앱이 바꾸는 값으로 열지 않는다. 이것은 그림 하나가 아니라 프로세스를
        //    지키는 값이다 (`max_dropped_paths`와 같은 성격의 정책값이다).
        constexpr std::uint64_t maximum_animation_pixels { 64u * 1024u * 1024u };

        // **합성하며 거쳐 가는** 픽셀의 **기본** 상한이다 (원본 크기 × 장 수, 4 G 픽셀).
        //
        // 움직이는 그림은 원본 크기로 합성하므로 위의 두 상한을 지켜도 걸리는 시간은 원본 크기에
        // 장 수를 곱한 만큼 는다. 작은 파일 하나가 수만 장을 담아 디코딩 thread를 몇 분씩 붙드는
        // 자리를 막는다. Full HD 2천 장까지가 든다.
        //  - 원본에 걸리는 값이라 `max_width`·`max_height`로는 낮아지지 않는다. 앱은
        //    `max_decode_work_pixels`로 갈아 끼운다.
        constexpr std::uint64_t maximum_decode_work_pixels { 4ull * 1024u * 1024u * 1024u };

        // SVG의 요소와 Lottie의 객체를 참조까지 펼쳐 센 수의 기본 상한과, 앱이 올릴 수 있는 끝이다.
        // 훑기는 상한만 한 수 둘을 곱하므로, 끝은 그 곱이 64비트 안에 드는 값이다.
        constexpr std::uint64_t default_document_elements { 1'000'000 };
        constexpr std::uint64_t maximum_document_elements { 4'000'000'000 };

        // 코덱이 말한 이유를 오류 글에 그대로 붙인다. Skia가 내주는 것도, 장
        // 번호도 ASCII라 한 바이트씩 옮기면 그만이다 (`make_hresult_error`가 이미
        // 선 그 자리다 — src/win32/win32_error.cpp).
        void append_ascii(std::u8string& output, const std::string_view text)
        {
            for (const char character : text)
                output.push_back(static_cast<char8_t>(character));
        }

        void append_number(std::u8string& output, const int value)
        {
            std::array<char, 16> buffer {};
            const std::to_chars_result conversion { std::to_chars(buffer.data(), buffer.data() + buffer.size(), value) };
            if (conversion.ec == std::errc {})
                append_ascii(output, std::string_view { buffer.data(), static_cast<std::size_t>(conversion.ptr - buffer.data()) });
        }

        void append_number(std::u8string& output, const std::uint64_t value)
        {
            std::array<char, 24> buffer {};
            const std::to_chars_result conversion { std::to_chars(buffer.data(), buffer.data() + buffer.size(), value) };
            if (conversion.ec == std::errc {})
                append_ascii(output, std::string_view { buffer.data(), static_cast<std::size_t>(conversion.ptr - buffer.data()) });
        }

        [[nodiscard]] std::string_view result_reason(const SkCodec::Result result) noexcept
        {
            const char* const text { SkCodec::ResultToString(result) };
            return text != nullptr ? std::string_view { text } : std::string_view { "internal error" };
        }

        // 장 하나가 실패하면 (기본값에서는) 통째로 거절한다 — 절반만 돌려주면
        // 화면에서 "원래 그런 그림"과 구별되지 않는다. 그래서 어느 장이었는지를
        // 글에도 남기고 값에도 남긴다 (번호는 `frame_durations()`와 같은 0부터의
        // 색인이다).
        //  - 갈래를 결과로 가른다. 자료가 모자란 것(`kIncompleteInput`)은 파일이
        //    잘렸다는 뜻이고, 나머지는 그 장을 풀지 못했다는 뜻이라 앱이 할 수
        //    있는 일이 다르다.
        [[nodiscard]] image_decode_error frame_failure(const int index, const image_decode_error_kind kind, const std::string_view reason)
        {
            std::u8string message { u8"Failed to decode image frame " };
            append_number(message, index);
            message += u8" (";
            append_ascii(message, reason);
            message += u8").";
            return { kind, std::move(message), static_cast<std::size_t>(index) };
        }

        [[nodiscard]] image_decode_error_kind pixel_failure_kind(const SkCodec::Result result) noexcept
        {
            return result == SkCodec::kIncompleteInput ? image_decode_error_kind::incomplete_input : image_decode_error_kind::frame_failed;
        }

        // 실패에 **몇 번째 장이었는지**를 적는다.
        //
        // `make_error`는 장을 모르는 자리(머리·정지 그림)의 문이라 언제나 0을 적고,
        // `finish_frame`도 두 경로가 함께 쓰는 함수라 장을 모른다. 움직이는 고리
        // 안에서 그 값을 그대로 두면 40번째 장에서 자리를 못 잡은 실패가 "0번 장"으로
        // 보고되고, `accept`로 마흔 장을 받은 앱이 "0번에서 끊겼다"를 화면에 적는다 —
        // `frame`이 "여기까지가 그림이다"를 답한다는 계약이 거기서 깨진다
        // (image_decode.h).
        [[nodiscard]] image_decode_error at_frame(image_decode_error error, const int index)
        {
            error.frame = static_cast<std::size_t>(index);
            return error;
        }

        // 이 실패를 **값과 함께** 내줘도 되는가.
        //
        // `accept`는 "자료가 그림보다 먼저 끝났다"에만 답하는 값이지 실패를 지우는
        // 스위치가 아니다 (image_decode.h). 그래서 `incomplete_input`만이 반쪽과 함께
        // 설 수 있다 — 나머지 갈래(`frame_failed`·`out_of_memory`·`internal_error`)는
        // 자료가 아니라 우리 잘못이라, 그 위에 반쪽 그림을 씌우면 우리 잘못이 화면에서
        // "그냥 그런 그림"이 된다.
        //  - **정지 경로와 움직이는 경로가 이 한 식을 부른다.** 같은 정책을 두 벌로
        //    적으면 그 둘은 반드시 어긋나고, 실제로 어긋난 적이 있다 — 움직이는 쪽만
        //    갈래를 보지 않아, 깨진 장에서 멈춘 gif가 `accept`인 앱에게 멀쩡한
        //    애니메이션으로 갔다.
        [[nodiscard]] bool keeps_partial_value(const image_decode_error_kind kind, const image_decode_options& options) noexcept
        {
            return options.incomplete == image_incomplete_policy::accept && kind == image_decode_error_kind::incomplete_input;
        }

        // 코덱을 세우지 못한 이유다.
        // 두 갈래는 사람이 고칠 수 있는 것이라 이름을 붙여 준다 — "아는 형식이
        // 아니다"와 "파일이 도중에 끝났다"는 앱이 사람에게 그대로 전할 말이고,
        // 나머지는 우리가 볼 진단이라 코덱의 말을 그대로 싣는다.
        //  - **머리에서 끝난 파일은 `accept`로도 살아나지 않는다.** 코덱이 서지
        //    않으면 픽셀을 담을 자리조차 못 잡아, 내줄 반쪽이 아예 없다.
        [[nodiscard]] image_decode_error header_failure(const SkCodec::Result result)
        {
            switch (result)
            {
            case SkCodec::kUnimplemented:
                return make_error(image_decode_error_kind::unsupported_format, u8"The image is not in a format this build can decode (png, jpeg, webp, gif, bmp and ico).");
            case SkCodec::kIncompleteInput:
                return make_error(image_decode_error_kind::incomplete_input, u8"The image data ends before the image does.");
            default:
                break;
            }
            std::u8string message { u8"Failed to read the image header (" };
            append_ascii(message, result_reason(result));
            message += u8").";
            return make_error(image_decode_error_kind::internal_error, std::move(message));
        }

        // 바이트 한 덩이를 코덱으로 세운다 (파일 쪽도 바이트 쪽도 여기로 모인다).
        //
        // **`SelectionPolicy`를 넘길 수 있는 것은 이 낡은 오버로드뿐이다.** 새
        // 쪽은 `SkCodecs::Decoder` 목록을 받는데 그 목록을 짓는 `get_decoders()`가
        // `src/codec/SkCodecPriv.h`에 갇혀 있어 소비자가 부를 수 없다
        // (SkCodec.h:190-202). 낡은 쪽은 Skia가 빌드 시점에 스스로 등록해 둔
        // 목록을 쓴다 — 우리 빌드에서는 png·jpeg·webp·gif가 거기 있다
        // (`src/codec/SkCodec.cpp`의 legacy init).
        //  - 빌드가 켠 선택 코덱(AVIF)은 그 목록에 처음 한 번 더한다 (`image_codecs.h`).
        //    함수 안 static이라 그 초기화가 끝날 때까지 다른 thread의 디코드가 기다린다.
        [[nodiscard]] std::unique_ptr<SkCodec> make_codec(sk_sp<SkData> data, const SkCodec::SelectionPolicy policy, image_decode_error& error)
        {
            register_optional_image_decoders();
            SkCodec::Result result { SkCodec::kInternalError };
            std::unique_ptr<SkCodec> codec { SkCodec::MakeFromStream(SkMemoryStream::Make(std::move(data)), &result, nullptr, policy) };
            if (codec == nullptr)
            {
                error = header_failure(result);
                return nullptr;
            }
            return codec;
        }

        // EXIF 방향과 목표 크기를 함께 잰 값이다. 정지와 움직이는 그림이 같은
        // 답을 써야 해서 한 자리에서 만든다.
        struct oriented_target
        {
            SkEncodedOrigin origin { kTopLeft_SkEncodedOrigin };
            // 파일에 적힌 축의 원본 크기다.
            SkISize native {};
            // 파일 축으로 본 목표 크기다 (돌려세우기 **전**).
            SkISize file {};
            // 화면에 놓일 크기다 (돌려세운 **뒤**) — `ui_image`가 답하는 값이다.
            image_pixel_size display {};
        };

        // **상한은 돌려세운 뒤의 축에 건다.** 앱이 "200px 칸"이라고 할 때 뜻하는
        // 것은 화면에 놓일 크기이지 파일에 적힌 방향이 아니다 — 파일 축에 걸면
        // 세로로 찍은 사진만 상한이 반대 축에 걸려 엉뚱하게 줄어들고, 그림은
        // 옳게 뜨므로 눈으로 잘 걸리지 않는다.
        [[nodiscard]] oriented_target measure_target(const SkCodec& codec, const image_decode_options& options)
        {
            oriented_target target {};
            target.origin = codec.getOrigin();
            target.native = codec.dimensions();
            // origin 5~8이 가로세로를 맞바꾼다.
            const bool swaps { SkEncodedOriginSwapsWidthHeight(target.origin) };
            const SkISize display { swaps ? SkISize { target.native.height(), target.native.width() } : target.native };
            target.display = decoded_image_size(display.width(), display.height(), options);
            target.file = swaps ? SkISize { target.display.height, target.display.width } : SkISize { target.display.width, target.display.height };
            return target;
        }

        // 기본 상한의 글은 **한 글자도 바꾸지 않는다** — 앱과 test가 이미 그
        // 문장을 읽고 있다. 앱이 제 상한을 걸었을 때만 그 값을 적는다: 그때
        // "64 megapixel"은 참이 아니고, 참이 아닌 진단은 사람을 엉뚱한 데로
        // 보낸다.
        [[nodiscard]] std::u8string source_pixel_failure(const std::uint64_t limit)
        {
            if (limit == maximum_image_pixels)
                return u8"The image is larger than the 64 megapixel decode limit.";
            std::u8string message { u8"The image is larger than the max_source_pixels decode limit (" };
            append_number(message, limit);
            message += u8" pixels).";
            return message;
        }

        [[nodiscard]] bool check_native_size(const SkISize native, const image_decode_options& options, image_decode_error& error)
        {
            const auto side = [](const int value) { return value > 0 ? static_cast<std::uint64_t>(value) : std::uint64_t { 0 }; };
            return image_input::check_source_pixels(side(native.width()), side(native.height()), options, error);
        }

        // 원본 크기의 장을 `frames`장 합성해도 작업량 상한 안인가. `native`는 위의 검사를 지난 크기다.
        [[nodiscard]] bool check_decode_work(const SkISize native, const std::size_t frames, const image_decode_options& options, image_decode_error& error)
        {
            const std::uint64_t pixels { static_cast<std::uint64_t>(native.width()) * static_cast<std::uint64_t>(native.height()) };
            const std::uint64_t limit { options.max_decode_work_pixels > 0 ? options.max_decode_work_pixels : maximum_decode_work_pixels };
            if (static_cast<std::uint64_t>(frames) <= limit / pixels)
                return true;
            std::u8string message { u8"The animation needs more than the 4 gigapixel decode work limit (source size times frames)." };
            if (limit != maximum_decode_work_pixels)
            {
                message = u8"The animation needs more than the max_decode_work_pixels decode limit (";
                append_number(message, limit);
                message += u8" pixels, source size times frames).";
            }
            error = make_error(image_decode_error_kind::animation_too_large, std::move(message));
            return false;
        }

        [[nodiscard]] SkImageInfo premultiplied_info(const SkISize size)
        {
            return SkImageInfo::Make(size, kN32_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
        }

        // premul로 편 한 장을 EXIF 방향과 목표 크기에 맞춰 straight alpha RGBA로
        // 옮겨 `ui_image`를 짓는다.
        //
        // 정지 경로와 움직이는 경로가 이 한 함수를 부른다 — 돌려세우기와 축소가
        // 두 자리에 갈라져 서면 한쪽만 고쳐졌을 때 정지 그림과 움직이는 그림이
        // 다른 방향으로 서고, 그것은 눈으로만 보인다.
        //
        // `straight`는 **바깥에서 한 번 잡아 장마다 다시 쓰는** 스크래치다. 장마다
        // 새로 잡으면 200장짜리 gif에서 자리 잡기가 200번 돈다.
        //  - 고품질 축소(`image_downscale::high_quality`)도 여기서 한다. 파일 축 목표로 먼저 줄이고, 돌려세우기는
        //    그 뒤 1:1이다 — 두 일을 한 자리에 두는 이유가 그대로 선다.
        [[nodiscard]] ui_image finish_frame(
            const SkBitmap& input, const oriented_target& target, std::uint8_t* const straight, const std::size_t straight_bytes, const image_decode_options& options, image_decode_error& error)
        {
            SkBitmap resampled {};
            const SkBitmap* picked { &input };
            if (options.downscale == image_downscale::high_quality && input.dimensions() != target.file && input.width() >= target.file.width() && input.height() >= target.file.height())
            {
                SkPixmap pixels {};
                if (input.peekPixels(&pixels) == false)
                {
                    error = make_error(image_decode_error_kind::internal_error, u8"Failed to read the decoded image pixels.");
                    return {};
                }
                const image_resample_result result { downscale_premultiplied(pixels, target.file, options.cancelled, resampled) };
                if (result == image_resample_result::cancelled)
                {
                    error = cancelled_error();
                    return {};
                }
                if (result == image_resample_result::out_of_memory)
                {
                    error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the downscaled image pixels.");
                    return {};
                }
                picked = &resampled;
            }
            const SkBitmap& decoded { *picked };

            // 방향도 크기도 그대로면 옮겨 그릴 것이 없다 — 흔한 자리(EXIF 없는
            // png를 상한 없이 읽기)가 한 번의 복사도 하지 않는다.
            const SkBitmap* finished { &decoded };
            SkBitmap oriented {};
            if (target.origin != kTopLeft_SkEncodedOrigin || decoded.dimensions() != target.file)
            {
                if (oriented.tryAllocPixels(premultiplied_info(SkISize { target.display.width, target.display.height })) == false)
                {
                    error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels.");
                    return {};
                }
                const sk_sp<SkImage> source { decoded.asImage() };
                if (source == nullptr)
                {
                    error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels.");
                    return {};
                }

                SkCanvas canvas { oriented };
                canvas.clear(SK_ColorTRANSPARENT);
                // `SkEncodedOriginToMatrix`가 받는 두 수는 **돌린 뒤(표시)의**
                // 크기다 (SkEncodedOrigin.h:27-31 — Skia 자신의 소비자도 그렇게
                // 부른다, SkAnimCodecPlayer.cpp:80-82). 파일 축의 크기를 넣으면
                // 90° 도는 그림만 화면 밖으로 밀려난다.
                canvas.concat(SkEncodedOriginToMatrix(target.origin, target.display.width, target.display.height));
                SkPaint paint {};
                paint.setAntiAlias(true);
                // 방금 지운 투명 위라 섞을 밑그림이 없다. 그런데도 섞으면 반투명한
                // 가장자리가 한 번 더 묽어지므로 덮어 쓴다.
                paint.setBlendMode(SkBlendMode::kSrc);
                // 그리기와 같은 표본이다 (src/ui/image_element.cpp의 `sampling_options_for`) —
                // 디코딩에서 줄인 그림과 그리기에서 줄인 그림이 같아 보인다.
                //  - 목적 사각형이 **파일 축**의 목표 크기인 것이 요점이다. 위의
                //    행렬이 그 사각형을 표시 축으로 옮겨 정확히 칸을 채운다.
                canvas.drawImageRect(source.get(), SkRect::MakeWH(static_cast<float>(target.file.width()), static_cast<float>(target.file.height())),
                    SkSamplingOptions { SkFilterMode::kLinear, SkMipmapMode::kLinear }, &paint);
                finished = &oriented;
            }

            // **premul ↔ straight 왕복은 여기 한 번뿐이다.** 합성·축소·돌려세우기가
            // 전부 premul에서 끝난 뒤라 채널당 1/255의 오차가 쌓이지 않는다
            // (image-decode-design.md). straight alpha RGBA가 `make_rgba_image`의
            // 계약이고(image-design.md), 그것이 `ui_image`로 가는 유일한 문이다.
            const SkImageInfo straight_info { SkImageInfo::Make(target.display.width, target.display.height, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType, SkColorSpace::MakeSRGB()) };
            if (finished->readPixels(straight_info, straight, static_cast<std::size_t>(target.display.width) * 4, 0, 0) == false)
            {
                error = make_error(image_decode_error_kind::internal_error, u8"Failed to read the decoded image pixels.");
                return {};
            }

            ui_image image { make_rgba_image(target.display.width, target.display.height, std::span<const std::uint8_t> { straight, straight_bytes }) };
            if (image.valid() == false)
            {
                // 크기는 방금 우리가 맞췄으므로 남는 실패는 Skia 쪽 자리 잡기다.
                // 빈 이미지를 이유 없이 돌려주면 "왜 안 뜨는가"가 앱에게 보이지 않는다.
                error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to wrap the decoded image pixels for drawing.");
                return {};
            }
            return image;
        }

        // 다 된 한 장을 담을 straight alpha 스크래치다.
        //
        // 상한 안이어도 256 MiB까지 가는 자리라 **던지지 않고 물어본다.** 이
        // 라이브러리에는 예외로 실패를 나르는 API가 없고, 크기를 정하는 것은
        // 밖에서 온 파일이다 — 잡을 자리 없는 `std::bad_alloc`이 앱을 끝내면
        // 그것이야말로 이 API가 하지 않기로 한 일이다.
        [[nodiscard]] std::unique_ptr<std::uint8_t[]> allocate_straight_pixels(const image_pixel_size size, image_decode_error& error)
        {
            const std::size_t bytes { static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 4 };
            std::unique_ptr<std::uint8_t[]> pixels { new (std::nothrow) std::uint8_t[bytes] };
            if (pixels == nullptr)
                error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels.");
            return pixels;
        }

        [[nodiscard]] ui_image decode_still(sk_sp<SkData> data, const image_decode_options& options, image_decode_error& error)
        {
            const std::unique_ptr<SkCodec> codec { make_codec(std::move(data), SkCodec::SelectionPolicy::kPreferStillImage, error) };
            if (codec == nullptr)
                return {};
            // GIF·WebP·APNG에서도 첫 장만 읽는다.
            // 부분 frame인 GIF도 합성이 끝난 논리 화면 크기로 반환한다.
            const SkISize native { codec->dimensions() };
            if (check_native_size(native, options, error) == false)
                return {};
            const oriented_target target { measure_target(*codec, options) };

            // 코덱이 줄여 줄 수 있는 만큼만 맡기고 나머지는 우리가 마무리한다.
            //  - png는 아예 줄이지 못한다. `SkPngCodecBase`가 `onGetScaledDimensions`를
            //    재정의하지 않아 기본이 원본을 답하고, 더 작은 크기를 청하면
            //    `getPixels`가 `kInvalidScale`이다 (SkCodec.cpp:527).
            //  - jpeg는 libjpeg의 1/8 눈금까지, 임의 축소는 `SkScalingCodec` 파생
            //    (webp·wuffs gif)뿐이다.
            //  - **후보가 목표보다 작으면 쓰지 않는다.** 마무리 축소는 늘릴 수
            //    없어, 모자란 후보를 받으면 청한 크기가 흐릿해진다.
            SkISize decode_size { native };
            if (target.file != native)
            {
                const float width_scale { static_cast<float>(target.file.width()) / static_cast<float>(native.width()) };
                const float height_scale { static_cast<float>(target.file.height()) / static_cast<float>(native.height()) };
                const SkISize candidate { codec->getScaledDimensions(width_scale > height_scale ? width_scale : height_scale) };
                if (candidate != native && candidate.width() >= target.file.width() && candidate.height() >= target.file.height())
                    decode_size = candidate;
            }

            const bool keep_incomplete { options.incomplete == image_incomplete_policy::accept };

            // **premul로 편다.** 줄이기와 돌려세우기가 전부 이 공간에서 돈다 —
            // straight를 그대로 섞으면 완전히 투명한 픽셀의 색이 이웃과 평균되어
            // 가장자리에 테가 생긴다 (image-decode-design.md).
            SkImageInfo work { premultiplied_info(decode_size) };
            SkBitmap decoded {};
            if (decoded.tryAllocPixels(work) == false)
            {
                error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels.");
                return {};
            }
            // 잘린 것을 받기로 한 앱에게는 **코덱이 채우지 못한 줄도 값이 된다.**
            // 그래서 그 갈래에서만 미리 지운다 — 흔한 갈래(통째로 거절)는 이
            // 지우기를 치르지 않고, 받는 갈래는 남은 자리가 쓰레기가 아니라
            // 투명이라는 것을 보장받는다.
            if (keep_incomplete)
                decoded.eraseColor(SK_ColorTRANSPARENT);

            // 펴기 **전에** 한 번 묻는다. 여기까지는 머리만 읽었으므로, 접기로 한
            // 앱이 가장 큰 한 걸음을 아예 딛지 않는다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            SkCodec::Result result { codec->getPixels(work, decoded.getPixels(), decoded.rowBytes()) };
            if (result == SkCodec::kInvalidScale && decode_size != native)
            {
                // 코덱이 스스로 답한 후보인데도 거절하는 자리가 있다 (형식마다
                // `onDimensionsSupported`가 다르다). 그때는 원본으로 물러선다 —
                // 축소는 어차피 우리가 마무리하므로 **결과는 같고 시간만 더 든다.**
                // 여기서 실패로 끝내면 멀쩡한 그림이 상한 하나 때문에 사라진다.
                decode_size = native;
                work = premultiplied_info(native);
                decoded.reset();
                if (decoded.tryAllocPixels(work) == false)
                {
                    error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels.");
                    return {};
                }
                if (keep_incomplete)
                    decoded.eraseColor(SK_ColorTRANSPARENT);
                result = codec->getPixels(work, decoded.getPixels(), decoded.rowBytes());
            }
            // 펴는 것이 이 함수에서 가장 긴 한 걸음이라 **끝나자마자** 다시 묻는다.
            // 접겠다고 한 앱에게 돌려세우기와 축소까지 더 시킬 이유가 없다.
            //  - 결과를 보기 전에 묻는 것이 요점이다. 접힌 것은 실패가 아니라
            //    접힌 것이고, 그 사이에 코덱이 무엇을 답했든 답은 하나여야 한다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }

            // 잘렸다는 사실이다. 값과 **함께** 나가므로 여기서는 들고만 있는다.
            image_decode_error incomplete {};
            if (result != SkCodec::kSuccess)
            {
                std::u8string failure { u8"Failed to decode the image pixels (" };
                append_ascii(failure, result_reason(result));
                failure += u8").";
                // **`kIncompleteInput`만이 "자료가 모자랐다"이다.** 그때 코덱은
                // 이미 푼 줄을 목적 버퍼에 써 두었으므로 내줄 반쪽이 있다. 나머지
                // 실패(`kInvalidScale`·`kInvalidParameters`)는 자료가 아니라 우리
                // 잘못이라, 받기로 했다고 빈 그림으로 덮으면 그 잘못이 화면에서
                // "원래 그런 그림"이 된다.
                //  - 그 판정은 `keeps_partial_value` 한 자리에 산다. 움직이는
                //    경로가 같은 식을 보아야 두 문의 답이 갈라지지 않는다.
                const image_decode_error_kind kind { pixel_failure_kind(result) };
                if (keeps_partial_value(kind, options) == false)
                {
                    error = make_error(kind, std::move(failure));
                    return {};
                }
                incomplete = make_error(kind, std::move(failure));
            }

            const std::unique_ptr<std::uint8_t[]> straight { allocate_straight_pixels(target.display, error) };
            if (straight == nullptr)
                return {};
            const std::size_t straight_bytes { static_cast<std::size_t>(target.display.width) * static_cast<std::size_t>(target.display.height) * 4 };
            ui_image image { finish_frame(decoded, target, straight.get(), straight_bytes, options, error) };
            if (image.valid() == false)
                return {};
            // **값이 섰는데도 오류가 선다.** 앱은 `valid()`로 그림이 있는지를
            // 묻고 `error.empty()`로 그것이 전부인지를 묻는다 (image_decode.h).
            if (incomplete.empty() == false)
                error = std::move(incomplete);
            return image;
        }

        // Skia의 되풀이 수는 **첫 바퀴를 빼고** 센다 (SkCodec.h:785-805) — 0이
        // "한 번 돈다"이고 음수가 "끝없이"다. 그대로 내보내면 0을 "돌지
        // 않는다"로 읽는 자리가 반드시 생겨, 바퀴 수로 옮기는 것을 여기서
        // 한 번 하고 만다 (`image_plays_forever`). 장 목록(`read_frames`)도 같은 식을 본다.
        //  - wuffs는 넘치는 되풀이 수를 `INT_MAX`로 잘라 준다
        //    (SkWuffsCodec.cpp:881) — 그것도 끝없다로 본다. 잘리지 않았다면
        //    `repetition + 1`이 넘쳐 음수가 될 자리이기도 하다.
        [[nodiscard]] int play_count_of(SkCodec& codec)
        {
            const int repetition { codec.getRepetitionCount() };
            return repetition < 0 || repetition >= std::numeric_limits<int>::max() ? image_plays_forever : repetition + 1;
        }

        [[nodiscard]] ui_animated_image decode_animation(sk_sp<SkData> data, const image_decode_options& options, image_decode_error& error)
        {
            const std::unique_ptr<SkCodec> codec { make_codec(std::move(data), SkCodec::SelectionPolicy::kPreferAnimation, error) };
            if (codec == nullptr)
                return {};
            const SkISize native { codec->dimensions() };
            if (check_native_size(native, options, error) == false)
                return {};

            // `getFrameCount()`를 먼저 부르는 차례를 지킨다 — 그것만이 stream을
            // 읽어 목록을 짓고, `getFrameInfo(int, *)`는 이미 지어진 것을 볼 뿐이다
            // (SkCodec.h:747-748).
            //  - 목록을 짓는 것은 **파일 전체를 훑는 일**이라 장이 많은 파일에서
            //    짧지 않다. 들어가기 전에 한 번 묻는다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            const int count { codec->getFrameCount() };
            if (count <= 0)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The image has no frames.");
                return {};
            }
            // 목록을 걷거나 장을 펴기 전에 거절한다.
            if (check_decode_work(native, static_cast<std::size_t>(count), options, error) == false)
                return {};
            std::vector<SkCodec::FrameInfo> infos(static_cast<std::size_t>(count));
            bool has_info { true };
            // 목록 걷기도 장 수에 비례한다. 픽셀을 하나도 펴지 않은 마지막 자리라
            // 여기서 접히면 버릴 일이 가장 적다.
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            for (int index = 0; index < count; ++index)
                if (codec->getFrameInfo(index, &infos[static_cast<std::size_t>(index)]) == false)
                {
                    has_info = false;
                    break;
                }
            // **정지 파일이 여기서 거짓이다.** 한 장이고 목록이 없으면 한 장짜리
            // 값으로 내려간다 — 실패가 아니다. 움직이는 쪽 문이 "이 파일은 움직이지
            // 않는다"로 실패하지 않는 것이 계약이고, 그래야 무엇이 올지 모르는 앱이
            // 이 문 하나만 쓴다. 여러 장이라고 해 놓고 목록을 못 주면 그때는 실패다.
            if (has_info == false && count > 1)
            {
                error = make_error(image_decode_error_kind::internal_error, u8"Failed to read the image frame list.");
                return {};
            }

            const oriented_target target { measure_target(*codec, options) };
            // **줄인 뒤의 장을 전부 합한** 상한이다. 없으면 작은 gif 파일 하나가
            // 장 수만큼 곱해져 같은 폭탄이 된다.
            if (static_cast<std::uint64_t>(target.display.width) * static_cast<std::uint64_t>(target.display.height) * static_cast<std::uint64_t>(count) > maximum_animation_pixels)
            {
                error = make_error(image_decode_error_kind::animation_too_large, u8"The animation needs more than the 64 megapixel decode limit; ask for a smaller size with max_width or max_height.");
                return {};
            }

            // 누가 뒤에서 필요한가를 먼저 센다 — 이 표가 있어야 다 쓴 사슬 버퍼를
            // 곧바로 놓을 수 있고, 합성 중의 peak가 장 수에 비례하지 않는다.
            std::vector<int> needed_until(static_cast<std::size_t>(count), -1);
            if (has_info)
                for (int index = 1; index < count; ++index)
                {
                    const int required { infos[static_cast<std::size_t>(index)].fRequiredFrame };
                    if (required != SkCodec::kNoFrame && required >= 0 && required < index)
                        needed_until[static_cast<std::size_t>(required)] = index;
                }

            // **native 크기로만 편다.** 코덱에게 줄여 달라고 청하지 않는다: Skia
            // 자신이 "원본보다 작은 비트맵으로 읽으면 애니메이션 webp가 옳지 않을
            // 수 있다"고 적어 두었다 (SkCodec.h의 `getPixels` 주석). 합성은 원본
            // 크기로 하고, 다 된 장을 우리가 줄인다.
            const SkImageInfo work { premultiplied_info(native) };
            const std::unique_ptr<std::uint8_t[]> straight { allocate_straight_pixels(target.display, error) };
            if (straight == nullptr)
                return {};
            const std::size_t straight_bytes { static_cast<std::size_t>(target.display.width) * static_cast<std::size_t>(target.display.height) * 4 };

            std::vector<SkBitmap> chain(static_cast<std::size_t>(count));
            std::vector<int> release_head(static_cast<std::size_t>(count), -1);
            std::vector<int> release_next(static_cast<std::size_t>(count), -1);
            for (int index = 0; index < count; ++index)
            {
                const int last { needed_until[static_cast<std::size_t>(index)] };
                if (last >= 0)
                {
                    release_next[static_cast<std::size_t>(index)] = release_head[static_cast<std::size_t>(last)];
                    release_head[static_cast<std::size_t>(last)] = index;
                }
            }
            std::vector<ui_image> frames {};
            frames.reserve(static_cast<std::size_t>(count));
            std::vector<std::chrono::milliseconds> durations {};
            durations.reserve(static_cast<std::size_t>(count));

            // 첫 실패다. **바로 돌아서지 않고 들고 나가는** 것이 요점이다 —
            // `incomplete == accept`면 여기까지 푼 장이 값이 되고, 그 판정은
            // 고리를 나온 뒤 한 자리에서 내려진다.
            image_decode_error failure {};
            for (int index = 0; index < count; ++index)
            {
                // **장마다 묻는다. 취소의 값이 이 한 줄에서 나온다** — 200장짜리
                // gif도 장 하나를 푸는 시간 안에 멈춘다. 고리 밖에서 한 번만
                // 물으면 그 답은 파일 하나가 다 끝난 뒤에나 온다.
                //  - 접힌 것은 반쪽이 아니다. 여기서는 `failure`에 담지 않고
                //    **그 자리에서 빈 값으로 돌아선다** (image_decode.h).
                if (decode_cancelled(options))
                {
                    error = cancelled_error();
                    return {};
                }

                // **매 바퀴 새로 잡는다.** `SkBitmap` 복사는 픽셀 참조 공유라, 한
                // 장을 다시 쓰면 사슬에 붙들어 둔 앞 장이 그 자리에서 덮인다.
                SkBitmap canvas_bitmap {};
                if (canvas_bitmap.tryAllocPixels(work) == false)
                {
                    // 번호를 얹는다. 40번째 장에서 자리를 못 잡은 것을 "0번 장"으로
                    // 적으면 앱이 화면에 거짓을 쓴다 (`at_frame`).
                    failure = at_frame(make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels."), index);
                    break;
                }

                SkCodec::Options decode_options {};
                decode_options.fFrameIndex = index;
                const int required { has_info ? infos[static_cast<std::size_t>(index)].fRequiredFrame : SkCodec::kNoFrame };
                if (required != SkCodec::kNoFrame)
                {
                    // **`index - 1`이 아니라 `fRequiredFrame`을 준다.**
                    //  - `index - 1`은 그 장의 disposal이 `kRestorePrevious`면
                    //    `kInvalidParameters`다 (SkCodec.cpp:449-451) — 멀쩡한 gif가
                    //    통째로 거절되는 자리다.
                    //  - `fRequiredFrame`은 결코 `kRestorePrevious`가 아니다.
                    //    그것을 정하는 `setAlphaAndRequiredFrame`이 그런 장을
                    //    while 루프로 건너뛴다 (SkCodec.cpp:1027-1035).
                    //  - 그리고 `fPriorFrame == fRequiredFrame`일 때만
                    //    `kRestoreBGColor`의 지우기가 걸린다 (SkCodec.cpp:455-458의
                    //    `frameId() == requiredFrame`). 곧 이 선택만이 disposal을
                    //    옳게 만든다.
                    //  - Skia 자신의 정본 소비자가 같은 선택을 한다
                    //    (modules/skresources/src/SkAnimCodecPlayer.cpp:101-105).
                    if (required < 0 || required >= index || chain[static_cast<std::size_t>(required)].isNull())
                    {
                        failure = frame_failure(index, image_decode_error_kind::internal_error, "internal error");
                        break;
                    }
                    // 코덱은 **합성이 끝난** 앞 장이 목적 버퍼에 이미 들어 있기를
                    // 요구한다. 같은 `work`라 형식 변환 없이 옮겨 담기다.
                    if (chain[static_cast<std::size_t>(required)].readPixels(work, canvas_bitmap.getPixels(), canvas_bitmap.rowBytes(), 0, 0) == false)
                    {
                        failure = frame_failure(index, image_decode_error_kind::internal_error, "internal error");
                        break;
                    }
                    decode_options.fPriorFrame = required;
                }
                else
                {
                    canvas_bitmap.eraseColor(SK_ColorTRANSPARENT);
                }

                if (const SkCodec::Result result { codec->getPixels(work, canvas_bitmap.getPixels(), canvas_bitmap.rowBytes(), &decode_options) }; result != SkCodec::kSuccess)
                {
                    failure = frame_failure(index, pixel_failure_kind(result), result_reason(result));
                    break;
                }

                // 뒤에서 필요하면 붙들고(픽셀 참조 공유라 복사가 아니다), 아무도
                // 찾지 않게 된 것은 그 자리에서 놓는다.
                if (needed_until[static_cast<std::size_t>(index)] >= 0)
                    chain[static_cast<std::size_t>(index)] = canvas_bitmap;
                for (int older = release_head[static_cast<std::size_t>(index)]; older >= 0; older = release_next[static_cast<std::size_t>(older)])
                    chain[static_cast<std::size_t>(older)].reset();

                // **다 된 장만 목록에 넣는다.** 넣고 나서 살펴보면 실패한 장이
                // 목록에 남아, 받기로 한 앱에게 빈 장이 섞인 애니메이션이 간다.
                ui_image finished { finish_frame(canvas_bitmap, target, straight.get(), straight_bytes, options, failure) };
                if (finished.valid() == false)
                {
                    // `finish_frame`은 정지 경로와 함께 쓰는 함수라 장을 모르고 0을
                    // 적어 온다. 번호를 아는 자리가 여기라 여기서 얹는다.
                    failure = at_frame(std::move(failure), index);
                    break;
                }
                frames.push_back(std::move(finished));
                durations.push_back(std::chrono::milliseconds { has_info ? infos[static_cast<std::size_t>(index)].fDuration : 0 });
            }

            if (failure.empty() == false && (keeps_partial_value(failure.kind, options) == false || frames.empty()))
            {
                // **기본은 통째로 거절이다.** 절반만 돌려주면 화면에서 "원래 그런
                // 그림"과 구별되지 않는다.
                //  - 받기로 한 앱에게도 **잘린 것이 아닌 실패는 통째로 실패다.**
                //    판정은 정지 경로와 같은 `keeps_partial_value` 하나다 — 깨진
                //    LZW 블록에서 멈춘 gif를 다섯 장짜리 애니메이션으로 덮으면,
                //    자료의 사고도 우리 사고도 화면에서 "그냥 그런 그림"이 된다.
                //  - 받기로 한 앱에게도 **한 장도 풀지 못했으면 실패다.** 장이 없는
                //    애니메이션은 값이 아니고(`make_animated_image`가 빈 값을
                //    답한다), 그 빈 값과 함께 오는 오류는 지금 이 오류다.
                error = std::move(failure);
                return {};
            }

            ui_animated_image image { make_animated_image(frames, durations, play_count_of(*codec)) };
            if (image.valid() == false)
            {
                // 크기도 길이도 방금 우리가 맞췄으므로 남는 실패는 만드는 자리의
                // 자리 잡기다. 이유 없이 빈 값을 돌려주지 않는다.
                error = make_error(image_decode_error_kind::internal_error, u8"Failed to build the animated image from its frames.");
                return {};
            }
            // 잘린 파일을 받기로 한 자리다 — **값과 이유가 함께 나간다.**
            // 몇 번째 장에서 끝났는지가 `frame`에 있어, 앱이 "여기까지가 그림이다"를
            // 화면에 그대로 적을 수 있다.
            if (failure.empty() == false)
                error = std::move(failure);
            return image;
        }

        // 장 목록만 읽는다. 픽셀을 펴지 않는다 (image-frames-scaling-design.md).
        [[nodiscard]] image_frame_table read_frames(sk_sp<SkData> data, const image_decode_options& options, image_decode_error& error)
        {
            const std::unique_ptr<SkCodec> codec { make_codec(std::move(data), SkCodec::SelectionPolicy::kPreferAnimation, error) };
            if (codec == nullptr)
                return {};
            const SkISize native { codec->dimensions() };
            if (check_native_size(native, options, error) == false)
                return {};
            // 목록을 짓는 것은 파일 전체를 훑는 일이다 (`decode_animation`과 같은 자리).
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            const int count { codec->getFrameCount() };
            if (count <= 0)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The image has no frames.");
                return {};
            }
            image_frame_table table {};
            const bool swaps { SkEncodedOriginSwapsWidthHeight(codec->getOrigin()) };
            table.size = swaps ? image_pixel_size { native.height(), native.width() } : image_pixel_size { native.width(), native.height() };
            table.durations.reserve(static_cast<std::size_t>(count));
            for (int index = 0; index < count; ++index)
            {
                SkCodec::FrameInfo info {};
                // 정지 파일은 목록이 없다 — 한 장짜리 값이다 (`decode_animation`과 같은 규칙).
                if (codec->getFrameInfo(index, &info) == false)
                {
                    if (count > 1)
                    {
                        error = make_error(image_decode_error_kind::internal_error, u8"Failed to read the image frame list.");
                        return {};
                    }
                    info.fDuration = 0;
                }
                // `make_animated_image`가 장에 거는 규칙과 같아야 목록과 디코드한 값이 같은 시간표를 답한다.
                const std::chrono::milliseconds duration { info.fDuration };
                table.durations.push_back(duration <= animation_frame_too_fast ? animation_frame_minimum : duration);
            }
            table.play_count = play_count_of(*codec);
            return table;
        }

        // `index`번 장 하나를 합성까지 마쳐 편다.
        [[nodiscard]] ui_image decode_frame(sk_sp<SkData> data, const std::size_t index, const image_decode_options& options, image_decode_error& error)
        {
            const std::unique_ptr<SkCodec> codec { make_codec(std::move(data), SkCodec::SelectionPolicy::kPreferAnimation, error) };
            if (codec == nullptr)
                return {};
            const SkISize native { codec->dimensions() };
            if (check_native_size(native, options, error) == false)
                return {};
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            const int count { codec->getFrameCount() };
            if (count <= 0)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The image has no frames.");
                return {};
            }
            if (index >= static_cast<std::size_t>(count))
            {
                error = make_error(image_decode_error_kind::frame_out_of_range, u8"The frame index is outside the image frame list.");
                error.frame = index;
                return {};
            }
            const int frame { static_cast<int>(index) };
            const oriented_target target { measure_target(*codec, options) };

            // 이 장에 필요한 앞 장들을 뒤에서부터 모은다. 코덱에게 맡기면(`fPriorFrame = kNoFrame`) 앞 장을
            // 재귀로 풀어, 사슬이 길면 stack이 넘치고 그동안 접지도 못한다.
            std::vector<int> steps { frame };
            for (;;)
            {
                SkCodec::FrameInfo info {};
                // 정지 파일은 목록이 없다.
                if (codec->getFrameInfo(steps.back(), &info) == false || info.fRequiredFrame == SkCodec::kNoFrame)
                    break;
                if (info.fRequiredFrame < 0 || info.fRequiredFrame >= steps.back())
                {
                    error = frame_failure(frame, image_decode_error_kind::frame_failed, "invalid required frame");
                    return {};
                }
                steps.push_back(info.fRequiredFrame);
            }
            if (check_decode_work(native, steps.size(), options, error) == false)
            {
                error = at_frame(std::move(error), frame);
                return {};
            }

            // **native 크기로만 편다.** 움직이는 그림을 코덱이 줄이면 옳지 않을 수 있다 (`decode_animation`).
            const SkImageInfo work { premultiplied_info(native) };
            SkBitmap decoded {};
            if (decoded.tryAllocPixels(work) == false)
            {
                error = at_frame(make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the decoded image pixels."), frame);
                return {};
            }
            decoded.eraseColor(SK_ColorTRANSPARENT);
            // 가장 앞의 장부터 같은 버퍼에 겹쳐 푼다. 앞 장이 버퍼에 있다고 알리므로(`fPriorFrame`) 코덱은
            // 한 장만 풀고, 들고 있는 것도 한 장이다.
            SkCodec::Result result { SkCodec::kSuccess };
            int prior { SkCodec::kNoFrame };
            for (auto step { steps.rbegin() }; step != steps.rend() && result == SkCodec::kSuccess; ++step)
            {
                if (decode_cancelled(options))
                {
                    error = cancelled_error();
                    return {};
                }
                SkCodec::Options decode_options {};
                decode_options.fFrameIndex = *step;
                decode_options.fPriorFrame = prior;
                result = codec->getPixels(work, decoded.getPixels(), decoded.rowBytes(), &decode_options);
                prior = *step;
            }
            if (decode_cancelled(options))
            {
                error = cancelled_error();
                return {};
            }
            // 잘린 장은 정지 그림과 같은 규칙이다 — `accept`면 푼 만큼과 이유를 함께 낸다.
            image_decode_error incomplete {};
            if (result != SkCodec::kSuccess)
            {
                image_decode_error failure { frame_failure(frame, pixel_failure_kind(result), result_reason(result)) };
                if (keeps_partial_value(failure.kind, options) == false)
                {
                    error = std::move(failure);
                    return {};
                }
                incomplete = std::move(failure);
            }

            const std::unique_ptr<std::uint8_t[]> straight { allocate_straight_pixels(target.display, error) };
            if (straight == nullptr)
            {
                error = at_frame(std::move(error), frame);
                return {};
            }
            const std::size_t straight_bytes { static_cast<std::size_t>(target.display.width) * static_cast<std::size_t>(target.display.height) * 4 };
            image_decode_error finish_error {};
            ui_image image { finish_frame(decoded, target, straight.get(), straight_bytes, options, finish_error) };
            if (image.valid() == false)
            {
                error = at_frame(std::move(finish_error), frame);
                return {};
            }
            if (incomplete.empty() == false)
                error = std::move(incomplete);
            return image;
        }
    }

    namespace image_input {
        // 앱이 정한 상한이 있으면 그것이고, 없으면 라이브러리 기본값이다.
        // 0이 "정하지 않았다"인 것이 요점이다 — 옆에 `bool`을 두지 않는다.
        std::uint64_t source_pixel_limit(const image_decode_options& options) noexcept
        {
            return options.max_source_pixels > 0 ? options.max_source_pixels : maximum_image_pixels;
        }

        std::uint64_t document_element_limit(const image_decode_options& options) noexcept
        {
            return options.max_document_elements > 0 ? std::min(options.max_document_elements, maximum_document_elements) : default_document_elements;
        }

        bool check_source_pixels(const std::uint64_t width, const std::uint64_t height, const image_decode_options& options, image_decode_error& error)
        {
            if (width == 0 || height == 0)
            {
                error = make_error(image_decode_error_kind::no_pixels, u8"The image has no pixels.");
                return false;
            }
            // 변은 각각 32비트 안이라 곱이 넘치지 않는다. 그보다 큰 변은 상한을 넘은 것으로 본다.
            const std::uint64_t limit { source_pixel_limit(options) };
            if (width > 0xFFFFFFFFu || height > 0xFFFFFFFFu || width * height > limit)
            {
                error = make_error(image_decode_error_kind::too_many_pixels, source_pixel_failure(limit));
                return false;
            }
            return true;
        }
    }

    image_pixel_size decoded_image_size(const int width, const int height, const image_decode_options& options) noexcept
    {
        if (width <= 0 || height <= 0)
            return {};

        // 상한이 없거나 원본이 이미 그 안이면 배율은 1이다 — 늘리지 않는다.
        double scale { 1.0 };
        if (options.max_width > 0 && options.max_width < width)
            scale = static_cast<double>(options.max_width) / static_cast<double>(width);
        if (options.max_height > 0 && options.max_height < height)
        {
            const double vertical { static_cast<double>(options.max_height) / static_cast<double>(height) };
            // 두 축 모두 상한이 있으면 더 빡빡한 쪽이 이긴다.
            if (vertical < scale)
                scale = vertical;
        }
        if (scale >= 1.0)
            return { width, height };

        // 반올림이 0을 만들면 1로 올린다 — 0 크기는 빈 이미지가 되어, 축소를 청한
        // 대가로 그림이 사라진다.
        const int scaled_width { static_cast<int>(std::lround(static_cast<double>(width) * scale)) };
        const int scaled_height { static_cast<int>(std::lround(static_cast<double>(height) * scale)) };
        return { scaled_width > 0 ? scaled_width : 1, scaled_height > 0 ? scaled_height : 1 };
    }

    ui_image load_image_file(const std::u8string_view path, image_decode_error& error)
    {
        return load_image_file(path, image_decode_options {}, error);
    }

    ui_image load_image_file(const std::u8string_view path, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { read_image_file(path, options, error) };
        if (data == nullptr)
            return {};
        return decode_still(std::move(data), options, error);
    }

    ui_image decode_image_bytes(const std::span<const std::uint8_t> bytes, image_decode_error& error)
    {
        return decode_image_bytes(bytes, image_decode_options {}, error);
    }

    ui_image decode_image_bytes(const std::span<const std::uint8_t> bytes, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { borrow_image_bytes(bytes, options, error) };
        if (data == nullptr)
            return {};
        return decode_still(std::move(data), options, error);
    }

    ui_animated_image load_animated_image_file(const std::u8string_view path, image_decode_error& error)
    {
        return load_animated_image_file(path, image_decode_options {}, error);
    }

    ui_animated_image load_animated_image_file(const std::u8string_view path, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { read_image_file(path, options, error) };
        if (data == nullptr)
            return {};
        return decode_animation(std::move(data), options, error);
    }

    ui_animated_image decode_animated_image_bytes(const std::span<const std::uint8_t> bytes, image_decode_error& error)
    {
        return decode_animated_image_bytes(bytes, image_decode_options {}, error);
    }

    ui_animated_image decode_animated_image_bytes(const std::span<const std::uint8_t> bytes, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { borrow_image_bytes(bytes, options, error) };
        if (data == nullptr)
            return {};
        return decode_animation(std::move(data), options, error);
    }

    ui_image downscale_image(const ui_image& image, const image_decode_options& options, image_decode_error& error)
    {
        if (image.valid() == false)
        {
            error = make_error(image_decode_error_kind::no_pixels, u8"The image has no pixels.");
            return {};
        }
        const image_backing* const backing { image.backing() };
        if (backing->image == nullptr)
        {
            error = make_error(image_decode_error_kind::unsupported_format, u8"A vector image has no pixels to downscale.");
            return {};
        }
        const image_pixel_size size { decoded_image_size(image.width(), image.height(), options) };
        if (size == image_pixel_size { image.width(), image.height() })
            return image;
        if (decode_cancelled(options))
        {
            error = cancelled_error();
            return {};
        }
        // 그림은 premul 비트맵에서 왔다 (`make_rgba_image`·디코드). 그대로 들여다보고, 못 보면 한 번 옮겨 읽는다.
        SkBitmap copy {};
        SkPixmap pixels {};
        if (backing->image->peekPixels(&pixels) == false || pixels.colorType() != kN32_SkColorType || pixels.alphaType() != kPremul_SkAlphaType)
        {
            if (copy.tryAllocPixels(premultiplied_info(SkISize { image.width(), image.height() })) == false || backing->image->readPixels(copy.pixmap(), 0, 0) == false)
            {
                error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to read the image pixels.");
                return {};
            }
            pixels = copy.pixmap();
        }
        SkBitmap smaller {};
        const image_resample_result result { downscale_premultiplied(pixels, SkISize { size.width, size.height }, options.cancelled, smaller) };
        if (result == image_resample_result::cancelled)
        {
            error = cancelled_error();
            return {};
        }
        if (result == image_resample_result::out_of_memory)
        {
            error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to allocate the downscaled image pixels.");
            return {};
        }
        // premul 그대로 싸서 내준다 — straight로 한 번 돌았다 오면 채널마다 반올림이 한 번 더 쌓인다.
        smaller.setImmutable();
        ui_image result_image { image_access::raster_image(smaller.asImage()) };
        if (result_image.valid() == false)
            error = make_error(image_decode_error_kind::out_of_memory, u8"Failed to wrap the downscaled image pixels for drawing.");
        return result_image;
    }

    image_frame_table read_image_frames_file(const std::u8string_view path, image_decode_error& error)
    {
        return read_image_frames_file(path, image_decode_options {}, error);
    }

    image_frame_table read_image_frames_file(const std::u8string_view path, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { read_image_file(path, options, error) };
        if (data == nullptr)
            return {};
        return read_frames(std::move(data), options, error);
    }

    image_frame_table read_image_frames_bytes(const std::span<const std::uint8_t> bytes, image_decode_error& error)
    {
        return read_image_frames_bytes(bytes, image_decode_options {}, error);
    }

    image_frame_table read_image_frames_bytes(const std::span<const std::uint8_t> bytes, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { borrow_image_bytes(bytes, options, error) };
        if (data == nullptr)
            return {};
        return read_frames(std::move(data), options, error);
    }

    ui_image load_image_frame_file(const std::u8string_view path, const std::size_t index, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { read_image_file(path, options, error) };
        if (data == nullptr)
            return {};
        return decode_frame(std::move(data), index, options, error);
    }

    ui_image decode_image_frame_bytes(const std::span<const std::uint8_t> bytes, const std::size_t index, const image_decode_options& options, image_decode_error& error)
    {
        sk_sp<SkData> data { borrow_image_bytes(bytes, options, error) };
        if (data == nullptr)
            return {};
        return decode_frame(std::move(data), index, options, error);
    }
}
