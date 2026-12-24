#include "dns_test_packets.h"
#include "sample_dib.h"
#include "sample_image_bytes.h"

#include "macos/instance_message.h"
#include "win32/instance_message.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// 퍼징의 씨앗을 짓는다: `luil_fuzz_seeds <폴더>`. 진입점마다 하위 폴더 하나다.
// 시험이 쓰는 견본과 짓기 함수로 만들므로 저장소에 바이너리 파일을 두지 않는다.
namespace {
    class seed_folder
    {
    public:
        seed_folder(const std::filesystem::path& root, const std::string_view name)
            : folder_ { root / name }
        {
            std::filesystem::create_directories(folder_);
        }

        void add(const std::string_view name, const std::span<const std::byte> bytes) const
        {
            std::ofstream file { folder_ / name, std::ios::binary | std::ios::trunc };
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            file.close();
            if (file.fail())
                throw std::runtime_error { "A fuzzing seed could not be written." };
        }

        void add(const std::string_view name, const std::u8string_view text) const
        {
            add(name, std::as_bytes(std::span { text }));
        }

        void add(const std::string_view name, const std::string_view text) const
        {
            add(name, std::as_bytes(std::span { text }));
        }

    private:
        std::filesystem::path folder_ {};
    };

    void write_dns(const std::filesystem::path& root)
    {
        const seed_folder folder { root, "dns_message" };
        const std::vector<std::uint8_t> response { dns_test::nas_response() };
        folder.add("nas", std::as_bytes(std::span { response }));

        // 압축 이름을 쓰는 응답이다. PTR의 값이 앞에 적은 서비스 이름을 가리킨다.
        dns_test::packet compressed {};
        const std::size_t service { compressed.name("_smb._tcp.local") };
        compressed.raw({ 0, 12, 0x80, 0x01, 0, 0, 0, 120, 0, 6 });
        compressed.pointer_name("NAS", service);
        compressed.count_record();
        const std::vector<std::uint8_t> bytes { compressed.finish() };
        folder.add("compressed", std::as_bytes(std::span { bytes }));
    }

    void write_html(const std::filesystem::path& root)
    {
        const seed_folder folder { root, "rich_text_html" };
        folder.add("marks", std::u8string_view { u8"<p>a <b>굵게 <i>기울임</i></b> <u>밑줄</u> <code>x &lt; y</code></p>" });
        folder.add("links", std::u8string_view { u8"<a href=' https://example.com/?a=1&amp;b=2 '><b>a</b>b</a> <a href='javascript:x'>c</a>" });
        folder.add("style", std::u8string_view { u8"<span style='font-weight:700;font-style:italic;white-space:pre'>a  b</span>" });
        folder.add("blocks", std::u8string_view { u8"<html><head><title>t</title><style>p{}</style></head><body><!-- c --><table><tr><td>1</td><td>2</td></tr></table><ul><li>x<br>y</ul></body></html>" });
        folder.add("references", std::u8string_view { u8"&#x1F600;&#44032;&nbsp;&amp;amp;&#0;&#xD800;&unknown;" });
    }

    void write_markdown(const std::filesystem::path& root)
    {
        const seed_folder folder { root, "markdown" };
        folder.add("inline", std::u8string_view { u8"# 제목\n\n**굵게** *기울임* ~~취소~~ `code` [링크](https://example.com \"t\") ![그림](a.png)\n" });
        folder.add("blocks", std::u8string_view { u8"> 인용\n> - a\n>   1. b\n\n---\n\n```cpp\nint x;\n```\n\n    indented\n" });
        folder.add("references", std::u8string_view { u8"[a][r] <https://example.com> &amp; &#44032; <b>html</b>\n\n[r]: https://example.com/x\n" });
        // 강조의 한쪽 표식이 링크 주소 안에 있다. 분석기는 닫는 사건만, 또는 여는 사건만 받는다.
        folder.add("unopened", std::u8string_view { u8"[](*)*" });
        folder.add("unclosed", std::u8string_view { u8"*[a](*)\n\n- [b](x)\n" });
    }

