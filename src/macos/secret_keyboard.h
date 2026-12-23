#pragma once

#include "macos/macos_input.h"

#include <cstdint>
#include <string>

namespace luil::macos {
    // 암호 칸이 키보드를 받는 길이다 (docs/concepts/text-input.md의 "암호 칸"). 메인 thread에서만 쓴다.
    //  - 암호 칸의 키는 입력기를 거치지 않는다. 입력기의 후보 창·학습·조합에 암호가 들어가지 않게 자판 배열로 바로 글자를 얻는다.
    //  - 암호를 치는 동안 보안 입력을 켜서 다른 프로세스가 키를 엿보지 못하게 한다.
    class secret_keyboard
    {
    public:
        secret_keyboard() = default;
        secret_keyboard(const secret_keyboard&) = delete;
        secret_keyboard(secret_keyboard&&) = delete;
        secret_keyboard& operator=(const secret_keyboard&) = delete;
        secret_keyboard& operator=(secret_keyboard&&) = delete;
        ~secret_keyboard();

        // 보안 입력을 켜거나 끈다. 같은 상태면 아무 일도 하지 않는다.
        //  - 시스템은 켠 수를 센다. 짝이 맞지 않으면 앱이 뒤로 간 뒤에도 다른 앱의 키 감시와 단축키 도구가 멈춘 채 남는다.
        void protect(bool active) noexcept;

        // 키 하나가 내는 글자다. `typed`는 이벤트가 실어 온 글자(`characters`)다. 글자를 내지 않는 키와 죽은 키의 첫 누름은 빈 글이다.
        //  - `typed`가 ASCII면 그대로 쓴다. 자동 입력 도구는 키 자리 없이 글자만 실어 보낸다.
        //  - 아니면(한글 등 입력기의 배열, 죽은 키) 영문을 낼 수 있는 배열로 키 자리를 옮긴다. 한글 상태여도 영문이 들어간다.
        [[nodiscard]] std::u8string characters(const key_input& input, bool caps_lock, const std::u8string& typed);

    private:
        bool protected_ { false };
        // 눌러 둔 죽은 키다 (`UCKeyTranslate`의 상태). 0이면 없다.
        std::uint32_t dead_key_ { 0 };
    };
}
