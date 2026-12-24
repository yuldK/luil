#pragma once

#include "luil/ui/text_layout.h"

#include <algorithm>
#include <functional>
#include <vector>

namespace luil {
    // Skia 객체는 native 구현에만 둔다. 기하 시험은 이 불변 payload를 요구하지 않는다.
    struct text_layout_draw_data
    {
        virtual ~text_layout_draw_data() = default;
        virtual void draw(SkCanvas&, zoom_point origin, const SkPaint&, std::size_t begin, std::size_t end) const = 0;
        [[nodiscard]] virtual std::size_t storage_bytes() const noexcept = 0;
        [[nodiscard]] virtual text_layout relayout(text_layout_request request) const = 0;
    };
    struct text_layout_segment
    {
        float width { 0.0f };
        float height { 0.0f };
        float baseline { 0.0f };
        rect_f ink_bounds {};
        float ascent { 0.0f };
        float descent { 0.0f };
        std::vector<text_layout_cluster> clusters {};
        std::vector<text_layout_stop> ligature_stops {};
        std::vector<text_layout_run> runs {};
        std::shared_ptr<const text_layout_draw_data> drawing {};
    };
    struct text_layout_data
    {
        std::u8string text {};
        text_layout_backend backend { text_layout_backend::unavailable };
        text_layout_size size {};
        std::vector<text_layout_line> lines {};
        std::vector<text_layout_cluster> clusters {};
        std::vector<text_layout_run> runs {};
        std::vector<text_layout_stop> stops {};
        std::vector<std::shared_ptr<const text_layout_draw_data>> drawings {};
        bool approximate { false };
        // 물리 픽셀 글자 크기다. 줄 끝 선택 표시처럼 배율을 따라야 하는 장식의 기준이다.
        float font_size { 12.0f };
    };
    struct text_layout_access
    {
        [[nodiscard]] static text_layout make(std::shared_ptr<const text_layout_data> data)
        {
            text_layout value {};
            value.data_ = std::move(data);
            return value;
        }
        [[nodiscard]] static const text_layout_data* get(const text_layout& value) noexcept { return value.data_.get(); }
    };
    [[nodiscard]] text_layout remake_text_layout(const text_layout& reference, text_layout_request request);
    // 기하가 같은 요청을 같은 값으로 맞춘다. cache key가 NaN이면 같은 요청도 영영 맞지 않는다.
    void normalize_text_layout_request(text_layout_request& request) noexcept;
    using text_layout_shaper = std::function<text_layout_segment(std::u8string_view text, std::size_t document_offset)>;
    using text_layout_ruler = std::function<float(std::u8string_view text)>;
    // `ruler`가 비면 문단을 한 번 shape해 그 cluster의 폭으로 줄 끝을 찾는다. shape 한 번이 문단 길이에 비례하는 native 길이다.
    // `ruler`가 있으면 접을 때 문단을 통째로 shape하지 않고 줄 처음부터 잰 폭으로 줄 끝을 찾는다. shape가 글자소마다 앞부분을
    // 재는 측정기 길은 문단을 통째로 shape하면 길이의 제곱만큼 잰다.
    [[nodiscard]] text_layout build_text_layout(text_layout_request request, text_layout_backend backend, const text_layout_shaper& shape, const text_layout_ruler& ruler = {});
    // 측정기로 접은 줄의 범위와 폭만 구한다. 글자소마다의 caret 자리를 재지 않으므로 줄만 쓰는 글(`text_block`)이 부른다.
    //  - 줄의 범위와 폭은 같은 요청의 `make_text_layout(request, measurer)`와 같다.
    [[nodiscard]] std::vector<text_layout_line> measure_text_lines(text_layout_request request, const text_measurer& measurer);

    // 화면 줄 하나에서 구간이 차지하는 가로 조각이다 (그 줄의 왼쪽 끝 기준 픽셀).
    struct text_row_piece
    {
        float left { 0.0f };
        float right { 0.0f };
    };

    // 줄의 caret이 원문 순서대로 오른쪽으로만 나아가는가다. 배치가 없는 줄(측정기 길)도 그렇다.
    //  - 거짓이면 오른쪽에서 왼쪽으로 쓰는 글자가 든 줄이다. 구간의 두 caret 사이가 구간의 자리가 아니거나 뒤집혀 있다.
    [[nodiscard]] inline bool text_row_advances_right(const text_layout& layout) noexcept
    {
        return std::ranges::all_of(layout.lines(), &text_layout_line::increasing);
    }

    // 화면 줄의 구간 [from, to)이 선 조각이다 (줄 안의 offset). 입력 칸의 바탕, 글자색의 자름, 밑줄, 링크의 누름 자리가 함께 쓴다.
    //  - 오른쪽에서 왼쪽으로 쓰는 글자가 든 줄은 선택 바탕과 같은 `selection_rects`가 나눈다. 두 방향이 섞였으면 한 구간이 여러
    //    조각으로 갈라지고, 한 방향뿐이어도 조각이 바로 서서 줄의 오른쪽 끝에 닿았는지 알 수 있다. 빈 구간은 조각이 없다.
    //  - 그 밖의 줄은 두 caret 사이의 조각 하나다. 빈 구간도 폭이 0인 조각을 내어 줄 바꿈 칸이 붙을 자리를 준다.
    template<typename position_function>
    [[nodiscard]] std::vector<text_row_piece> text_row_pieces(const text_layout& layout, const std::size_t from, const std::size_t to, const position_function& position)
    {
        if (text_row_advances_right(layout))
            return { { position(from), position(to) } };
        std::vector<text_row_piece> pieces {};
        if (from < to)
        {
            for (const auto& part : layout.selection_rects(from, to))
                pieces.push_back({ part.x, part.x + part.width });
        }
        return pieces;
    }

    // 화면 줄의 구간 [from, to)이 닿는 왼쪽 끝과 오른쪽 끝이다. IME 후보 창과 보조 기술에 구간의 자리를 답할 때 쓴다.
    //  - 사각형 하나로 답해야 하는 자리라, 여러 조각으로 갈라진 구간은 조각을 모두 품는다. 그 사이의 남의 글자도 든다.
    //  - 빈 구간은 caret 자리다.
    template<typename position_function>
    [[nodiscard]] text_row_piece text_row_extent(const text_layout& layout, const std::size_t from, const std::size_t to, const position_function& position)
    {
        const auto pieces { text_row_pieces(layout, from, to, position) };
        if (pieces.empty())
            return { position(from), position(to) };
        text_row_piece extent { pieces.front() };
        for (const auto& piece : pieces)
        {
            extent.left = std::min(extent.left, piece.left);
            extent.right = std::max(extent.right, piece.right);
        }
        return extent;
    }
}
