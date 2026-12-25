#include "win32/utf8.h"

#include <windows.h>

#include <cstdint>
#include <limits>
#include <new>

namespace luil::win32 {
    namespace {
        template<typename value_type>
        utf_conversion_result<value_type> invalid_input_result() noexcept
        {
            return {
                std::nullopt,
                utf_conversion_error {
                    utf_conversion_error_kind::invalid_input,
                    ERROR_NO_UNICODE_TRANSLATION,
                },
            };
        }

        template<typename value_type>
        utf_conversion_result<value_type> system_error_result() noexcept
        {
            return {
                std::nullopt,
                utf_conversion_error {
                    utf_conversion_error_kind::system_error,
                    GetLastError(),
                },
            };
        }

        // 출력 버퍼를 잡지 못한 것이다.
        // `bad_alloc`은 Win32가 모르는 실패라 `GetLastError`가 아니라 코드를 직접 적는다.
        template<typename value_type>
        utf_conversion_result<value_type> out_of_memory_result() noexcept
        {
            return {
                std::nullopt,
                utf_conversion_error {
                    utf_conversion_error_kind::system_error,
                    ERROR_NOT_ENOUGH_MEMORY,
                },
            };
        }
    }

    utf_conversion_result<std::u8string> utf16_to_utf8(const std::wstring_view input) noexcept
    {
        if (input.empty())
            return { std::u8string {}, std::nullopt };
        if (input.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            return invalid_input_result<std::u8string>();

        const int input_length { static_cast<int>(input.size()) };
        const int output_length { WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), input_length, nullptr, 0, nullptr, nullptr) };

        if (output_length == 0)
            return GetLastError() == ERROR_NO_UNICODE_TRANSLATION ? invalid_input_result<std::u8string>() : system_error_result<std::u8string>();

        try
        {
            std::u8string output(static_cast<std::size_t>(output_length), u8'\0');
            const int converted { WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), input_length, reinterpret_cast<char*>(output.data()), output_length, nullptr, nullptr) };

            if (converted != output_length)
                return system_error_result<std::u8string>();
            return { std::move(output), std::nullopt };
        }
        catch (const std::bad_alloc&)
        {
            // noexcept 경계다 — 할당 실패가 terminate가 아니라 오류 값이 되게 여기서 받는다.
            return out_of_memory_result<std::u8string>();
        }
    }

    utf_conversion_result<std::wstring> utf8_to_utf16(const std::u8string_view input) noexcept
    {
        if (input.empty())
            return { std::wstring {}, std::nullopt };
        if (input.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            return invalid_input_result<std::wstring>();

        const int input_length { static_cast<int>(input.size()) };
        const auto* input_data { reinterpret_cast<const char*>(input.data()) };
        const int output_length { MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input_data, input_length, nullptr, 0) };

        if (output_length == 0)
            return GetLastError() == ERROR_NO_UNICODE_TRANSLATION ? invalid_input_result<std::wstring>() : system_error_result<std::wstring>();

        try
        {
            std::wstring output(static_cast<std::size_t>(output_length), L'\0');
            const int converted { MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input_data, input_length, output.data(), output_length) };

            if (converted != output_length)
                return system_error_result<std::wstring>();
            return { std::move(output), std::nullopt };
        }
        catch (const std::bad_alloc&)
        {
            // noexcept 경계다 — 할당 실패가 terminate가 아니라 오류 값이 되게 여기서 받는다.
            return out_of_memory_result<std::wstring>();
        }
    }

    std::optional<char32_t> merge_utf16_code_unit(std::optional<char16_t>& pending, const char16_t code_unit) noexcept
    {
        constexpr char16_t high_first { 0xD800u };
        constexpr char16_t high_last { 0xDBFFu };
        constexpr char16_t low_first { 0xDC00u };
        constexpr char16_t low_last { 0xDFFFu };

        if (code_unit >= high_first && code_unit <= high_last)
        {
            // 앞쪽만으로는 글자가 아니다.
            // 뒤쪽을 기다린다.
            pending = code_unit;
            return std::nullopt;
        }
        if (code_unit >= low_first && code_unit <= low_last)
        {
            if (pending.has_value() == false)
                return std::nullopt;
            // 문자 형끼리 셈하지 않고 부호 없는 정수로 바꿔 셈한다.
            const std::uint32_t high { static_cast<std::uint32_t>(*pending) - static_cast<std::uint32_t>(high_first) };
            const std::uint32_t low { static_cast<std::uint32_t>(code_unit) - static_cast<std::uint32_t>(low_first) };
            pending.reset();
            return static_cast<char32_t>(0x10000u + (high << 10u) + low);
        }

        // 짝을 기다리던 조각은 여기서 버려진다.
        pending.reset();
        return code_unit;
    }
}
