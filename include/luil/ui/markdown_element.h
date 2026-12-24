#pragma once

#include "luil/ui/text_layout.h"
#include "luil/ui/ui_tree.h"

#include <cstddef>
#include <unordered_map>

namespace luil {
    struct markdown_span
    {
        std::size_t begin { 0 };
        std::size_t end { 0 };
        bool bold { false };
        bool italic { false };
        bool code { false };
        bool strike { false };
        std::u8string link {};
        std::size_t link_id { 0 };
    };

    struct markdown_block
    {
        std::u8string text {};
        std::vector<markdown_span> spans {};
        unsigned heading { 0 };
        unsigned indent { 0 };
        bool quote { false };
        bool code { false };
        bool rule { false };
    };

    // 남의 마크다운을 읽을 때의 한도다. 구간이 링크 주소를 저마다 담으므로, 주소의 길이와 합을 묶지 않으면 짧은 글이
    // 글 크기의 수만 배에 이르는 메모리를 요구한다.
    struct markdown_limits
    {
        // 넘으면 해석하지 않고 원문을 서식 없는 블록 하나로 낸다.
        std::size_t max_bytes { std::size_t { 16 } * 1024 * 1024 };
        // 링크 주소 하나의 상한이다 (문자 참조를 푼 바이트). 넘는 링크는 글만 남는다.
        std::size_t max_link_bytes { std::size_t { 8 } * 1024 };
        // 구간들이 담는 주소 바이트의 합이다. 합이 이것을 넘게 하는 링크는 통째로 글만 남는다.
        std::size_t max_total_link_bytes { std::size_t { 4 } * 1024 * 1024 };
    };

    // CommonMark의 문단·제목·강조·코드·목록·인용·링크와 취소선을 파싱한다.
    // HTML은 글로 표시하며 이미지의 대체 글만 읽는다. 외부 자원을 가져오지 않는다.
    //  - 맞닿은 같은 서식의 구간은 하나로 합친다.
    //  - 링크 주소의 scheme은 거르지 않는다. 원문에 적힌 `javascript:`·`file:` 같은 주소가 그대로 온다.
    //  - `open_url`이 열지 않는 글자(빈칸·따옴표·`<`·`>`·백틱·제어 문자)가 든 주소는 링크가 아니라 글만 남는다.
    [[nodiscard]] std::vector<markdown_block> parse_markdown(std::u8string_view text, const markdown_limits& limits = {});

    struct markdown_config
    {
        std::u8string text {};
        float font_size { 12.0f };
        float line_height { 18.0f };
        float block_spacing { 8.0f };
        // 링크를 눌렀을 때 앱 액션을 만든다. 없으면 링크는 표시만 한다.
        //  - 주소는 원문 그대로이고 scheme은 거르지 않는다. `javascript:`·`file:`도 온다. 여는 앱은 `open_url`(http·https·mailto만
        //    연다)을 거치거나 scheme을 스스로 확인한다.
        std::function<input_action(std::u8string_view destination)> activate_link {};
        // 블록을 폭에서 접는 자리를 고르는 규칙이다 (line_break.h). 비면 앱 스타일의 `text.wrap_policy`다
        // (배치 문맥의 `style`, docs/wrap-policy-key-design.md). 적은 값이 스타일보다 앞선다.
        std::optional<text::line_break_policy> line_break {};
        // 링크에 머무를 때 뜨는 툴팁을 도착 주소로 짓는다 (예: "주소 — Ctrl+클릭"). 비면 주소 그대로가 툴팁이다.
        // 보이는 글이 주소와 다를 수 있어, 누르기 전에 갈 곳을 보인다.
        //  - 빈 글을 돌려주면 그 링크는 주소를 보이지 않는다 (앱 안 링크처럼). 보이는 글을 남이 쓰는 곳에서는 바깥
        //    주소를 감추지 않는다.
        //  - 보조 기술에는 툴팁이 링크의 도움말, 주소가 링크의 값으로 읽힌다. 감춘 링크는 둘 다 없다. 링크의 이름은 그대로
        //    보이는 글이다.
        //  - 툴팁이 있는 링크는 표시만 하더라도 hit 자리다 (누름이 아래 요소로 가지 않는다).
        std::function<std::u8string(std::u8string_view destination)> link_tooltip {};
    };

    // 선택·편집 상태가 없는 마크다운 본문이다. 링크는 자식 접근 요소이자 클릭 대상이다.
    //  - 보조 기술에는 묶음(`access_role::group`)이고, 그 안에 블록마다 조각 하나가 문서 순서로 선다. 제목은 수준을 단
    //    `heading`, 구분선은 `separator`, 나머지는 `static_text`다. 블록의 링크는 그 조각 바로 뒤에 선다.
    //  - 묶음의 이름은 `set_access_name`이다. 정하지 않으면 이름 없는 묶음이다.
    //  - `set_access_leaf(true)`면 문서 전체를 이름으로 읽는 `static_text` 하나다.
    //  - 조각의 id는 `<owner>/block/<차례>`다. 글이 끝에 붙는 동안 앞 조각의 id는 그대로다. 앞에 블록이 끼거나 빠지면 뒤의
    //    차례가 밀려, 화면 읽기의 자리는 같은 차례의 다른 블록에 선다.
    //  - `set_live_region`은 조각마다 걸린다. 새 글이 든 블록만 읽힌다. 차례가 밀렸을 뿐 글이 같은 조각과 빠진 블록은
    //    알리지 않고, 링크의 글은 블록의 글로 읽히므로 따로 알리지 않는다. 블록 여럿이 한꺼번에 들어오면 저마다 알린다.
    //  - 글은 `markdown_limits`의 기본 한도로 읽는다.
    class markdown_element final : public ui_element
    {
    public:
        markdown_element(ui_element_id id, markdown_config config);
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;
        [[nodiscard]] const std::vector<markdown_block>& blocks() const noexcept
        {
            return blocks_;
        }

    private:
        struct block_layout
        {
            text_layout text {};
            rect_f box {};
            zoom_point origin {};
        };
        [[nodiscard]] std::vector<block_layout> layout(const measure_context& context, float width) const;
        markdown_config config_ {};
        std::vector<markdown_block> blocks_ {};
        std::vector<block_layout> layouts_ {};
        // 블록마다 그 접근 조각의 자식 자리다.
        std::vector<std::size_t> parts_ {};
        // 구간의 `link_id`에서 그 링크 자식의 자리를 찾는다.
        std::unordered_map<std::size_t, std::size_t> links_ {};
    };

    // 마크다운을 논리 좌표로 측정·배치해 툴팁에 붙일 내용으로 만든다.
    //  - `style`은 이 tooltip을 다는 요소가 설 tree의 스타일이다. 내용은 주인이 tree에 들기 전에 지어지므로 저절로 닿지
    //    않는다. 주면 여러 줄 글의 줄바꿈 정책(`text.wrap_policy`)과 치수를 그 값으로 잰다. 비면 내장 스타일이다.
    [[nodiscard]] tooltip_config make_markdown_tooltip(
        markdown_config config, float width = 320.0f, tooltip_config appearance = {}, std::shared_ptr<const ui_style> style = {});
}
