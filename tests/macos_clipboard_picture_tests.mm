#include "macos/clipboard_picture.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>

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

    NSData* const text { [@"not a picture" dataUsingEncoding:NSUTF8StringEncoding] };
    REQUIRE(luil::macos::upright_png_of_picture(text) == nil);
}
