#pragma once

#include "luil/app/file_dialog.h"

#include <optional>

namespace luil::ios {
    // 선택한 폴더를 벗어나는 이름을 거르고, 확장자가 없으면 첫 거르개의 첫 확장자(`*` 제외)를 붙인다.
    // 첫 거르개에 구체적인 확장자가 없으면 뒤 거르개를 보지 않고 이름 그대로다.
    [[nodiscard]] inline std::optional<std::u8string> save_file_name(const file_dialog_request& request)
    {
        auto name { request.default_name.empty() ? std::u8string { u8"Untitled" } : request.default_name };
        if (name.back() == u8'.' || name.find_first_of(u8"/\\:") != std::u8string::npos || name.find(char8_t {}) != std::u8string::npos)
            return std::nullopt;
        if (name.find(u8'.', 1) != std::u8string::npos || request.filters.empty())
            return name;
        for (const auto& pattern : request.filters.front().extensions)
        {
            const auto first { pattern.find_first_not_of(u8"*.") };
            if (first == std::u8string::npos)
                continue;
            const auto suffix { pattern.substr(first) };
            if (suffix.find_first_of(u8"/\\:*?") != std::u8string::npos || suffix.find(char8_t {}) != std::u8string::npos || suffix.back() == u8'.')
                return std::nullopt;
            return name + u8"." + suffix;
        }
        return name;
    }
}
