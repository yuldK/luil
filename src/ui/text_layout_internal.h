#pragma once

#include "luil/ui/text_layout.h"

#include <functional>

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
}
