#pragma once

// 웹뷰 페이지다: 탭 하나에 문서 하나씩, 갈래가 다른 문서들을 나란히 놓는다.
//
// **탭마다 그리는 쪽이 다르다.** HTML은 웹뷰가 풀고, 글과 그림은 우리 element가
// 그린다 — 그것이 이 페이지가 보이려는 것이다. 웹뷰 탭을 떠나면 웹뷰는 tree에서
// 자리표가 빠져 저절로 감춰지고, 돌아오면 읽던 문서가 그대로 있다. 웹뷰를 떠 있는 판에 붙여 두면
// (`webview_floating_toggle_intent`) 자리표가 판 안에 있어 어느 탭에서든 본문 위에 떠 있다.
//
// 여는 것을 **우리 서버**로 두는 이유는 예제가 인터넷·회사 프록시·남의 API 사정에
// 흔들리면 예제가 아니어서다 (network_page와 같은 판단이다).

#include "demo/common.h"
#include "luil/app/webview.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_element.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace demo {
    // --- 이 페이지의 메시지 ---
    struct webview_tab_select_intent
    {
        std::u8string key {};
    };

    // 웹뷰가 낸 일이다 (라이브러리가 `on_event`로 만들어 준다).
    struct webview_report_intent
    {
        luil::webview_event event {};
    };

    // 새 창 요청을 이 웹뷰에서 열지를 바꾼다 (`webview_policy::open_new_windows_here`).
    struct webview_new_window_toggle_intent
    {
        bool open { false };
    };

    // 웹뷰를 자리표 위에 얹을지(위층) 아래에 깔지(아래층)를 바꾼다 (`ui_webview::layer`).
    struct webview_layer_toggle_intent
    {
        bool overlay { true };
    };

    // 웹뷰를 내용 위에 떠 있는 판에 붙인다 (웹 페이지의 떠 있는 위젯 같은 것이다).
    //
    // 판은 창이 아니라 **같은 tree의 element**다. 다른 내용 위에 겹쳐 놓일 뿐이라 창 client 밖으로 나가지 못하고,
    // 웹뷰는 판 안의 자리표가 배치된 자리를 그대로 따라간다. popup 표면과 다른 점이 그것이다.
    struct webview_floating_toggle_intent
    {
        bool floating { false };
    };

    // 떠 있는 판을 붙일 모서리다. 두 값이 네 모서리를 가른다.
    struct webview_floating_corner_intent
    {
        bool left { false };
        bool top { false };
    };

    // 웹뷰를 따로 띄운 창(보조 창)에 둔다. 창을 닫으면 본문으로 돌아온다 (`ui_webview::anchor`가 그 창).
    struct webview_window_toggle_intent
    {
        bool open { false };
    };

    // 앱이 페이지로 글을 보낸다 (`ui_webview::post_message`). 거짓이면 받을 출처를 틀리게 적어, 보내지 않았다는 알림을 본다.
    struct webview_post_intent
    {
        bool matching_origin { true };
    };

    // 웹뷰 창의 크기·배율이 정해졌다.
    struct webview_window_metrics_intent
    {
        float width { 0.0f };
        float height { 0.0f };
        float scale { 1.0f };
    };

    class webview_page : public styled_page
    {
    public:
        bool handle(const luil::app_message& message);
        [[nodiscard]] std::unique_ptr<luil::ui_element> build(float width, float height, float scale);

        // 되돌이 서버의 뿌리다. 서버가 서기 전에는 비어 있다.
        void set_base_url(std::u8string url);
        // 실행 파일 옆 `assets/`에서 그림 문서를 읽는다 (logic thread에서 한 번).
        void load_assets();

        // 이 frame에 실을 웹뷰다.
        //  - 웹뷰 탭이 아니어도 **싣고 있는다.** 목록에서 빼면 웹뷰가 사라지고 읽던
        //    문서도 함께 사라진다. 자리표가 없는 frame에서는 자리가 없어 저절로
        //    감춰질 뿐이다.
        //  - 브라우저 프로세스가 죽은 뒤에는 **다른 id로** 싣는다. 목록에서 뺐다가
        //    다시 싣는 것과 같은 일이고, 그것이 라이브러리가 새로 세우는 계기다
        //    (webview.h의 `browser_process_failed`).
        [[nodiscard]] std::optional<luil::ui_webview> webview() const;
        // 웹뷰를 따로 띄운 창이다. 켜 둔 동안 웹뷰는 그 창의 자리표에 선다.
        //  - `style`은 셸이 주 tree에 실은 스타일이다. 창 tree에 싣는다. 비었으면 내장 스타일이다.
        [[nodiscard]] std::vector<luil::ui_window> make_windows(const std::shared_ptr<const luil::ui_style>& style = {}) const;

    private:
        // 탭 하나다.
        struct tab
        {
            std::u8string key {};
            std::u8string label {};
            // 비어 있지 않으면 웹뷰 탭이고, 이 경로를 연다 (뿌리에 붙는다).
            std::u8string path {};
        };

        [[nodiscard]] const tab* selected() const;

        std::vector<tab> tabs_ {};
        std::u8string selected_ { u8"doc" };
        std::u8string base_url_ {};
        std::u8string user_data_folder_ {};
        std::u8string requested_url_ {};
        std::uint64_t navigate_revision_ { 0 };
        // 지금 frame에 싣는 글이다. 웹뷰를 새로 세우면 revision을 0으로 돌려 지난 글이 새 웹뷰로 가지 않게 하고,
        // 다음 글은 보낸 수(`posts_`)에서 이어 센다.
        std::uint64_t posts_ { 0 };
        std::uint64_t post_revision_ { 0 };
        std::u8string post_message_ {};
        std::u8string post_origin_ {};
        // 마지막 사건 넷이다 (새것이 위). 하나만 두면 항해 끝이 그 앞의 권한 거절을
        // 곧바로 덮어 무엇이 있었는지 보이지 않는다.
        std::vector<std::u8string> recent_events_ {};
        bool open_new_windows_here_ { false };
        // 위층이면 페이지가 자리표 위에 얹히고, 아니면 자리표를 비운 구멍 아래에 깔린다. 같은 웹뷰가 층만 옮긴다.
        bool overlay_ { true };
        // 켜면 웹뷰의 자리표가 본문 대신 떠 있는 판 안에 선다. 판은 어느 탭에서든 본문 위에 떠 있다.
        bool floating_ { false };
        bool floating_left_ { false };
        bool floating_top_ { false };
        // 켜면 웹뷰가 본문 대신 따로 띄운 창에 선다. 떠 있는 판보다 앞선다.
        bool window_open_ { false };
        webview_window_metrics_intent window_metrics_ {};
        // 브라우저 프로세스가 죽은 횟수다. 웹뷰의 id에 붙여 **다른 웹뷰로** 다시 싣는다 —
        // 목록에서 뺐다가 다시 싣는 것과 같은 일을 한 frame에 한다 (webview.h).
        unsigned generation_ { 0 };
        [[nodiscard]] std::u8string webview_id() const;
        luil::ui_image picture_ {};
        // 읽지 못한 이유다 (값이지 글이 아니다 — `luil::image_decode_error`).
        // 이 페이지는 그림이 서지 않으면 빈 칸을 보이므로 화면에 적지는 않지만,
        // 이유를 버리면 "왜 안 뜨는가"가 디버거에서도 사라진다.
        luil::image_decode_error picture_error_ {};
    };
}
