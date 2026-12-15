#pragma once

#include "luil/app/webview.h"
#include "luil/ui/ui_element.h"

#include <optional>
#include <string>
#include <unordered_map>

namespace luil {
    class ui_tree;

    // 논리 초점과 페이지가 실제로 받은 초점을 구별한다. 아직 준비되지 않은 페이지는 다음 배치 때 다시 시도한다.
    class webview_focus_history
    {
    public:
        // `id`는 논리 초점이 선 웹뷰다 (없으면 빈 글). `shown`은 그 웹뷰가 지금 보이는가이고, `reachable`은 보이면서
        // 가려지지도 않았는가다.
        //  - 가려졌을 뿐 여전히 보이는 웹뷰(아래층의 한 귀퉁이를 토스트가 덮은 frame)는 페이지가 초점을 쥔 채다.
        //    넘긴 기록을 둔다 — 드러났다고 다시 넘기면 페이지 안에서 옮긴 초점이 첫 자리로 되돌아간다.
        //  - 감춘 웹뷰(스크롤 밖, 가려진 위층)는 페이지가 초점을 놓는다. 기록을 지워 돌아올 때 다시 넘긴다.
        //    그러지 않으면 논리 초점만 빈 자리표에 남아 키가 갈 곳이 없다.
        //  - 아직 넘기지 못한 웹뷰는 닿을 때까지 기다린다.
        template <typename Move>
        void deliver(const std::u8string& surface, const std::u8string& id, const bool shown, const bool reachable, Move&& move)
        {
            if (id.empty() || shown == false)
            {
                forget(surface);
                return;
            }
            if (const auto found { delivered_.find(surface) }; found != delivered_.end() && found->second == id)
                return;
            forget(surface);
            if (reachable && move(id))
                entered(surface, id);
        }

        void entered(const std::u8string& surface, const std::u8string& id)
        {
            delivered_.insert_or_assign(surface, id);
        }

        void forget(const std::u8string& surface)
        {
            delivered_.erase(surface);
        }

    private:
        std::unordered_map<std::u8string, std::u8string> delivered_ {};
    };

    // 웹뷰 하나가 이번 frame에 차지할 자리와, 그 자리에 구멍을 뚫을지다.
    //
    // 자리는 표면 client의 **물리 픽셀**이다 — tree의 좌표가 이미 배율을 곱한
    // 값이라 여기서 다시 곱하지 않는다.
    struct webview_layout
    {
        int x { 0 };
        int y { 0 };
        int width { 0 };
        int height { 0 };
        // 다섯 가림 표본이 모두 자리표에 닿았다. 두 층의 포인터 중계가 같은 값을 본다.
        bool uncovered { false };
        // 이 자리가 **배치된 배율**이다 (CSS 픽셀 = 물리 픽셀 / 이 값).
        //
        // 자리와 함께 실리는 이유: 둘은 같은 tree에서 나온 한 쌍이라야 한다.
        // 표면의 배율을 따로 물으면 `WM_DPICHANGED` 직후 아직 옛 배율로 배치된
        // tree의 자리에 새 배율이 붙어, 페이지가 좁은 뷰포트로 한 번 리플로하고
        // 새 tree가 오면 다시 한 번 한다. 자리표가 배치될 때의 배율을 그대로
        // 실으면 어긋난 쌍이 생길 길이 없다 (webview-composition-design.md).
        float scale { 1.0f };
        webview_layer layer { webview_layer::underlay };

        [[nodiscard]] bool punch_hole() const noexcept
        {
            return layer == webview_layer::underlay && uncovered;
        }

        // 그릴 자리가 있는가다. 거짓이면 웹뷰를 감춘다.
        [[nodiscard]] bool visible() const noexcept
        {
            return width > 0 && height > 0 && (uncovered || layer == webview_layer::underlay);
        }

        [[nodiscard]] bool operator==(const webview_layout&) const noexcept = default;
    };

    // 자리표의 보이는 사각형과 창 크기로 이번 frame의 자리를 정한다.
    //
    // `visible`은 `ui_tree::visible_bounds`가 답한 값이다 — 조상의 잘라내기가
    // 이미 반영되어 있어 흘리는 창 안의 웹뷰가 저절로 잘린다. 값이 없으면
    // 자리표가 tree에 없거나 통째로 잘린 것이다.
    //
    // `occluded`는 그 자리 위에 **불투명한 것이 있는가**다. 판정은 tree가 하고
    // (웹뷰 자리에서 `hit_test`가 자리표 자신을 돌려주는가) 이 함수는 그 답을
    // 받기만 한다 — 그래야 이 함수가 tree도 창도 모른 채로 test된다.
    //
    // 가려지면 아래층은 자리를 유지하고 구멍만 닫는다. 위층은 controller를 숨긴다.
    //  - 1차는 **전부 아니면 전무**다. 토스트가 모서리만 덮어도 통째로 안 뚫는다.
    //    걸치는 것을 rect 차집합으로 빼는 것은 오버레이가 여럿이면 rect 목록의
    //    차집합이 되고, 그것이 곧 layer다.
    //
    // `scale`은 자리표가 배치된 배율이다 — 그 자리를 낸 tree의 것이지 표면의
    // 것이 아니다 (`webview_layout::scale`). 0 이하는 1로 본다.
    [[nodiscard]] webview_layout plan_webview_layout(
        const std::optional<rect_f>& visible, int client_width, int client_height, bool occluded, float scale, webview_layer layer = webview_layer::underlay) noexcept;

    // 자리표 위에 무엇이 덮였는가다 (`plan_webview_layout`의 `occluded`). 자리표의 보이는 사각형 다섯 지점(가운데와 안쪽
    // 1px의 네 모서리)에서 hit test가 모두 자리표 자신을 돌려주면 아무것도 덮지 않은 것이다.
    //  - 다섯 점은 **전부 아니면 전무**의 값싼 근사다. 걸치는 것을 rect 차집합으로 빼는 것은 오버레이가 여럿이면 layer가
    //    되므로 짓지 않았다 (webview-composition-design.md).
    //  - 자리표가 없거나 보이는 사각형이 없으면 가려진 것으로 본다.
    //  - tree를 받는 판정이라 `plan_webview_layout`과 따로 둔다. 그쪽은 tree도 창도 모른 채로 test된다.
    [[nodiscard]] bool webview_placeholder_occluded(const ui_tree& tree, const ui_element* placeholder, const std::optional<rect_f>& visible) noexcept;

    // 표면 client의 포인터 하나를 웹뷰 자리에 비추어 본 것이다.
    struct webview_pointer
    {
        // 포인터가 웹뷰의 표시 영역에 있는지 나타낸다.
        // 크기 0인 웹뷰 자식 창 대신 부모 창이 마우스를 받아 SendMouseInput으로 중계한다.
        // 중계한 포인터 입력은 luil tree에 중복 전달하지 않는다.
        bool inside { false };
        // **웹뷰 왼쪽 위 기준** 좌표다 (물리 픽셀).
        // `inside`가 거짓이면 뜻이 없다.
        int x { 0 };
        int y { 0 };
    };

    // 표면 client 좌표를 웹뷰 자리 기준으로 옮긴다.
    //
    // 자리가 없으면(`layout.visible()`이 거짓) 언제나 바깥이다 — 감춰진 웹뷰가
    // 포인터를 먹지 않는다.
    // 누름을 시작한 웹뷰는 캡처 동안 사각형 밖의 이동과 뗌도 받는다.
    [[nodiscard]] webview_pointer translate_webview_pointer(const webview_layout& layout, int client_x, int client_y, bool captured = false) noexcept;
}
