#pragma once

#include "luil/ui/ui_events.h"
#include "win32/utf8.h"

#include <windows.h>

#include <shellapi.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil::win32 {
    // 클립보드를 잡아 보는 횟수와 사이의 대기다.
    // 클립보드는 **한 번에 한 프로세스만** 연다. 다른 앱이 잡고 있는 순간에
    // 부딪히면 `OpenClipboard`가 실패하는데, 그 실패는 화면에 아무것도 남기지
    // 않는다 — 복사가 조용히 안 되는 것으로만 보인다. 그래서 몇 번 물러났다
    // 다시 잡는다 (Win32가 권하는 방식이다).
    //  - 무한히 기다리지 않는다. 클립보드를 놓지 않는 앱이 있으면 UI thread가
    //    그만큼 멈추므로, 실패는 실패로 끝내고 앱 상태는 그대로 둔다.
    inline constexpr int clipboard_open_attempts { 5 };
    inline constexpr int clipboard_open_retry_ms { 10 };

    // 클립보드를 잡는다. 다른 프로세스가 쥐고 있으면 잠깐 물러났다 다시 잡는다 (`clipboard_open_attempts`).
    // 끝내 못 잡으면 거짓이고, 부르는 쪽은 아무것도 바꾸지 않고 돌아간다.
    [[nodiscard]] bool open_clipboard(HWND owner) noexcept;

    // 열렸으면 반드시 닫는다 — 예외가 지나가도 `CloseClipboard`가 빠지지 않는다.
    // 닫지 않으면 같은 데스크톱의 다른 앱이 다음 열기에서 실패한다.
    //  - 글·파일·그림 클립보드가 같은 열기를 쓴다 (win32_image_clipboard.cpp).
    struct scoped_clipboard final
    {
        explicit scoped_clipboard(HWND owner) noexcept;
        scoped_clipboard(const scoped_clipboard&) = delete;
        scoped_clipboard& operator=(const scoped_clipboard&) = delete;
        ~scoped_clipboard();

        bool open { false };
    };

    // 잠갔으면 반드시 푼다 — 시스템 소유 블록이라 놓아 주는 것까지가 읽기다.
    struct scoped_global_lock final
    {
        explicit scoped_global_lock(HANDLE source) noexcept;
        scoped_global_lock(const scoped_global_lock&) = delete;
        scoped_global_lock& operator=(const scoped_global_lock&) = delete;
        ~scoped_global_lock();

        HANDLE handle { nullptr };
        const void* memory { nullptr };
    };

    // UTF-8 텍스트를 Win32 클립보드에 넣는다.
    // UI thread 전용이며 실패해도 앱 상태를 바꾸지 않으므로 성공 여부만 돌려준다.
    [[nodiscard]] bool copy_text_to_clipboard(HWND owner, std::u8string_view text) noexcept;

    // 한 줄 입력 칸에 넣을 값으로 다듬는다 — 첫 줄만 남긴다.
    // 탭도 줄 구분과 같이 본다 (칸 사이를 옮기는 글자라 한 줄 안에 있을 것이 아니다).
    //  - 순수 계산이라 test가 직접 확인한다.
    [[nodiscard]] std::u8string first_clipboard_line(std::u8string text);

    // `CF_UNICODETEXT` 블록을 UTF-8로 읽는다. `bytes`는 `GlobalSize`가 준 블록 크기다.
    // 다른 프로세스가 만든 블록은 NUL 종단이 보장되지 않는다 — wchar_t 단위로
    // 내림한 범위 안에서 첫 NUL까지, NUL이 없으면 범위 전체를 읽고 경계 밖은
    // 읽지 않는다. 홀수 꼬리 바이트는 글자가 못 되니 버린다.
    // `first_line`이면 첫 줄 구분(`first_clipboard_line`과 같은 글자) 앞까지만 읽는다.
    // 읽을 글이 `max_units`(UTF-16 코드 단위 수)를 넘으면 잘라 읽지 않고 빈 글을 주며, `rejected_units`에 그 길이를
    // 둔다. 넘지 않으면 0을 둔다.
    //  - 블록 크기는 다른 프로세스가 정하므로 옮기기 전에 길이를 본다 — 상한을 넘는 글의 중간 버퍼를 잡지 않는다.
    //  - 순수 계산이라 test가 직접 확인한다.
    [[nodiscard]] utf_conversion_result<std::u8string> text_from_utf16_block(const void* data, std::size_t bytes, std::size_t max_units = default_max_paste_units, bool first_line = false,
        std::size_t* rejected_units = nullptr
    ) noexcept;

    // 클립보드의 UTF-8 텍스트다.
    // 텍스트가 없거나 읽지 못하면 빈 값이다. multiline이 거짓이면 첫 줄만 돌려준다.
    // 참이면 줄바꿈과 탭을 그대로 보존한다.
    //
    // **글이 없으면 파일 목록(`CF_HDROP`)을 본다.** 탐색기에서 복사한 파일을 칸에
    // 붙여넣으면 그 **경로**가 들어오는 것이 관례이고, 그러지 않으면 붙여넣기가
    // 조용히 아무 일도 하지 않는다.
    //  - 여러 개를 복사했어도 **첫 경로 하나**다. 여럿을 어떻게 잇는지
    //    (줄바꿈·쉼표·따옴표)는 앱마다 다른 정책이다.
    //
    // 넣을 글이 `max_units`(UTF-16 코드 단위 수)를 넘으면 빈 값이고 `rejected_units`에 그 길이를 둔다. 넘지 않으면
    // 0을 둔다. 부르는 쪽은 빈 값과 거절을 이 값으로 가른다.
    [[nodiscard]] std::u8string read_text_from_clipboard(HWND owner, bool multiline = false, std::size_t max_units = default_max_paste_units, std::size_t* rejected_units = nullptr) noexcept;

    // 파일 목록의 뜻을 싣는 셸 클립보드 형식의 이름이다 (`CFSTR_PREFERREDDROPEFFECT`).
    // 잘라내기는 `DROPEFFECT_MOVE`, 복사는 `DROPEFFECT_COPY`다 (file-clipboard-design.md).
    inline constexpr wchar_t preferred_drop_effect_format[] { L"Preferred DropEffect" };

    // 클립보드에 넣을 수 있는 절대 경로인가 — 드라이브(`C:\`)나 UNC(`\\server\share`)다.
    // `/`도 구분자로 본다. 상대 경로·드라이브 상대(`C:name`)·빈 값은 아니다.
    //  - 긴 경로 접두어(`\\?\C:\…`, `\\?\UNC\server\…`)는 받는다. 블록에 넣을 때 접두어를 벗긴다
    //    (`file_drop_block`).
    //  - 장치 경로(`\\.\…`)와 드라이브·UNC가 아닌 긴 경로(`\\?\Volume{…}`)는 아니다. 셸 붙여넣기가 파일로 읽지
    //    못한다.
    [[nodiscard]] bool absolute_clipboard_path(std::u8string_view path) noexcept;

    // 파일 목록(`CF_HDROP`)의 블록이다 — `DROPFILES` 머리(유니코드) 뒤에 UTF-16 경로들이 NUL로 나뉘고 NUL 둘로 끝난다.
    // 경로의 `/`는 `\`로 바꾸고 긴 경로 접두어를 벗긴다 (`\\?\C:\a` → `C:\a`, `\\?\UNC\s\a` → `\\s\a`) — 탐색기가
    // 넣는 꼴이다. 하나라도 절대 경로가 아니거나 NUL을 담았거나 UTF-16으로 옮길 수 없으면 nullopt다.
    //  - 순수 계산이라 test가 직접 확인한다.
    [[nodiscard]] std::optional<std::vector<std::byte>> file_drop_block(std::span<const std::u8string> paths);

    // `Preferred DropEffect` 값을 뜻으로 옮긴다. 이동만 있으면 잘라내기, 그 밖(값 없음·복사·복사+링크)은 복사다.
    [[nodiscard]] file_clipboard_intent file_clipboard_intent_of(std::optional<DWORD> effect) noexcept;

    // 파일·폴더 절대 경로 목록과 뜻을 클립보드에 넣는다 (`CF_HDROP` + `Preferred DropEffect`).
    // 빈 목록은 클립보드를 비운다. UI thread 전용이며 성공 여부만 돌려준다.
    //  - `expected_sequence`가 있으면 클립보드를 연 뒤 번호가 그것일 때만 쓴다. 다르면 아무것도 하지 않고 거짓이다.
    [[nodiscard]] bool copy_files_to_clipboard(HWND owner, std::span<const std::u8string> paths, file_clipboard_intent intent, std::optional<std::uint32_t> expected_sequence = std::nullopt) noexcept;

    // 빌린 CF_HDROP을 한 목록으로 읽는다. 파일을 끌어 온 경우와 달리 항목이 하나라도 빠지면 붙여넣지 않는다.
    [[nodiscard]] file_clipboard_content file_clipboard_from_drop(HDROP drop, std::optional<DWORD> effect);

    // 클립보드의 파일 목록과 뜻, 읽은 순간의 번호다. 파일 목록이 없거나 읽지 못하면 빈 목록이고, 뜻이 없으면 복사다.
    // 목록이 max_dropped_paths를 넘거나 일부라도 읽지 못하면 incomplete다.
    [[nodiscard]] file_clipboard_content read_files_from_clipboard(HWND owner) noexcept;

    // 한 클립에 넣을 형식 하나다 (형식 번호와 블록 바이트, image-clipboard-design.md).
    struct clipboard_block
    {
        UINT format { 0 };
        std::vector<std::byte> bytes {};
    };

    // `SetClipboardData`의 자리다. test가 실패하는 블록을 주입한다.
    using set_clipboard_data_function = HANDLE(WINAPI*)(UINT format, HANDLE memory);

    // 글을 `CF_UNICODETEXT` 블록(NUL로 끝나는 UTF-16)으로 짓는다. UTF-16으로 옮길 수 없으면 nullopt다.
    [[nodiscard]] std::optional<std::vector<std::byte>> unicode_text_block(std::u8string_view text);

    // 여러 형식을 **한 번 열어** 차례로 넣는다. `EmptyClipboard` 뒤 블록 순서대로 넣고, 받는 앱은 그 순서로 형식을 본다.
    //  - 하나라도 `SetClipboardData`가 실패하면 넣은 것도 거둔다 (파일 목록의 "둘째가 실패하면 첫째도 거둔다"를 블록 수만큼
    //    넓힌 것이다). 반쪽 클립이 남으면 받는 앱이 글만 붙이거나 그림만 붙여, 넣은 쪽이 고른 것과 다른 것이 붙는다.
    //  - 형식이 0이거나 빈 블록이 섞이면 아무것도 넣지 않는다. 빈 목록도 거짓이다 (클립보드를 비우지 않는다).
    //  - UI thread 전용이며 성공 여부만 돌려준다.
    [[nodiscard]] bool put_clipboard_blocks(HWND owner, std::span<const clipboard_block> blocks, set_clipboard_data_function set_data = &SetClipboardData) noexcept;
}
