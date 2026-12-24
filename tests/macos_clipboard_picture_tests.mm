#include "macos/clipboard_picture.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>

// 붙여넣기 그림의 크기를 헤더로만 보는 규칙이다. 시스템 클립보드는 건드리지 않는다.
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
                                                                                   bitsPerPixel:0] };
    NSData* const tiff { representation.TIFFRepresentation };
    REQUIRE(tiff != nil);

    REQUIRE(luil::macos::extent_of_picture(tiff) == luil::macos::picture_extent::within_limit);
    REQUIRE(luil::macos::extent_of_picture(tiff, 32) == luil::macos::picture_extent::within_limit);
    REQUIRE(luil::macos::extent_of_picture(tiff, 31) == luil::macos::picture_extent::over_limit);
    NSData* const text { [@"not a picture" dataUsingEncoding:NSUTF8StringEncoding] };
    REQUIRE(luil::macos::extent_of_picture(text) == luil::macos::picture_extent::unreadable);
}