    void write_dib(const std::filesystem::path& root)
    {
        using luil::testing::bi_bitfields;
        using luil::testing::dib_spec;
        using luil::testing::make_dib;

        const seed_folder folder { root, "clipboard_dib" };
        const std::vector<luil::testing::rgba> pixels {
            { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 },
            { 255, 255, 0, 255 }, { 0, 255, 255, 255 }, { 10, 20, 30, 128 },
        };
        const std::vector<luil::testing::rgba> indices { { 0 }, { 1 }, { 0 }, { 1 }, { 1 }, { 0 } };
        const std::array<std::uint32_t, 4> masks { 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u };
        const auto add = [&folder](const std::string_view name, const std::vector<std::uint8_t>& bytes) {
            folder.add(name, std::as_bytes(std::span { bytes }));
        };
        add("rgb24", make_dib(dib_spec { .width = 3, .height = 2, .bit_count = 24 }, pixels));
        add("rgb32_top_down", make_dib(dib_spec { .width = 3, .height = -2 }, pixels));
        add("masks_after_header", make_dib(dib_spec { .width = 3, .height = 2, .compression = bi_bitfields, .masks = masks }, pixels));
        add("v5", make_dib(dib_spec { .header_size = 124, .width = 3, .height = 2, .compression = bi_bitfields, .masks = masks }, pixels));
        add("palette8", make_dib(dib_spec { .width = 3, .height = 2, .bit_count = 8, .palette = { { 255, 0, 0 }, { 0, 0, 255 } } }, indices));
    }

    void write_images(const std::filesystem::path& root)
    {
        const seed_folder folder { root, "image_decode" };
        folder.add("quadrant_png", std::as_bytes(std::span { luil::testing::sample_quadrant_png }));
        folder.add("solid_png", std::as_bytes(std::span { luil::testing::sample_solid_png }));
        folder.add("animated_gif", std::as_bytes(std::span { luil::testing::sample_animated_gif }));
        folder.add("svg", std::string_view { R"(<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8" viewBox="0 0 8 8"><g fill="red"><path d="M0 0h4v4z"/><circle cx="4" cy="4" r="2"/></g></svg>)" });
        folder.add("lottie", std::string_view { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,"layers":[{"ty":1,"ip":0,"op":10,"st":0,"sw":4,"sh":4,"sc":"#ff0000","ks":{}}]})" });
        // 문서의 구조를 재는 갈래다: 겹친 참조, 합치는 윤곽, 이어받는 filter와 도형 항목.
        folder.add("svg_structure", std::string_view { R"svg(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" viewBox="0 0 8 8"><defs><path id="p" d="M0 0H4V4Z"/><clipPath id="c"><use xlink:href="#p" x="1"/><g transform="translate(2 0)"><rect width="4" height="4" rx="1"/><polygon points="0,0 4,0 2,4"/></g></clipPath><filter id="f"><feComponentTransfer result="a"/><feBlend style="in:a;in2:SourceGraphic"/></filter></defs><circle cx="4" cy="4" r="3" clip-path="url(#c)" filter="url(#f)"/></svg>)svg" });
        folder.add("lottie_structure", std::string_view { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,"layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[{"ty":"gr","it":[{"ty":"sh","ks":{"a":0,"k":{"c":true,"v":[[0,0],[4,0],[2,4]],"i":[[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0]]}}},{"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[2,2]},"r":{"a":0,"k":0}},{"ty":"mm","mm":2},{"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}}]},{"ty":"op","a":{"a":0,"k":1},"lj":1},{"ty":"rp","c":{"a":1,"k":[{"t":0,"s":[1]},{"t":9,"s":[3]}]},"o":{"a":0,"k":0},"m":1,"tr":{"ty":"tr"}}]}]})" });
    }

    void write_instances(const std::filesystem::path& root)
    {
        const std::vector<std::u8string> arguments { u8"a.txt", u8"한글 인자.txt", u8"emoji \U0001F600", u8"", u8"--flag=value" };
        const auto units { luil::win32::encode_instance_message(arguments, u8"C:\\work", true) };
        const auto empty_units { luil::win32::encode_instance_message({}, u8"", false) };
        const auto bytes { luil::macos::encode_instance_message(arguments, u8"/work", true) };
        const auto empty_bytes { luil::macos::encode_instance_message({}, u8"", false) };
        if (units.ok() == false || empty_units.ok() == false || bytes.ok() == false || empty_bytes.ok() == false)
            throw std::runtime_error { "An instance message seed could not be encoded." };

        const seed_folder win32 { root, "instance_message_win32" };
        win32.add("arguments", std::as_bytes(std::span { units.units }));
        win32.add("empty", std::as_bytes(std::span { empty_units.units }));
        const seed_folder unix_socket { root, "instance_message_unix" };
        unix_socket.add("arguments", std::span<const std::byte> { bytes.bytes });
        unix_socket.add("empty", std::span<const std::byte> { empty_bytes.bytes });
    }
}

int wmain(const int count, const wchar_t* const* const arguments)
{
    if (count != 2)
    {
        std::fputs("usage: luil_fuzz_seeds <folder>\n", stderr);
        return 2;
    }

    try
    {
        const std::filesystem::path root { arguments[1] };
        write_dns(root);
        write_html(root);
        write_markdown(root);
        write_dib(root);
        write_images(root);
        write_instances(root);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
