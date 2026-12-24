#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace luil::android {
    // 비밀 저장소가 `service`와 `name`에서 파일 이름과 키 별칭을 짓는 규칙이다 (secret-store-design.md).
    //  - OS 헤더를 쓰지 않아 header 하나로 둔다. 어느 플랫폼의 core test에서나 본다.
    //  - 두 이름은 16진 글로 옮긴다. ASCII라 JNI의 modified UTF-8과 파일 시스템을 가리지 않는다.
    //  - 16진이 길이를 넘을 때만 그 글의 SHA-256을 쓴다. 상한 안의 짝은 16진 이름으로 저장되어 있으므로 이름과 별칭을
    //    바꾸지 않는다. 별칭이 바뀌면 키가 없다고 읽혀 `load_secret`이 파일을 지운다.

    // 파일 이름 하나의 상한(255바이트)에서 임시 파일에 붙이는 ".tmp"를 뺀 값이다.
    inline constexpr std::size_t secret_file_name_limit { 251 };

    [[nodiscard]] inline std::string secret_hex(const std::u8string_view text)
    {
        constexpr char digits[] { "0123456789abcdef" };
        std::string result {};
        for (const char8_t byte : text)
        {
            result.push_back(digits[(static_cast<unsigned>(byte) >> 4u) & 0x0Fu]);
            result.push_back(digits[static_cast<unsigned>(byte) & 0x0Fu]);
        }
        return result;
    }

    // SHA-256(FIPS 180-4)의 16진 글이다. 긴 이름을 정해진 길이로 줄인다.
    //  - 서로 다른 짝이 한 파일이나 한 키를 나눠 쓰면 안 되므로 충돌을 지어낼 수 없는 해시를 쓴다. 비밀 값에는 쓰지 않는다.
    [[nodiscard]] inline std::string secret_name_digest(const std::string_view data)
    {
        constexpr std::array<std::uint32_t, 64> round_constants {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u
            , 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u
            , 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau
            , 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u
            , 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u
            , 0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u
            , 0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u
            , 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        std::array<std::uint32_t, 8> state { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };

        // 글 뒤에 1 비트, 0 채움, 8바이트의 비트 길이를 붙여 64바이트의 배수로 만든다.
        std::string padded { data };
        padded.push_back(static_cast<char>(0x80));
        while (padded.size() % 64 != 56)
            padded.push_back('\0');
        const std::uint64_t bits { static_cast<std::uint64_t>(data.size()) * 8u };
        for (int shift { 56 }; shift >= 0; shift -= 8)
            padded.push_back(static_cast<char>((bits >> shift) & 0xFFu));

        for (std::size_t block { 0 }; block < padded.size(); block += 64)
        {
            std::array<std::uint32_t, 64> words {};
            for (std::size_t index { 0 }; index < 16; ++index)
            {
                for (std::size_t byte { 0 }; byte < 4; ++byte)
                    words[index] = (words[index] << 8u) | static_cast<std::uint8_t>(padded[block + index * 4 + byte]);
            }
            for (std::size_t index { 16 }; index < words.size(); ++index)
            {
                const std::uint32_t before { words[index - 15] };
                const std::uint32_t recent { words[index - 2] };
                const std::uint32_t first { std::rotr(before, 7) ^ std::rotr(before, 18) ^ (before >> 3u) };
                const std::uint32_t second { std::rotr(recent, 17) ^ std::rotr(recent, 19) ^ (recent >> 10u) };
                words[index] = words[index - 16] + first + words[index - 7] + second;
            }

            auto [a, b, c, d, e, f, g, h] { state };
            for (std::size_t index { 0 }; index < words.size(); ++index)
            {
                const std::uint32_t upper { std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25) };
                const std::uint32_t choice { (e & f) ^ (~e & g) };
                const std::uint32_t added { h + upper + choice + round_constants[index] + words[index] };
                const std::uint32_t lower { std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22) };
                const std::uint32_t majority { (a & b) ^ (a & c) ^ (b & c) };
                h = g;
                g = f;
                f = e;
                e = d + added;
                d = c;
                c = b;
                b = a;
                a = added + lower + majority;
            }

            const std::array<std::uint32_t, 8> mixed { a, b, c, d, e, f, g, h };
            for (std::size_t index { 0 }; index < state.size(); ++index)
                state[index] += mixed[index];
        }

        std::u8string digest {};
        for (const std::uint32_t word : state)
        {
            for (int shift { 24 }; shift >= 0; shift -= 8)
                digest.push_back(static_cast<char8_t>((word >> shift) & 0xFFu));
        }
        return secret_hex(digest);
    }

    // 암호문 파일의 이름이다.
    [[nodiscard]] inline std::string secret_file_name(const std::u8string_view service, const std::u8string_view name)
    {
        const std::string plain { secret_hex(service) + "-" + secret_hex(name) };
        if (plain.size() <= secret_file_name_limit)
            return plain;
        // 's'는 16진 글자가 아니라 상한 안의 이름과 겹치지 않는다.
        return "sha256-" + secret_name_digest(plain);
    }

    // `service`마다 하나인 Keystore 키의 별칭이다.
    [[nodiscard]] inline std::string secret_key_alias(const std::u8string_view service)
    {
        const std::string encoded { secret_hex(service) };
        // 가장 짧은 `name`(1바이트, "-"까지 세 글자)과도 16진 파일 이름에 들지 않는 `service`는 그 이름의 파일이 없다.
        if (encoded.size() + 3 <= secret_file_name_limit)
            return "luil-secret:" + encoded;
        return "luil-secret:sha256-" + secret_name_digest(encoded);
    }
}
