#include "host/webview_rules.h"

#include <algorithm>
#include <cstddef>

namespace luil {
    bool webview_scheme_allowed(const std::u8string_view scheme, const std::span<const std::u8string> allowed)
    {
        std::u8string lower { scheme };
        for (char8_t& letter : lower)
            if (letter >= u8'A' && letter <= u8'Z')
                letter = static_cast<char8_t>(letter - u8'A' + u8'a');
        if (lower.empty() || lower == u8"javascript")
            return false;
        if (allowed.empty())
            return lower == u8"https";
        return std::ranges::find(allowed, lower) != allowed.end();
    }

    bool webview_url_allowed(const std::u8string_view url, const std::span<const std::u8string> allowed)
    {
        const std::size_t colon { url.find(u8':') };
        if (colon == std::u8string_view::npos)
            return false;
        return webview_scheme_allowed(url.substr(0, colon), allowed);
    }

    webview_new_window_verdict judge_webview_new_window(const webview_policy& policy, const std::u8string_view url, const bool from_main_document, const bool user_gesture)
    {
        if (policy.open_new_windows_here == false)
            return webview_new_window_verdict::not_opened;
        if (from_main_document == false || user_gesture == false)
            return webview_new_window_verdict::not_main_gesture;
        if (webview_url_allowed(url, policy.allowed_schemes) == false)
            return webview_new_window_verdict::scheme_not_allowed;
        return webview_new_window_verdict::open_here;
    }

    std::u8string_view webview_new_window_block_reason(const webview_new_window_verdict verdict) noexcept
    {
        switch (verdict)
        {
        case webview_new_window_verdict::open_here:
            return {};
        case webview_new_window_verdict::not_opened:
            return u8"new windows are not opened";
        case webview_new_window_verdict::not_main_gesture:
            return u8"new windows are opened only from the main document's user gesture";
        case webview_new_window_verdict::scheme_not_allowed:
            return u8"scheme is not allowed";
        }
        return {};
    }
}
