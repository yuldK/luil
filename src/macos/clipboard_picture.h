#pragma once

#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <cstdint>

// 붙여넣기 판의 그림을 PNG로 옮기기 전에 크기를 본다 (image-clipboard-design.md). macOS·iOS 클립보드가 함께 쓴다.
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
}
