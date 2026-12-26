#pragma once

#include "luil/app/file_dialog.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace luil::macos {
    // 패널에 거는 거르개다. AppKit을 모르는 값 규칙이라 다른 플랫폼에서도 시험한다.
    struct panel_filter
    {
        // 점과 별표를 뗀 확장자들이다. 비었으면 거르지 않는다. 저장 패널은 확장자 없이 쓴 이름에 첫 항목이
        // 가리키는 형식의 대표 확장자를 붙인다 (`jpg`를 주면 `jpeg`가 붙을 수 있다).
        std::vector<std::u8string> extensions {};
        // 목록에 없는 확장자도 받는다. 시스템이 아는 확장자면 저장 패널이 쓴 그대로 둘지 먼저 묻는다.
        bool other_extensions_allowed { false };
    };

    // 거르개의 확장자들을 합친다 (`*.png`, `.png`, `png`를 같게 본다).
    //  - `*`가 하나라도 있으면 거르지 않는다. 저장은 그때도 첫 거르개의 첫 확장자를 붙여야 하므로, 첫 거르개에 그런 것이
    //    있으면 확장자들을 남기고 다른 확장자도 받게 한다 (목록에 없는 확장자면 패널이 그대로 쓸지 묻는다). 형식을 하나도 걸지
    //    않은 저장 패널은 묻지 않는 대신 확장자를 붙이지 않는다.
    [[nodiscard]] inline panel_filter panel_filter_of(const file_dialog_request& request)
    {
        std::vector<std::u8string> extensions {};
        bool everything { request.filters.empty() };
        bool first_filter_names_one { false };
        for (std::size_t index { 0 }; index < request.filters.size(); ++index)
            for (const std::u8string& pattern : request.filters[index].extensions)
            {
                const std::size_t first { pattern.find_first_not_of(u8"*.") };
                if (first == std::u8string::npos)
                {
                    everything = true;
                    continue;
                }
                extensions.push_back(pattern.substr(first));
                if (index == 0)
                    first_filter_names_one = true;
            }
        if (everything == false)
            return { std::move(extensions), false };
        if (request.kind == file_dialog_kind::save && first_filter_names_one)
            return { std::move(extensions), true };
        return {};
    }
}
