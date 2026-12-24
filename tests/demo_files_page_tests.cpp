// 데스크톱 데모의 파일 페이지다. 감시기가 Win32 것이라 Windows 전용 test에서 읽는다.

#include "demo/files_page.h"

#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("The selection line of the files page names the picked rows as the list shows them", "[demo][files]")
{
    demo::files_page page {};
    const luil::ui_tree tree { luil::make_arranged_tree(page.build(800.0f, 600.0f, 1.0f), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f) };
    const luil::ui_element* const line { tree.find({ demo::kind_text, u8"files-selection" }) };
    REQUIRE(line != nullptr);
    REQUIRE(line->accessibility().name == u8"고른 것 3개: 파일 001.txt, 파일 002.txt, 파일 003.txt");
}
