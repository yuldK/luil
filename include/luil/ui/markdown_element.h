#pragma once

#include "luil/ui/text_layout.h"
#include "luil/ui/ui_tree.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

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

    // 긴 본문을 frame마다 다시 해석하고 다시 배치하지 않게 하는 자리다. 앱이 하나 쥐고 같은 본문의 `markdown_config::cache`에
    // frame마다 넘긴다. 넘기지 않으면 tree를 지을 때마다 글을 해석하고, 블록이 전역 배치 cache(512항목)보다 많은 글은
    // 블록을 모두 다시 shape한다.
    //  - 글이 같으면 해석한 블록을 다시 쓴다. 블록 배치는 폭, 배율, 시스템 글자 크기를 따른 `font_size`와 `line_height`,
    //    `block_spacing`, 줄 나눔 정책, 글꼴 판(`text_layout_revision`), 주입한 측정기의 표본 폭이 모두 같을 때 다시 쓴다.
    //  - 배치는 두 벌까지 쥔다. `preferred_size`와 `arrange`가 다른 폭으로 묻는 자리를 위해서다. 글이 바뀌면 옛 글의 배치를 놓는다.
    //  - 본문 하나에 하나다. 본문 둘이 나눠 쓰면 서로의 것을 밀어낸다.
    //  - 배치(logic thread)에서만 쓴다. 안의 잠금이 한 번에 배치 하나만 들인다.
    class markdown_cache
    {
    public:
        // 지금까지 글을 해석한 횟수와 블록 하나를 배치한 횟수다 (test·진단용).
        [[nodiscard]] std::size_t parse_count() const;
        [[nodiscard]] std::size_t block_layout_count() const;
        // 지금 쥐고 있는 블록 배치의 수다 (test·진단용). 두 벌을 쥐면 두 벌을 더해 센다.
        [[nodiscard]] std::size_t held_block_count() const;

    private:
        friend class markdown_element;

        struct block_layout
        {
            text_layout text {};
            rect_f box {};
            zoom_point origin {};
        };
        // 시스템 글자 크기를 따르고 화면 배율을 곱한 크기다 (물리 픽셀).
        //  - `font`의 첫 값이 본문이고 그 뒤가 제목 수준 1~6이다. 시스템의 표는 비례하지 않을 수 있어 본문 하나로는 제목의
        //    크기를 알 수 없다.
        //  - 배치하기 전에 모두 정해 열쇠와 배치가 같은 값을 쓴다. 표는 다른 thread에서 바뀔 수 있어, 배치 도중에 다시 읽으면
        //    둘이 어긋난다.
        struct text_sizes
        {
            std::array<float, 7> font {};
            float line_height { 0.0f };

            [[nodiscard]] bool operator==(const text_sizes&) const = default;
        };
        // 블록 배치를 정하는 값이다. `blocks`는 배치한 블록들이고, 그것을 쥐고 있어 주소가 다른 글에 다시 쓰이지 않는다.
        struct layout_key
        {
            std::shared_ptr<const std::vector<markdown_block>> blocks {};
            float width { 0.0f };
            float scale { 0.0f };
            text_sizes sizes {};
            float block_spacing { 0.0f };
            text::line_break_policy line_break {};
            std::uint64_t revision { 0 };
            bool measured { false };
            float sample_width { 0.0f };

            [[nodiscard]] bool operator==(const layout_key&) const = default;
        };
        struct layout_set
        {
            layout_key key {};
            std::vector<block_layout> blocks {};
            std::uint64_t used { 0 };
        };

        mutable std::mutex mutex_ {};
        std::u8string text_ {};
        std::shared_ptr<const std::vector<markdown_block>> parsed_ {};
        std::array<std::optional<layout_set>, 2> layouts_ {};
        std::uint64_t clock_ { 0 };
        std::size_t parse_count_ { 0 };
        std::size_t block_layout_count_ { 0 };
    };

    struct markdown_config
    {
        std::u8string text {};
        // 본문의 글자 크기와 줄 높이, 블록 사이의 간격이다 (논리 픽셀). 제목은 본문보다 수준에 따라 1~6 크다.
        //  - 글자 크기와 줄 높이는 시스템 글자 크기를 따른다 (`scaled_font_size`). 간격과 코드 블록의 여백은 그대로다.
        //  - 줄 높이는 그 글자 크기의 1.5배보다 작아지지 않는다.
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
        // 해석한 블록과 블록 배치를 frame 사이에 쥐는 곳이다 (`markdown_cache`). 긴 본문만 넘긴다.
        std::shared_ptr<markdown_cache> cache {};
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
            return *blocks_;
        }

    private:
        using block_layout = markdown_cache::block_layout;
        // `config_.cache`가 있으면 같은 글의 해석을 다시 쓴다.
        [[nodiscard]] static std::shared_ptr<const std::vector<markdown_block>> parsed(const markdown_config& config);
        // `config_.cache`가 있으면 같은 조건의 배치를 다시 쓴다.
        [[nodiscard]] std::vector<block_layout> layout(const measure_context& context, float width) const;
        [[nodiscard]] std::vector<block_layout> layout_blocks(const measure_context& context, float width, const markdown_cache::text_sizes& sizes) const;
        [[nodiscard]] markdown_cache::text_sizes text_sizes_at(float scale) const noexcept;
        markdown_config config_ {};
        // cache와 나눠 쥐는 블록이다. 접근 조각이 이 안의 블록을 가리킨다.
        std::shared_ptr<const std::vector<markdown_block>> blocks_ {};
        std::vector<block_layout> layouts_ {};
        // 블록마다 그 접근 조각의 자식 자리다.
        std::vector<std::size_t> parts_ {};
        // 구간의 `link_id`에서 그 링크 자식의 자리를 찾는다.
        std::unordered_map<std::size_t, std::size_t> links_ {};
    };

    // 마크다운을 논리 좌표로 측정·배치해 툴팁에 붙일 내용으로 만든다.
    //  - 높이는 지을 때의 시스템 글자 크기로 정해진다. 글자 크기가 바뀌면 다른 화면처럼 새 frame에서 다시 짓는다.
    //  - `style`은 이 tooltip을 다는 요소가 설 tree의 스타일이다. 내용은 주인이 tree에 들기 전에 지어지므로 저절로 닿지
    //    않는다. 주면 여러 줄 글의 줄바꿈 정책(`text.wrap_policy`)과 치수를 그 값으로 잰다. 비면 내장 스타일이다.
    [[nodiscard]] tooltip_config make_markdown_tooltip(
        markdown_config config, float width = 320.0f, tooltip_config appearance = {}, std::shared_ptr<const ui_style> style = {});
}
