#include "macos/secret_keyboard.h"

#include "macos/macos_text.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <array>

namespace luil::macos {
    secret_keyboard::~secret_keyboard()
    {
        protect(false);
    }

    void secret_keyboard::protect(const bool active) noexcept
    {
        if (active == protected_)
            return;
        protected_ = active;
        dead_key_ = 0;
        if (active)
            static_cast<void>(EnableSecureEventInput());
        else
            static_cast<void>(DisableSecureEventInput());
    }

    std::u8string secret_keyboard::characters(const key_input& input, const bool caps_lock, const std::u8string& typed)
    {
        if (text_key(input) == false)
        {
            dead_key_ = 0;
            return {};
        }
        if (dead_key_ == 0 && printable_ascii(typed))
            return typed;
        // 마지막으로 쓴 영문 배열이다. 입력기가 골라져 있어도 그 입력기의 배열이 아니다.
        TISInputSourceRef const source { TISCopyCurrentASCIICapableKeyboardLayoutInputSource() };
        if (source == nullptr)
            return typed;
        const auto data { static_cast<CFDataRef>(TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData)) };
        if (data == nullptr)
        {
            CFRelease(source);
            return typed;
        }
        std::uint32_t modifiers { 0 };
        if (input.shift)
            modifiers |= shiftKey;
        if (input.option)
            modifiers |= optionKey;
        if (caps_lock)
            modifiers |= alphaLock;
        UInt32 dead_key { dead_key_ };
        UniCharCount length { 0 };
        std::array<UniChar, 8> output {};
        // 수정자는 Carbon 이벤트의 수정자를 8비트 내린 값이다.
        const OSStatus status { UCKeyTranslate(reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(data))
            , input.key_code, kUCKeyActionDown, (modifiers >> 8) & 0xFF, LMGetKbdType(), 0
            , &dead_key, output.size(), &length, output.data())
        };
        CFRelease(source);
        dead_key_ = status == noErr ? dead_key : 0;
        if (status != noErr)
            return typed;
        return from_ns_string([NSString stringWithCharacters:output.data() length:length]);
    }
}
