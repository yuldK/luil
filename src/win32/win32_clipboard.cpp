#include "win32/win32_clipboard.h"

#include "win32/utf8.h"
#include "win32/win32_drop.h"

#include <shlobj.h>

#include <cstring>
#include <cwchar>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace luil::win32 {
    bool open_clipboard(const HWND owner) noexcept
    {
        for (int attempt = 0; attempt < clipboard_open_attempts; ++attempt)
        {
            if (OpenClipboard(owner) != FALSE)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds { clipboard_open_retry_ms });
        }
        return false;
    }

    scoped_clipboard::scoped_clipboard(const HWND owner) noexcept
        : open { open_clipboard(owner) }
    {
    }

    scoped_clipboard::~scoped_clipboard()
    {
        if (open)
            CloseClipboard();
    }

    scoped_global_lock::scoped_global_lock(const HANDLE source) noexcept
        : handle { source }
        , memory { GlobalLock(source) }
    {
    }

    scoped_global_lock::~scoped_global_lock()
    {
        if (memory != nullptr)
            GlobalUnlock(handle);
    }

    namespace {
        // 바이트를 담은 이동 가능 블록이다. 실패하면 nullptr다.
        [[nodiscard]] HGLOBAL global_from_bytes(const void* const data, const std::size_t bytes) noexcept
        {
            const HGLOBAL storage { GlobalAlloc(GMEM_MOVEABLE, bytes) };
            if (storage == nullptr)
                return nullptr;
            void* const memory { GlobalLock(storage) };
            if (memory == nullptr)
            {
                GlobalFree(storage);
                return nullptr;
            }
            std::memcpy(memory, data, bytes);
            GlobalUnlock(storage);
            return storage;
        }
    }

    bool copy_text_to_clipboard(const HWND owner, const std::u8string_view text) noexcept
    {
        try
        {
            const utf_conversion_result<std::wstring> converted { utf8_to_utf16(text) };
            if (converted.value.has_value() == false)
                return false;

            const std::wstring& wide { *converted.value };
            const SIZE_T bytes { (wide.size() + 1) * sizeof(wchar_t) };
            const HGLOBAL storage { GlobalAlloc(GMEM_MOVEABLE, bytes) };
            if (storage == nullptr)
                return false;

            void* const memory { GlobalLock(storage) };
            if (memory == nullptr)
            {
                GlobalFree(storage);
                return false;
            }
            std::memcpy(memory, wide.c_str(), bytes);
            GlobalUnlock(storage);

            if (open_clipboard(owner) == false)
            {
                GlobalFree(storage);
                return false;
            }
            EmptyClipboard();
            // 성공하면 소유권이 시스템으로 넘어가므로 해제하지 않는다.
            const bool stored { SetClipboardData(CF_UNICODETEXT, storage) != nullptr };
            if (stored == false)
                GlobalFree(storage);
            CloseClipboard();
            return stored;
        }
        catch (...)
        {
            return false;
        }
    }

    namespace {
        // 한 줄 칸의 값이 끝나는 글자다. UTF-8 글과 UTF-16 블록이 같은 규칙을 쓴다.
        constexpr std::u8string_view line_breaks { u8"\r\n\t" };
        constexpr std::wstring_view wide_line_breaks { L"\r\n\t" };

        // 올바른 UTF-8 글의 UTF-16 코드 단위 수다. 이어지는 바이트는 세지 않고 네 바이트 글자는 둘로 센다.
        [[nodiscard]] std::size_t utf16_units(const std::u8string_view text) noexcept
        {
            std::size_t units { 0 };
            for (const char8_t byte : text)
                if ((byte & 0xC0) != 0x80)
                    units += byte >= 0xF0 ? 2u : 1u;
            return units;
        }
    }

    std::u8string first_clipboard_line(std::u8string text)
    {
        if (const std::size_t line_end { text.find_first_of(line_breaks) }; line_end != std::u8string::npos)
            text.erase(line_end);
        return text;
    }

    utf_conversion_result<std::u8string> text_from_utf16_block(const void* const data, const std::size_t bytes, const std::size_t max_units, const bool first_line,
        std::size_t* const rejected_units
    ) noexcept
    {
        if (rejected_units != nullptr)
            *rejected_units = 0;
        // 홀수 꼬리 바이트는 wchar_t 하나가 못 되니 버린다.
        const std::size_t units { bytes / sizeof(wchar_t) };
        if (data == nullptr || units == 0)
            return { std::u8string {}, std::nullopt };

        // NUL은 범위 안에서만 찾는다. 없으면 범위 전체가 글이다 — 경계 밖은 읽지 않는다.
        const auto* const chars { static_cast<const wchar_t*>(data) };
        std::wstring_view text { chars, wcsnlen(chars, units) };
        if (first_line)
            text = text.substr(0, text.find_first_of(wide_line_breaks));

        if (text.size() > max_units)
        {
            if (rejected_units != nullptr)
                *rejected_units = text.size();
            return { std::u8string {}, std::nullopt };
        }
        return utf16_to_utf8(text);
    }

    std::u8string read_text_from_clipboard(const HWND owner, const bool multiline, const std::size_t max_units, std::size_t* const rejected_units) noexcept
    {
        if (rejected_units != nullptr)
            *rejected_units = 0;
        try
        {
            // 글이 없으면 파일 목록을 본다. 둘 다 없으면 열 이유가 없다.
            const bool has_text { IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE };
            const bool has_files { IsClipboardFormatAvailable(CF_HDROP) != FALSE };
            if ((has_text || has_files) == false)
                return {};

            const scoped_clipboard clipboard { owner };
            if (clipboard.open == false)
                return {};

            std::u8string result {};
            if (has_text)
            {
                if (const HANDLE handle { GetClipboardData(CF_UNICODETEXT) }; handle != nullptr)
                {
                    // 다른 프로세스가 만든 블록이다 — NUL 종단을 믿지 않고
                    // `GlobalSize`의 범위 안에서만 읽는다.
                    const scoped_global_lock lock { handle };
                    if (lock.memory != nullptr)
                        if (utf_conversion_result<std::u8string> converted { text_from_utf16_block(lock.memory, GlobalSize(handle), max_units, multiline == false, rejected_units) };
                            converted.value.has_value())
                            result = std::move(*converted.value);
                }
            }
            else if (const HANDLE handle { GetClipboardData(CF_HDROP) }; handle != nullptr)
            {
                // 파일 목록을 글로 붙일 때는 첫 경로 하나를 쓴다.
                if (std::vector<std::u8string> paths { dropped_file_paths(static_cast<HDROP>(handle)) }; paths.empty() == false)
                    result = std::move(paths.front());
                if (const std::size_t units { utf16_units(result) }; units > max_units)
                {
                    if (rejected_units != nullptr)
                        *rejected_units = units;
                    return {};
                }
            }
            return multiline ? std::move(result) : first_clipboard_line(std::move(result));
        }
        catch (...)
        {
            return {};
        }
    }

    namespace {
        [[nodiscard]] bool path_separator(const char8_t value) noexcept
        {
            return value == u8'\\' || value == u8'/';
        }

        // 드라이브 절대 경로다 (`C:\`). `C:name`은 그 드라이브의 현재 폴더 기준이라 아니다.
        [[nodiscard]] bool drive_absolute_path(const std::u8string_view path) noexcept
        {
            const auto letter = [](const char8_t value) { return (value >= u8'A' && value <= u8'Z') || (value >= u8'a' && value <= u8'z'); };
            return path.size() >= 3u && letter(path[0]) && path[1] == u8':' && path_separator(path[2]);
        }

        // `\\?\`·`\\.\` 꼴의 접두어(구분자 둘, 표식 하나, 구분자 하나)인가.
        [[nodiscard]] bool namespace_prefix(const std::u8string_view path, const char8_t mark) noexcept
        {
            return path.size() >= 4u && path_separator(path[0]) && path_separator(path[1]) && path[2] == mark && path_separator(path[3]);
        }

        // UNC의 서버명과 공유명은 둘 다 비어 있지 않아야 한다. 공유 폴더 루트도 받는다.
        [[nodiscard]] bool unc_path(const std::u8string_view rest) noexcept
        {
            const std::size_t server_end { rest.find_first_of(u8"\\/") };
            return server_end != std::u8string_view::npos && server_end != 0u && server_end + 1u < rest.size() && path_separator(rest[server_end + 1u]) == false;
        }

        // 긴 경로 접두어의 UNC 표식이다 (`\\?\UNC\server\share`).
        [[nodiscard]] bool long_unc_path(const std::u8string_view rest) noexcept
        {
            const auto upper = [](const char8_t value) { return value >= u8'a' && value <= u8'z' ? static_cast<char8_t>(value - (u8'a' - u8'A')) : value; };
            return rest.size() >= 4u && upper(rest[0]) == u8'U' && upper(rest[1]) == u8'N' && upper(rest[2]) == u8'C' && path_separator(rest[3]) && unc_path(rest.substr(4u));
        }
    }

    bool absolute_clipboard_path(const std::u8string_view path) noexcept
    {
        // 장치 경로(`\\.\…`)는 파일이 아니다.
        if (namespace_prefix(path, u8'.'))
            return false;
        // 긴 경로 접두어는 그 뒤가 드라이브 절대 경로나 UNC일 때만이다 (`\\?\Volume{…}`은 셸이 읽지 못한다).
        if (namespace_prefix(path, u8'?'))
        {
            const std::u8string_view rest { path.substr(4u) };
            return drive_absolute_path(rest) || long_unc_path(rest);
        }
        // UNC다 (`\\server\share`).
        if (path.size() >= 2u && path_separator(path[0]) && path_separator(path[1]))
            return unc_path(path.substr(2u));
        return drive_absolute_path(path);
    }

    std::optional<std::vector<std::byte>> file_drop_block(const std::span<const std::u8string> paths)
    {
        std::wstring list {};
        for (const std::u8string& path : paths)
        {
            if (absolute_clipboard_path(path) == false || path.find(u8'\0') != std::u8string::npos)
                return std::nullopt;
            utf_conversion_result<std::wstring> converted { utf8_to_utf16(path) };
            if (converted.value.has_value() == false)
                return std::nullopt;
            std::wstring& wide { *converted.value };
            for (wchar_t& value : wide)
                if (value == L'/')
                    value = L'\\';
            // 긴 경로 접두어를 벗긴다. 탐색기가 넣는 목록에는 없는 꼴이라 셸 붙여넣기가 `?`라는 서버로 읽는다.
            //  - `\\?\UNC\server\share` → `\\server\share`, `\\?\C:\a` → `C:\a`
            if (wide.starts_with(L"\\\\?\\"))
            {
                if (wide.size() >= 8u && (wide[4] == L'U' || wide[4] == L'u') && (wide[5] == L'N' || wide[5] == L'n') && (wide[6] == L'C' || wide[6] == L'c') && wide[7] == L'\\')
                    wide = L"\\\\" + wide.substr(8u);
                else
                    wide.erase(0u, 4u);
            }
            list += wide;
            list.push_back(L'\0');
        }
        // 목록의 끝은 빈 경로 하나다 (NUL 둘).
        list.push_back(L'\0');

        DROPFILES header {};
        header.pFiles = sizeof(DROPFILES);
        header.fWide = TRUE;
        std::vector<std::byte> block(sizeof(DROPFILES) + list.size() * sizeof(wchar_t));
        std::memcpy(block.data(), &header, sizeof(DROPFILES));
        std::memcpy(block.data() + sizeof(DROPFILES), list.data(), list.size() * sizeof(wchar_t));
        return block;
    }

    file_clipboard_intent file_clipboard_intent_of(const std::optional<DWORD> effect) noexcept
    {
        // 탐색기의 잘라내기는 이동만(`DROPEFFECT_MOVE`), 복사는 복사+링크다. 둘 다 허락하면 받는 쪽이 고를 수 있는
        // 복사로 본다 — 원본을 옮겨 버리는 쪽으로 추측하지 않는다.
        if (effect.has_value() && (*effect & DROPEFFECT_MOVE) != 0u && (*effect & DROPEFFECT_COPY) == 0u)
            return file_clipboard_intent::cut;
        return file_clipboard_intent::copy;
    }

    bool copy_files_to_clipboard(const HWND owner, const std::span<const std::u8string> paths, const file_clipboard_intent intent, const std::optional<std::uint32_t> expected_sequence) noexcept
    {
        // 연 뒤에 번호를 본다 — 연 동안에는 아무도 바꾸지 못하므로 보고 쓰는 사이에 끼어들 틈이 없다.
        const auto expected = [expected_sequence]() { return expected_sequence.has_value() == false || static_cast<std::uint32_t>(GetClipboardSequenceNumber()) == *expected_sequence; };
        try
        {
            // 빈 목록은 비우기다 (잘라 둔 항목을 붙여 넣은 뒤).
            if (paths.empty())
            {
                const scoped_clipboard clipboard { owner };
                return clipboard.open && expected() && EmptyClipboard() != FALSE;
            }

            const std::optional<std::vector<std::byte>> block { file_drop_block(paths) };
            const UINT effect_format { RegisterClipboardFormatW(preferred_drop_effect_format) };
            if (block.has_value() == false || effect_format == 0)
                return false;
            const DWORD effect { intent == file_clipboard_intent::cut ? static_cast<DWORD>(DROPEFFECT_MOVE) : static_cast<DWORD>(DROPEFFECT_COPY) };
            const HGLOBAL files { global_from_bytes(block->data(), block->size()) };
            const HGLOBAL effect_block { files != nullptr ? global_from_bytes(&effect, sizeof(effect)) : nullptr };
            if (effect_block == nullptr)
            {
                if (files != nullptr)
                    GlobalFree(files);
                return false;
            }

            const scoped_clipboard clipboard { owner };
            if (clipboard.open == false || expected() == false)
            {
                GlobalFree(files);
                GlobalFree(effect_block);
                return false;
            }
            EmptyClipboard();
            // 성공한 블록은 소유권이 시스템으로 넘어가므로 해제하지 않는다.
            if (SetClipboardData(CF_HDROP, files) == nullptr)
            {
                GlobalFree(files);
                GlobalFree(effect_block);
                return false;
            }
            // 뜻이 빠지면 잘라내기가 복사로 읽힌다 — 반쪽을 남기지 않고 비운다.
            if (SetClipboardData(effect_format, effect_block) == nullptr)
            {
                GlobalFree(effect_block);
                EmptyClipboard();
                return false;
            }
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    file_clipboard_content file_clipboard_from_drop(const HDROP drop, const std::optional<DWORD> effect)
    {
        // 끌어 놓기는 읽을 수 있는 경로만 받는다. 잘라내기에서는 부분 목록을 옮기고 나머지까지 클립보드에서 지울 수 있다.
        // 상한을 넘으면 개별 경로를 읽기 전에 거절하고, 그 안에서도 원래 개수와 UTF-8로 읽은 개수가 같아야 한다.
        const UINT count { drop != nullptr ? DragQueryFileW(drop, 0xFFFFFFFFU, nullptr, 0) : 0u };
        if (count == 0 || count > max_dropped_paths)
            return { .incomplete = true };
        std::vector<std::u8string> paths { dropped_file_paths(drop) };
        if (paths.size() != count)
            return { .incomplete = true };
        return { .paths = std::move(paths), .intent = file_clipboard_intent_of(effect) };
    }

    file_clipboard_content read_files_from_clipboard(const HWND owner) noexcept
    {
        file_clipboard_content content {};
        content.sequence = static_cast<std::uint32_t>(GetClipboardSequenceNumber());
        try
        {
            if (IsClipboardFormatAvailable(CF_HDROP) == FALSE)
                return content;
            const scoped_clipboard clipboard { owner };
            if (clipboard.open == false)
            {
                content.incomplete = true;
                return content;
            }
            // 연 동안에는 바뀌지 않으므로 읽는 내용과 짝이 맞는 번호다.
            content.sequence = static_cast<std::uint32_t>(GetClipboardSequenceNumber());

            std::optional<DWORD> effect {};
            if (const UINT format { RegisterClipboardFormatW(preferred_drop_effect_format) }; format != 0 && IsClipboardFormatAvailable(format) != FALSE)
                if (const HANDLE handle { GetClipboardData(format) }; handle != nullptr)
                {
                    // 다른 프로세스가 만든 블록이다 — 크기를 보고 읽는다.
                    const scoped_global_lock lock { handle };
                    if (lock.memory != nullptr && GlobalSize(handle) >= sizeof(DWORD))
                    {
                        DWORD value { 0 };
                        std::memcpy(&value, lock.memory, sizeof(DWORD));
                        effect = value;
                    }
                }
            file_clipboard_content files { file_clipboard_from_drop(static_cast<HDROP>(GetClipboardData(CF_HDROP)), effect) };
            files.sequence = content.sequence;
            return files;
        }
        catch (...)
        {
            content.incomplete = true;
            return content;
        }
    }

    std::optional<std::vector<std::byte>> unicode_text_block(const std::u8string_view text)
    {
        const utf_conversion_result<std::wstring> converted { utf8_to_utf16(text) };
        if (converted.value.has_value() == false)
            return std::nullopt;
        const std::wstring& wide { *converted.value };
        std::vector<std::byte> block((wide.size() + 1) * sizeof(wchar_t));
        std::memcpy(block.data(), wide.c_str(), block.size());
        return block;
    }

    bool put_clipboard_blocks(const HWND owner, const std::span<const clipboard_block> blocks, const set_clipboard_data_function set_data) noexcept
    {
        if (blocks.empty() || set_data == nullptr)
            return false;
        try
        {
            // 열기 전에 모두 짓는다. 연 동안에는 다른 앱이 기다리므로 그 사이를 짧게 둔다.
            std::vector<HGLOBAL> storage(blocks.size(), nullptr);
            const auto release = [&storage](const std::size_t from) {
                for (std::size_t index = from; index < storage.size(); ++index)
                    if (storage[index] != nullptr)
                        GlobalFree(storage[index]);
            };
            for (std::size_t index = 0; index < blocks.size(); ++index)
            {
                storage[index] = blocks[index].format != 0 && blocks[index].bytes.empty() == false ? global_from_bytes(blocks[index].bytes.data(), blocks[index].bytes.size()) : nullptr;
                if (storage[index] == nullptr)
                {
                    release(0);
                    return false;
                }
            }

            const scoped_clipboard clipboard { owner };
            if (clipboard.open == false)
            {
                release(0);
                return false;
            }
            EmptyClipboard();
            for (std::size_t index = 0; index < storage.size(); ++index)
            {
                // 성공한 블록은 소유권이 시스템으로 넘어간다. 실패한 블록과 그 뒤의 것만 이쪽이 푼다.
                if (set_data(blocks[index].format, storage[index]) != nullptr)
                {
                    storage[index] = nullptr;
                    continue;
                }
                release(index);
                // 반쪽 클립을 남기지 않는다 — 넣은 것을 비우면 시스템이 그 블록을 푼다.
                EmptyClipboard();
                return false;
            }
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
}
