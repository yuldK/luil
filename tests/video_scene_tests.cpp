// video 예제의 화면이다. `build_player`가 지은 tree를 그대로 읽는다.

#include "video/scene.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

TEST_CASE("Every element of the video example scene has an id of its own", "[video][scene]")
{
    // 빈 id를 여럿 쓰면 tree의 id가 겹쳐(`ui_tree::duplicate_ids`) 초점·보조 기술이 둘을 가르지 못한다.
    // 좁은 창은 조작 줄을 접고, 끝난 영상은 되감기 단추가, 자막이 있으면 자막 상자가 선다.
    for (const float width : { 880.0f, 320.0f })
        for (const luil::win32::media_state state : { luil::win32::media_state::playing, luil::win32::media_state::ended })
            for (const bool subtitle : { false, true })
            {
                video_demo::player_view view {};
                view.state = state;
                if (subtitle)
                    view.subtitle = u8"자막 한 줄";
                const luil::window_metrics metrics { .width = width, .height = 610.0f, .scale = 1.0f };
                const luil::ui_tree tree { luil::make_arranged_tree(video_demo::build_player(view, metrics), { 0.0f, 0.0f, width, 610.0f }, 1.0f) };
                CAPTURE(width, static_cast<int>(state), subtitle);
                CHECK(tree.duplicate_ids().empty());
                CHECK(tree.unarranged().empty());
            }
}
