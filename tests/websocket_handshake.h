#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// WebSocket 시험 서버가 upgrade에 답하는 데 필요한 계산이다 (RFC 6455 4.2.2의 Sec-WebSocket-Accept).
// client와 같은 구현을 쓰면 둘이 함께 틀려도 통과하므로 시험이 따로 든다.
namespace luil::testing {
    [[nodiscard]] inline std::array<std::uint8_t, 20> websocket_sha1(const std::string_view text)
    {
        const auto rotate_left = [](const std::uint32_t value, const int bits) {
            return (value << bits) | (value >> (32 - bits));
        };

        std::vector<std::uint8_t> message { text.begin(), text.end() };
        const std::uint64_t bit_length { static_cast<std::uint64_t>(message.size()) * 8u };
        message.push_back(0x80u);
        while (message.size() % 64u != 56u)
            message.push_back(0u);
        for (int shift { 56 }; shift >= 0; shift -= 8)
            message.push_back(static_cast<std::uint8_t>(bit_length >> shift));

        std::array<std::uint32_t, 5> state { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
        for (std::size_t block { 0 }; block < message.size(); block += 64u)
        {
            std::array<std::uint32_t, 80> words {};
            for (std::size_t index { 0 }; index < 16u; ++index)
                words[index] = (static_cast<std::uint32_t>(message[block + index * 4u]) << 24u) | (static_cast<std::uint32_t>(message[block + index * 4u + 1u]) << 16u)
                    | (static_cast<std::uint32_t>(message[block + index * 4u + 2u]) << 8u) | static_cast<std::uint32_t>(message[block + index * 4u + 3u]);
            for (std::size_t index { 16 }; index < 80u; ++index)
                words[index] = rotate_left(words[index - 3u] ^ words[index - 8u] ^ words[index - 14u] ^ words[index - 16u], 1);

            std::uint32_t a { state[0] };
            std::uint32_t b { state[1] };
            std::uint32_t c { state[2] };
            std::uint32_t d { state[3] };
            std::uint32_t e { state[4] };
            for (std::size_t index { 0 }; index < 80u; ++index)
            {
                std::uint32_t mixed { 0 };
                std::uint32_t constant { 0 };
                if (index < 20u)
                {
                    mixed = (b & c) | (~b & d);
                    constant = 0x5A827999u;
                }
                else if (index < 40u)
                {
                    mixed = b ^ c ^ d;
                    constant = 0x6ED9EBA1u;
                }
                else if (index < 60u)
                {
                    mixed = (b & c) | (b & d) | (c & d);
                    constant = 0x8F1BBCDCu;
                }
                else
                {
                    mixed = b ^ c ^ d;
                    constant = 0xCA62C1D6u;
                }
                const std::uint32_t next { rotate_left(a, 5) + mixed + e + constant + words[index] };
                e = d;
                d = c;
                c = rotate_left(b, 30);
                b = a;
                a = next;
            }
            state[0] += a;
            state[1] += b;
            state[2] += c;
            state[3] += d;
            state[4] += e;
        }

        std::array<std::uint8_t, 20> digest {};
        for (std::size_t index { 0 }; index < 20u; ++index)
            digest[index] = static_cast<std::uint8_t>(state[index / 4u] >> (24u - (index % 4u) * 8u));
        return digest;
    }

    // 요청의 `Sec-WebSocket-Key`에 답할 `Sec-WebSocket-Accept` 값이다.
    [[nodiscard]] inline std::string websocket_accept(const std::string_view key)
    {
        const std::array<std::uint8_t, 20> digest { websocket_sha1(std::string { key } + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11") };
        constexpr std::string_view alphabet { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };
        std::string text {};
        for (std::size_t index { 0 }; index < digest.size(); index += 3u)
        {
            const std::size_t count { digest.size() - index < 3u ? digest.size() - index : 3u };
            std::uint32_t group { static_cast<std::uint32_t>(digest[index]) << 16u };
            if (count > 1u)
                group |= static_cast<std::uint32_t>(digest[index + 1u]) << 8u;
            if (count > 2u)
                group |= digest[index + 2u];
            text.push_back(alphabet[(group >> 18u) & 0x3Fu]);
            text.push_back(alphabet[(group >> 12u) & 0x3Fu]);
            text.push_back(count > 1u ? alphabet[(group >> 6u) & 0x3Fu] : '=');
            text.push_back(count > 2u ? alphabet[group & 0x3Fu] : '=');
        }
        return text;
    }
}
