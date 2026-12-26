#include "ios/ios_clipboard.h"

#include "luil/ui/clipboard_image.h"
#include "macos/clipboard_picture.h"
#include "macos/macos_text.h"
#include "macos/paste_text.h"
#include "ui/image_pixels.h"

#include "include/core/SkImageInfo.h"

#import <ImageIO/ImageIO.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

namespace luil::ios {
    namespace {
        [[nodiscard]] UIPasteboard* board()
        {
            return [UIPasteboard generalPasteboard];
        }

        [[nodiscard]] bool png_signature(const std::vector<std::uint8_t>& bytes)
        {
            constexpr std::array<std::uint8_t, 8> signature { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
            return bytes.size() >= signature.size() && std::equal(signature.begin(), signature.end(), bytes.begin());
        }

        // CGImage를 PNG로 짓는다 (ImageIO). 실패하면 nil이다.
        [[nodiscard]] NSData* png_of_image(CGImageRef const picture)
        {
            if (picture == nullptr)
                return nil;
            NSMutableData* const png { [NSMutableData data] };
            bool written { false };
            if (CGImageDestinationRef const destination { CGImageDestinationCreateWithData((__bridge CFMutableDataRef)png, (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr) };
                destination != nullptr)
            {
                CGImageDestinationAddImage(destination, picture, nullptr);
                written = CGImageDestinationFinalize(destination);
                CFRelease(destination);
            }
            return written ? png : nil;
        }

        // 그림을 곱하지 않은 RGBA로 펴서 PNG로 짓는다. 창 계층이라 Skia 인코더를 부르지 않는다 (macOS와 같다).
        [[nodiscard]] NSData* encode_png(const ui_image& image, std::u8string& error)
        {
            SkBitmap pixels {};
            if (read_image_pixels(image, pixels, error) == false)
                return nil;
            const int width { pixels.width() };
            const int height { pixels.height() };
            if (width <= 0 || height <= 0)
            {
                error = u8"The clipboard image is empty.";
                return nil;
            }
            const std::size_t stride { static_cast<std::size_t>(width) * 4 };
            NSMutableData* const bytes { [NSMutableData dataWithLength:stride * static_cast<std::size_t>(height)] };
            const SkImageInfo information { SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
            if (pixels.readPixels(information, bytes.mutableBytes, stride, 0, 0) == false)
            {
                error = u8"Cannot copy the pixels of the clipboard image.";
                return nil;
            }
            CGDataProviderRef const provider { CGDataProviderCreateWithCFData((__bridge CFDataRef)bytes) };
            CGColorSpaceRef const space { CGColorSpaceCreateWithName(kCGColorSpaceSRGB) };
            CGImageRef const picture { CGImageCreate(static_cast<std::size_t>(width), static_cast<std::size_t>(height), 8, 32, stride, space,
                kCGBitmapByteOrderDefault | static_cast<CGBitmapInfo>(kCGImageAlphaLast), provider, nullptr, false, kCGRenderingIntentDefault)
            };
            CGColorSpaceRelease(space);
            CGDataProviderRelease(provider);
            if (picture == nullptr)
            {
                error = u8"Cannot build the clipboard image.";
                return nil;
            }
            NSData* const png { png_of_image(picture) };
            CGImageRelease(picture);
            if (png == nil)
                error = u8"Cannot encode the clipboard image as PNG.";
            return png;
        }

        // PNG가 아닌 그림(JPEG·HEIC·TIFF 등)을 PNG로 옮긴다 (Skia 코덱이 모든 형식을 읽지는 않는다).
        //  - 원본의 방향 태그를 픽셀에 적용해 편다. 새 PNG에는 방향 정보를 싣지 않아, 저장된 대로 펴면 세로 사진이 눕는다.
        //    `CGImageSourceCreateImageAtIndex`는 방향을 적용하지 않으므로 thumbnail 길을 쓴다. 최대 크기를 주지 않으면
        //    원본 크기 그대로다.
        [[nodiscard]] NSData* png_of_data(NSData* const encoded)
        {
            CGImageSourceRef const source { CGImageSourceCreateWithData((__bridge CFDataRef)encoded, nullptr) };
            if (source == nullptr)
                return nil;
            NSDictionary* const options { @{
                (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
                (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform : @YES,
            }
            };
            CGImageRef const picture { CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options) };
            CFRelease(source);
            NSData* const png { png_of_image(picture) };
            if (picture != nullptr)
                CGImageRelease(picture);
            return png;
        }
    }

    std::uint32_t clipboard_sequence()
    {
        return static_cast<std::uint32_t>(board().changeCount);
    }

    bool write_clipboard_text(const std::u8string& text)
    {
        NSString* const value { macos::make_ns_string(text) };
        if (value == nil)
            return false;
        UIPasteboard* const pasteboard { board() };
        const NSInteger before { pasteboard.changeCount };
        pasteboard.items = value.length > 0 ? @[ @{ UTTypeUTF8PlainText.identifier : value } ] : @[];
        // 빈 글은 클립보드를 비우는 것이라 되읽을 글이 없다 (`string`이 nil이다). 바뀐 횟수만 본다.
        if (value.length == 0)
            return pasteboard.changeCount != before;
        return pasteboard.changeCount != before && [pasteboard.string isEqualToString:value];
    }

    std::u8string read_clipboard_text(const bool multiline, const std::size_t max_units, std::size_t& rejected_units)
    {
        NSString* const text { board().string };
        const std::size_t units { multiline ? text.length : macos::single_line_paste_units<unichar>(text.length, [text](unichar* const buffer, const std::size_t begin, const std::size_t count) {
            [text getCharacters:buffer range:NSMakeRange(begin, count)];
        })
        };

        rejected_units = units > max_units ? units : 0;
        if (rejected_units != 0)
            return {};
        return macos::from_ns_string(units < text.length ? [text substringToIndex:units] : text);
    }

    bool write_clipboard_data(const clipboard_data_copy_request& request, std::u8string& error)
    {
        NSData* png { nil };
        if (request.image.valid())
        {
            if (png_signature(request.png))
                png = [NSData dataWithBytes:request.png.data() length:request.png.size()];
            else
                png = encode_png(request.image, error);
            if (png == nil)
                return false;
        }
        NSString* const text { request.text.empty() ? nil : macos::make_ns_string(request.text) };
        NSString* const html { request.html.empty() ? nil : macos::make_ns_string(request.html) };
        if (png == nil && text == nil && html == nil)
            return false;
        // 한 항목에 형식마다 값을 싣는다. 받는 앱이 고른다.
        NSMutableDictionary<NSString*, id>* const item { [NSMutableDictionary dictionary] };
        if (png != nil)
            item[UTTypePNG.identifier] = png;
        if (html != nil)
            item[UTTypeHTML.identifier] = html;
        if (text != nil)
            item[UTTypeUTF8PlainText.identifier] = text;
        board().items = @[ item ];
        return true;
    }

    clipboard_data read_clipboard_data(const std::uint32_t tag, const std::size_t max_text_units)
    {
        UIPasteboard* const source { board() };
        clipboard_data data {};
        data.tag = tag;
        data.sequence = clipboard_sequence();
        // UTF-8로 옮기기 전에 길이를 본다. 넘으면 서식 조각만 넣는 일도 없게 HTML도 싣지 않는다.
        if (NSString* const text { source.string }; text.length > max_text_units)
        {
            data.text_too_large = true;
            data.text_units = text.length;
        }
        else
        {
            data.text = macos::from_ns_string(text);
            if (NSData* const html { [source dataForPasteboardType:UTTypeHTML.identifier] }; html != nil)
                data.html = macos::from_ns_string([[NSString alloc] initWithData:html encoding:NSUTF8StringEncoding]);
        }
        NSData* image { [source dataForPasteboardType:UTTypePNG.identifier] };
        bool too_many_pixels { false };
        if (image == nil && source.hasImages)
        {
            // PNG가 없으면 실린 그림 형식 가운데 첫 것을 옮긴다.
            for (NSString* const type in source.pasteboardTypes)
            {
                UTType* const kind { [UTType typeWithIdentifier:type] };
                if (kind == nil || [kind conformsToType:UTTypeImage] == NO)
                    continue;
                if (NSData* const encoded { [source dataForPasteboardType:type] }; encoded != nil)
                {
                    // 바이트 상한을 넘은 것은 옮기지 않고 아래에서 거절한다. 그 안이라도 편 크기부터 본다.
                    if (encoded.length > max_clipboard_image_bytes)
                        image = encoded;
                    else if (const macos::picture_extent extent { macos::extent_of_picture(encoded) }; extent == macos::picture_extent::within_limit)
                        image = png_of_data(encoded);
                    else
                        too_many_pixels = extent == macos::picture_extent::over_limit;
                    break;
                }
            }
        }
        if (too_many_pixels)
        {
            data.image_format = clipboard_image_format::encoded;
            data.image_too_large = true;
        }
        else if (image != nil && image.length > 0)
        {
            data.image_format = clipboard_image_format::encoded;
            if (image.length > max_clipboard_image_bytes)
                data.image_too_large = true;
            else
            {
                const auto* const first { static_cast<const std::uint8_t*>(image.bytes) };
                data.image = std::make_shared<const std::vector<std::uint8_t>>(first, first + image.length);
            }
        }
        return data;
    }

    bool clipboard_has_image()
    {
        return board().hasImages;
    }
}
