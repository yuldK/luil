#include "host/popup_metrics.h"

#include "luil/app/app_host.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

// popup의 실제 크기·배율 통지다 (src/host/popup_metrics.h, popup-metrics-design.md).
//  - 크기는 host가 popup을 세운 물리 픽셀이다. 화면 배율은 앵커 표면(창 앵커)이나 항목이 선 화면(시스템 항목)의 것이다.
namespace {
    using luil::measure_popup;
    using luil::popup_metrics;
    using luil::popup_metrics_report;

    // 통지 하나를 받아 둔다.
    struct metrics_message
    {
        popup_metrics value {};
    };

    [[nodiscard]] popup_metrics_report subscribed()
    {
        popup_metrics_report report {};
        report.adopt([](const popup_metrics& metrics) { return luil::app_message { metrics_message { metrics } }; });
        return report;
    }

    // 통지가 났으면 그 값을 모은다. 나지 않았으면 거짓이다.
    bool collect(luil::app_message message, std::vector<popup_metrics>& delivered)
    {
        if (const metrics_message* const value { message.get<metrics_message>() }; value != nullptr)
        {
            delivered.push_back(value->value);
            return true;
        }
        return false;
    }
}

TEST_CASE("Popup metrics are the logical size times the scale of the display", "[popup][metrics]")
{
    // 같은 논리 크기라도 화면 배율마다 물리 크기가 다르다.
    CHECK(measure_popup(240.0f, 160.0f, 1.0f, 0, 0) == popup_metrics { 240.0f, 160.0f, 240.0f, 160.0f, 1.0f });
    CHECK(measure_popup(240.0f, 160.0f, 1.5f, 0, 0) == popup_metrics { 360.0f, 240.0f, 360.0f, 240.0f, 1.5f });
    CHECK(measure_popup(240.0f, 160.0f, 2.0f, 0, 0) == popup_metrics { 480.0f, 320.0f, 480.0f, 320.0f, 2.0f });
    CHECK(measure_popup(240.0f, 160.0f, 2.0f, 0, 0).clipped() == false);

    // 반올림한다 (125%의 홀수 논리 크기).
    CHECK(measure_popup(101.0f, 33.0f, 1.25f, 0, 0) == popup_metrics { 126.0f, 41.0f, 126.0f, 41.0f, 1.25f });

    // 배율이 없으면 1이고, 내용은 1픽셀보다 작지 않다.
    CHECK(measure_popup(240.0f, 160.0f, 0.0f, 0, 0).scale == 1.0f);
    CHECK(measure_popup(0.1f, 0.1f, 1.0f, 0, 0) == popup_metrics { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
}

TEST_CASE("Popup metrics tell the visible area from the content when the height is limited", "[popup][metrics]")
{
    // 작업 영역(1500픽셀)보다 긴 popup은 보이는 높이가 줄고 내용은 원래 크기다. 그 차이만큼 흘린다.
    const popup_metrics tall { measure_popup(240.0f, 4000.0f, 2.0f, 0, 1500) };
    CHECK(tall.width == 480.0f);
    CHECK(tall.height == 1500.0f);
    CHECK(tall.content_width == 480.0f);
    CHECK(tall.content_height == 8000.0f);
    CHECK(tall.clipped());

    // 한계가 내용보다 크면 줄지 않는다.
    CHECK(measure_popup(240.0f, 160.0f, 2.0f, 0, 1500).clipped() == false);
    // 너비도 한계를 둘 수 있다 (모바일 화면 폭).
    const popup_metrics narrow { measure_popup(500.0f, 100.0f, 3.0f, 1080, 0) };
    CHECK(narrow.width == 1080.0f);
    CHECK(narrow.content_width == 1500.0f);
    CHECK(narrow.clipped());
}

TEST_CASE("Popup metrics are reported when first placed and only when they change", "[popup][metrics]")
{
    std::vector<popup_metrics> delivered {};
    popup_metrics_report report { subscribed() };

    // 200% 화면에서 처음 선다.
    const popup_metrics retina { measure_popup(240.0f, 160.0f, 2.0f, 0, 0) };
    REQUIRE(collect(report.take(retina), delivered));
    // 같은 값의 frame(자리만 바뀐 것 포함)에는 다시 알리지 않는다.
    for (int round { 0 }; round < 3; ++round)
        CHECK(collect(report.take(retina), delivered) == false);

    // 논리 자리와 크기는 그대로인 채 100% 화면으로 옮긴다. 배율만 달라도 알린다.
    const popup_metrics standard { measure_popup(240.0f, 160.0f, 1.0f, 0, 0) };
    REQUIRE(collect(report.take(standard), delivered));
    CHECK(collect(report.take(standard), delivered) == false);
    // 150% 화면으로, 다시 200% 화면으로 옮긴다.
    REQUIRE(collect(report.take(measure_popup(240.0f, 160.0f, 1.5f, 0, 0)), delivered));
    REQUIRE(collect(report.take(retina), delivered));

    // 앱이 높이를 늘려 작업 영역에 걸리면 보이는 영역과 내용이 갈린다. 작업 영역이 다른 화면으로 옮겨 보이는 높이만 바뀌어도 알린다.
    REQUIRE(collect(report.take(measure_popup(240.0f, 4000.0f, 2.0f, 0, 1500)), delivered));
    REQUIRE(collect(report.take(measure_popup(240.0f, 4000.0f, 2.0f, 0, 2000)), delivered));

    REQUIRE(delivered.size() == 6);
    CHECK(delivered[0].scale == 2.0f);
    CHECK(delivered[1].scale == 1.0f);
    CHECK(delivered[1].width == 240.0f);
    CHECK(delivered[2].scale == 1.5f);
    CHECK(delivered[3] == retina);
    CHECK(delivered[4].height == 1500.0f);
    CHECK(delivered[4].content_height == 8000.0f);
    CHECK(delivered[5].height == 2000.0f);
}

TEST_CASE("Popups opened on displays of different scales report their own scale", "[popup][metrics]")
{
    // 판을 다시 만들면 새 통지 상태다. 같은 논리 크기라도 연 화면의 배율로 처음 알린다.
    std::vector<popup_metrics> delivered {};
    for (const float scale : { 2.0f, 1.0f, 1.5f })
    {
        popup_metrics_report report { subscribed() };
        REQUIRE(collect(report.take(measure_popup(240.0f, 160.0f, scale, 0, 0)), delivered));
        CHECK(collect(report.take(measure_popup(240.0f, 160.0f, scale, 0, 0)), delivered) == false);
    }
    REQUIRE(delivered.size() == 3);
    CHECK(delivered[0] == popup_metrics { 480.0f, 320.0f, 480.0f, 320.0f, 2.0f });
    CHECK(delivered[1] == popup_metrics { 240.0f, 160.0f, 240.0f, 160.0f, 1.0f });
    CHECK(delivered[2] == popup_metrics { 360.0f, 240.0f, 360.0f, 240.0f, 1.5f });
}

TEST_CASE("Popups without a metrics factory report nothing", "[popup][metrics]")
{
    // 구독하지 않은 popup은 지금까지와 같다.
    popup_metrics_report report {};
    const popup_metrics value { measure_popup(240.0f, 160.0f, 2.0f, 0, 0) };
    CHECK(report.take(value).empty());
    CHECK(report.reported().has_value() == false);

    // 나중에 구독하면 다음 배치에서 처음처럼 알린다.
    std::vector<popup_metrics> delivered {};
    report.adopt([](const popup_metrics& metrics) { return luil::app_message { metrics_message { metrics } }; });
    REQUIRE(collect(report.take(value), delivered));
    CHECK(collect(report.take(value), delivered) == false);

    // 구독을 끊으면 기록을 잊고, 다시 구독하면 같은 값도 다시 알린다.
    report.adopt({});
    CHECK(report.take(value).empty());
    report.adopt([](const popup_metrics& metrics) { return luil::app_message { metrics_message { metrics } }; });
    REQUIRE(collect(report.take(value), delivered));
    CHECK(delivered.size() == 2);

    // factory를 새 frame의 것으로 바꿔도(같은 구독) 기록은 남는다.
    report.adopt([](const popup_metrics& metrics) { return luil::app_message { metrics_message { metrics } }; });
    CHECK(collect(report.take(value), delivered) == false);
}
