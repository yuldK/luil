#include "macos/clipboard_picture.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#import <AppKit/AppKit.h>

#include <cstring>
#include <string>
#include <utility>

// 붙여넣기 그림의 크기를 헤더로만 보는 규칙과, PNG로 옮길 때의 방향이다. 시스템 클립보드는 건드리지 않는다.
TEST_CASE("Apple clipboard pictures are measured from their headers", "[macos][clipboard-picture]")
{
    NSBitmapImageRep* const representation { [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                                     pixelsWide:8
                                                                                     pixelsHigh:4
                                                                                  bitsPerSample:8
                                                                                samplesPerPixel:4
                                                                                       hasAlpha:YES
                                                                                       isPlanar:NO
                                                                                 colorSpaceName:NSDeviceRGBColorSpace
                                                                                    bytesPerRow:0
                                                                                   bitsPerPixel:0]
    };
    NSData* const tiff { representation.TIFFRepresentation };
    REQUIRE(tiff != nil);

    REQUIRE(luil::macos::extent_of_picture(tiff) == luil::macos::picture_extent::within_limit);
    REQUIRE(luil::macos::extent_of_picture(tiff, 32) == luil::macos::picture_extent::within_limit);
    REQUIRE(luil::macos::extent_of_picture(tiff, 31) == luil::macos::picture_extent::over_limit);
    NSData* const text { [@"not a picture" dataUsingEncoding:NSUTF8StringEncoding] };
    REQUIRE(luil::macos::extent_of_picture(text) == luil::macos::picture_extent::unreadable);
}

// 방향 태그가 없는 그림은 크기가 그대로다.
TEST_CASE("Apple clipboard pictures without an orientation keep their size as PNG", "[macos][clipboard-picture]")
{
    NSBitmapImageRep* const representation { [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                                     pixelsWide:640
                                                                                     pixelsHigh:400
                                                                                  bitsPerSample:8
                                                                                samplesPerPixel:4
                                                                                       hasAlpha:YES
                                                                                       isPlanar:NO
                                                                                 colorSpaceName:NSDeviceRGBColorSpace
                                                                                    bytesPerRow:0
                                                                                   bitsPerPixel:0]
    };
    NSData* const tiff { representation.TIFFRepresentation };
    REQUIRE(tiff != nil);

    NSData* const png { luil::macos::upright_png_of_picture(tiff) };
    REQUIRE(png != nil);
    NSBitmapImageRep* const moved { [NSBitmapImageRep imageRepWithData:png] };
    REQUIRE(moved.pixelsWide == 640);
    REQUIRE(moved.pixelsHigh == 400);
}

