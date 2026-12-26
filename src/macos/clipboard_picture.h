#pragma once

#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <cstdint>

// 붙여넣기 판의 그림을 PNG로 옮기는 일이다 (image-clipboard-design.md). 크기 검사는 macOS·iOS 클립보드가 함께 쓰고,
// 방향을 펴 옮기는 함수는 macOS 클립보드가 쓴다.
//  - 옮기는 일은 픽셀을 모두 펴고, 창 thread의 붙여넣기 길에서 돈다. 압축 바이트 수는 편 크기를 말해 주지 않는다.
namespace luil::macos {
    // 옮기는 그림의 픽셀 수 상한이다 (64 M). 디코더의 기본 원본 상한과 같은 값이다. 창 계층은 디코더를 링크하지 않고 앱이 푸는
    // 자리에서 거는 상한도 알 수 없어 따로 둔다.
    inline constexpr std::uint64_t max_converted_picture_pixels { 64u * 1024u * 1024u };

    enum class picture_extent
    {
        // 헤더에서 가로·세로를 읽지 못했다. 풀지 않는다.
        unreadable,
        within_limit,
        over_limit,
    };

    // 픽셀을 펴지 않고 헤더만 읽어 상한과 견준다.
    [[nodiscard]] inline picture_extent extent_of_picture(NSData* const encoded, const std::uint64_t max_pixels = max_converted_picture_pixels)
    {
        CGImageSourceRef const source { CGImageSourceCreateWithData((__bridge CFDataRef)encoded, nullptr) };
        if (source == nullptr)
            return picture_extent::unreadable;
        NSDictionary* const properties { CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr)) };
        CFRelease(source);
        NSNumber* const width { properties[(__bridge NSString*)kCGImagePropertyPixelWidth] };
        NSNumber* const height { properties[(__bridge NSString*)kCGImagePropertyPixelHeight] };
        const std::uint64_t columns { width.unsignedLongLongValue };
        const std::uint64_t rows { height.unsignedLongLongValue };
        if (columns == 0 || rows == 0)
            return picture_extent::unreadable;
        // 곱이 넘치지 않게 나눠 견준다.
        return columns > max_pixels / rows ? picture_extent::over_limit : picture_extent::within_limit;
    }

    // ImageIO의 방향 변환(`kCGImageSourceCreateThumbnailWithTransform`)은 가로·세로 해상도의 비까지 픽셀에 적용해, 두 해상도가
    // 다른 TIFF·JPEG의 픽셀 수가 바뀐다. 그런 그림은 두 해상도를 같게 적은 사본을 지어 답한다. 그 밖에는 원본 그대로다.
    //  - 받은 `source`는 이 함수가 놓거나 그대로 돌려준다. 답은 받은 쪽이 놓는다.
    [[nodiscard]] inline CGImageSourceRef without_pixel_aspect(CGImageSourceRef const source)
    {
        NSDictionary* const properties { CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr)) };
        NSNumber* const horizontal { properties[(__bridge NSString*)kCGImagePropertyDPIWidth] };
        NSNumber* const vertical { properties[(__bridge NSString*)kCGImagePropertyDPIHeight] };
        if (horizontal == nil || vertical == nil || [horizontal isEqualToNumber:vertical])
            return source;
        NSMutableData* const copy { [NSMutableData data] };
        CGImageDestinationRef const destination { CGImageDestinationCreateWithData((__bridge CFMutableDataRef)copy, CFSTR("public.tiff"), 1, nullptr) };
        if (destination == nullptr)
            return source;
        NSDictionary* const square { @{ (__bridge NSString*)kCGImagePropertyDPIWidth : @72, (__bridge NSString*)kCGImagePropertyDPIHeight : @72 } };
        CGImageDestinationAddImageFromSource(destination, source, 0, (__bridge CFDictionaryRef)square);
        const bool written { CGImageDestinationFinalize(destination) };
        CFRelease(destination);
        CGImageSourceRef const evened { written ? CGImageSourceCreateWithData((__bridge CFDataRef)copy, nullptr) : nullptr };
        if (evened == nullptr)
            return source;
        CFRelease(source);
        return evened;
    }

    // 원본의 방향 태그를 픽셀에 적용해 PNG로 옮긴다. 못 옮기면 nil이다. 픽셀 수는 원본 그대로다.
    //  - 새 PNG에는 방향 정보를 싣지 않아, 저장된 대로 펴면 방향 태그가 있는 그림이 눕는다. `CGImageSourceCreateImageAtIndex`는
    //    방향을 적용하지 않으므로 thumbnail 길을 쓴다. 최대 크기를 주지 않으면 원본 크기 그대로다.
    //  - 픽셀을 모두 펴므로 `extent_of_picture`로 상한을 먼저 본다.
    [[nodiscard]] inline NSData* upright_png_of_picture(NSData* const encoded)
    {
        CGImageSourceRef const original { CGImageSourceCreateWithData((__bridge CFDataRef)encoded, nullptr) };
        if (original == nullptr)
            return nil;
        CGImageSourceRef const source { without_pixel_aspect(original) };
        NSDictionary* const options { @{ (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways : @YES, (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform : @YES } };
        CGImageRef const picture { CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options) };
        CFRelease(source);
        if (picture == nullptr)
            return nil;
        NSMutableData* const png { [NSMutableData data] };
        bool written { false };
        if (CGImageDestinationRef const destination { CGImageDestinationCreateWithData((__bridge CFMutableDataRef)png, CFSTR("public.png"), 1, nullptr) }; destination != nullptr)
        {
            CGImageDestinationAddImage(destination, picture, nullptr);
            written = CGImageDestinationFinalize(destination);
            CFRelease(destination);
        }
        CGImageRelease(picture);
        return written ? png : nil;
    }
}
