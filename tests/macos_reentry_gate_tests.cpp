#include "macos/reentry_gate.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <vector>

// 맞추는 도중에 다시 불린 일을 미뤘다가 한 번 더 도는 규칙이다 (src/macos/reentry_gate.h). macOS host의 `reconcile_frame`이 쓴다.
TEST_CASE("work asked again while it runs waits and then sees the newest frame", "[macos][window]")
{
    luil::macos::reentry_gate gate {};
    int published { 1 };
    std::vector<int> begun {};
    std::vector<int> ended {};
    const auto reconcile = [&](const auto& self) -> void {
        do
        {
            const auto align = [&] {
                const int frame { published };
                begun.push_back(frame);
                if (frame == 1)
                {
                    // 창을 앞으로 내는 호출 안에서 알림이 두 번 왔고, 그 사이 새 frame이 실렸다.
                    published = 2;
                    self(self);
                    self(self);
                }
                ended.push_back(frame);
            };
            if (gate.run(align) == false)
                return;
        } while (gate.take_missed());
    };
    reconcile(reconcile);
    // 옛 frame을 다 맞춘 뒤에 새 frame을 맞춘다. 두 번 물어도 한 번만 더 돈다.
    CHECK(begun == std::vector { 1, 2 });
    CHECK(ended == std::vector { 1, 2 });
    CHECK_FALSE(gate.take_missed());
}

TEST_CASE("the reentry gate opens again after an exception", "[macos][window]")
{
    luil::macos::reentry_gate gate {};
    CHECK_THROWS_AS(gate.run([] { throw std::runtime_error { "window" }; }), std::runtime_error);
    int runs { 0 };
    CHECK(gate.run([&runs] { ++runs; }));
    CHECK(runs == 1);
    CHECK_FALSE(gate.take_missed());
}