// 방향 태그 6은 저장된 픽셀을 시계 방향으로 90도 돌려 보이라는 뜻이다. 옮긴 PNG에는 태그가 없으므로 가로·세로가 바뀌어야 한다.
TEST_CASE("Apple clipboard pictures are turned upright when moved to PNG", "[macos][clipboard-picture]")
{
    NSBitmapImageRep* const representation { [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                                     pixelsWide:8
                                                                                     pixelsHigh:4
                                                                                  bitsPerSample:8
                                                                                samplesPerPixel:4
                                                                                       hasAlpha:YES
                                                                                       isPlanar:NO
                                                                                 colorSpaceName:NSDeviceRGBColorSpace
                                                                                    bytesPerRow:0
                                                                                   bitsPerPixel:0]
    };
    // 저장된 왼쪽 위 픽셀 하나만 불투명한 빨강이고 나머지는 투명하다.
    std::memset(representation.bitmapData, 0, static_cast<std::size_t>(representation.bytesPerRow * representation.pixelsHigh));
    [representation setColor:[NSColor colorWithDeviceRed:1.0 green:0.0 blue:0.0 alpha:1.0] atX:0 y:0];
    CGImageRef const picture { representation.CGImage };
    REQUIRE(picture != nullptr);

    NSMutableData* const tiff { [NSMutableData data] };
    CGImageDestinationRef const destination { CGImageDestinationCreateWithData((__bridge CFMutableDataRef)tiff, CFSTR("public.tiff"), 1, nullptr) };
    REQUIRE(destination != nullptr);
    NSDictionary* const properties { @{ (__bridge NSString*)kCGImagePropertyOrientation : @6 } };
    CGImageDestinationAddImage(destination, picture, (__bridge CFDictionaryRef)properties);
    REQUIRE(CGImageDestinationFinalize(destination));
    CFRelease(destination);

    NSData* const png { luil::macos::upright_png_of_picture(tiff) };
    REQUIRE(png != nil);
    NSBitmapImageRep* const turned { [NSBitmapImageRep imageRepWithData:png] };
    REQUIRE(turned.pixelsWide == 4);
    REQUIRE(turned.pixelsHigh == 8);
    // 시계 방향으로 돌면 왼쪽 위 픽셀은 오른쪽 위로 간다. 반대로 돌면 왼쪽 아래로 간다.
    NSColor* const corner { [[turned colorAtX:3 y:0] colorUsingColorSpace:NSColorSpace.sRGBColorSpace] };
    REQUIRE((corner != nil));
    CHECK(corner.alphaComponent > 0.9);
    CHECK(corner.redComponent > 0.8);
    CHECK(corner.greenComponent < 0.3);
    CHECK(corner.blueComponent < 0.3);
    CHECK([turned colorAtX:0 y:7].alphaComponent < 0.1);

    NSData* const text { [@"not a picture" dataUsingEncoding:NSUTF8StringEncoding] };
    REQUIRE(luil::macos::upright_png_of_picture(text) == nil);
}

// ImageIO의 방향 변환은 해상도 비까지 픽셀에 적용한다. 가로·세로 해상도가 다른 그림도 저장된 픽셀 수 그대로 옮겨야 한다.
TEST_CASE("Apple clipboard pictures keep their pixel count when the two resolutions differ", "[macos][clipboard-picture]")
{
    NSString* const type { GENERATE(0, 1) == 0 ? @"public.tiff" : @"public.jpeg" };
    const int orientation { GENERATE(1, 6) };
    const auto [horizontal, vertical] { GENERATE(std::pair { 72, 144 }, std::pair { 300, 72 }) };
    CAPTURE(std::string { type.UTF8String }, orientation, horizontal, vertical);
    NSBitmapImageRep* const representation { [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                                     pixelsWide:80
                                                                                     pixelsHigh:40
                                                                                  bitsPerSample:8
                                                                                samplesPerPixel:4
                                                                                       hasAlpha:YES
                                                                                       isPlanar:NO
                                                                                 colorSpaceName:NSDeviceRGBColorSpace
                                                                                    bytesPerRow:0
                                                                                   bitsPerPixel:0]
    };
    NSMutableData* const encoded { [NSMutableData data] };
    CGImageDestinationRef const destination { CGImageDestinationCreateWithData((__bridge CFMutableDataRef)encoded, (__bridge CFStringRef)type, 1, nullptr) };
    REQUIRE(destination != nullptr);
    NSDictionary* const properties {
        @{
            (__bridge NSString*)kCGImagePropertyDPIWidth : @(horizontal),
            (__bridge NSString*)kCGImagePropertyDPIHeight : @(vertical),
            (__bridge NSString*)kCGImagePropertyOrientation : @(orientation),
        }
    };
    CGImageDestinationAddImage(destination, representation.CGImage, (__bridge CFDictionaryRef)properties);
    REQUIRE(CGImageDestinationFinalize(destination));
    CFRelease(destination);

    NSData* const png { luil::macos::upright_png_of_picture(encoded) };
    REQUIRE(png != nil);
    NSBitmapImageRep* const moved { [NSBitmapImageRep imageRepWithData:png] };
    CHECK(moved.pixelsWide == (orientation == 6 ? 40 : 80));
    CHECK(moved.pixelsHigh == (orientation == 6 ? 80 : 40));
}
