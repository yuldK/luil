#include "android/secret_name_rules.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {
    using luil::android::secret_file_name;
    using luil::android::secret_key_alias;
    using luil::android::secret_name_digest;
}

TEST_CASE("The secret name digest is SHA-256", "[android][secret]")
{
    CHECK(secret_name_digest("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(secret_name_digest("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // 길이를 붙일 자리가 남는 마지막 길이, 블록이 하나 늘어나는 길이, 블록을 꼭 채운 길이, 여러 블록이다.
    CHECK(secret_name_digest(std::string(55, 'a')) == "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    CHECK(secret_name_digest(std::string(56, 'a')) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    CHECK(secret_name_digest(std::string(64, 'a')) == "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    CHECK(secret_name_digest(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

TEST_CASE("Secret names that fit a file name keep their hex file name", "[android][secret]")
{
    CHECK(secret_file_name(u8"service", u8"name") == "73657276696365-6e616d65");
    // 두 이름의 합이 125바이트면 ".tmp"를 붙여 255바이트다.
    const std::string longest { secret_file_name(u8"s", std::u8string(124, u8'n')) };
    CHECK(longest.size() == luil::android::secret_file_name_limit);
    CHECK(longest.starts_with("73-6e6e"));
}

TEST_CASE("Secret names too long for a file name are hashed", "[android][secret]")
{
    const std::string hashed { secret_file_name(u8"s", std::u8string(125, u8'n')) };
    CHECK(hashed == "sha256-3a65b1737b0706278b29cd07b603b39566efdff581f6df9efd83e57a33fcc804");
    // 경계를 옮긴 짝은 바이트를 이어 붙인 글이 같아도 다른 파일이다.
    CHECK(secret_file_name(u8"sn", std::u8string(124, u8'n')) != hashed);
    CHECK(secret_file_name(std::u8string(1000, u8's'), std::u8string(1000, u8'n')).size() == hashed.size());
}

TEST_CASE("The secret key alias keeps the hex service while a file for it could exist", "[android][secret]")
{
    CHECK(secret_key_alias(u8"service") == "luil-secret:73657276696365");
    const std::u8string longest(124, u8's');
    CHECK(secret_key_alias(longest) == "luil-secret:" + luil::android::secret_hex(longest));
    CHECK(secret_file_name(longest, u8"n").starts_with("7373"));
    CHECK(secret_key_alias(std::u8string(125, u8's')) == "luil-secret:sha256-fae6528de6da2bb7af39c632ecb494b392c1ad5f10538784e1a6e7e293b59e77");
}
