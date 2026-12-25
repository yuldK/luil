// 선택 노드 여섯(dock·pager·time_picker·합자 caret·media·websocket)의 실제 시험이다.
// 바깥 자원 없이 돈다. WebSocket은 test 안의 되돌이 서버와 주고받고, 미디어는 test가 임시 폴더에 만든
// 무음 WAV와 검은 AVI를 음량 0으로 연다.
#include "luil/luil.h"
#include "luil/net/websocket_client.h"
#include "luil/win32/media_player.h"
#include "luil/win32/video_frame_player.h"
#include "host/font_registry.h"
#include "selected_nodes/scene.h"
#include "loopback_socket.h"
#include "ui/ligature_carets.h"
#include "websocket_test_server.h"
#include "win32/media_player_events.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <windows.h>
#include <mfapi.h>
#include <mferror.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <limits>
#include <atomic>
#include <vector>

using namespace std::chrono_literals;

namespace {
    std::string s8(const std::u8string_view text)
    {
        return { text.begin(), text.end() };
    }
}

namespace {
    // ---------- 공통 ----------
    const luil::ui_element* find_id(const luil::ui_element& node, const luil::ui_element_id& id)
    {
        if (node.id() == id)
            return &node;
        for (const auto& child : node.children())
            if (const auto* found { find_id(*child, id) }; found != nullptr)
                return found;
        return nullptr;
    }

    void collect(const luil::ui_element& node, std::vector<const luil::ui_element*>& out)
    {
        out.push_back(&node);
        for (const auto& child : node.children())
            collect(*child, out);
    }

    template<typename T>
    std::vector<T> messages_of(const std::vector<luil::input_action>& actions)
    {
        std::vector<T> out {};
        for (const auto& action : actions)
            if (const auto* message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* value { message->get<T>() }; value != nullptr)
                    out.push_back(*value);
        return out;
    }

    // ---------- dock ----------
    luil::dock_layout three_groups()
    {
        // root = [editor, inspector] | right: [console]
        luil::dock_layout layout {};
        layout.root.panels = { u8"editor", u8"inspector", u8"console" };
        layout.root.selected = u8"editor";
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = u8"root", .placement = luil::dock_placement::right }));
        return layout;
    }

    const luil::dock_node* group_of(const luil::dock_node& node, const std::u8string& panel)
    {
        if (std::ranges::find(node.panels, panel) != node.panels.end())
            return &node;
        for (const auto& child : node.children)
            if (const auto* found { group_of(child, panel) }; found != nullptr)
                return found;
        return nullptr;
    }

    const luil::dock_node* group_of(const luil::dock_layout& layout, const std::u8string& panel)
    {
        if (const auto* found { group_of(layout.root, panel) }; found != nullptr)
            return found;
        for (const auto& item : layout.floating)
            if (const auto* found { group_of(item.group, panel) }; found != nullptr)
                return found;
        return nullptr;
    }

    std::size_t panel_count(const luil::dock_node& node)
    {
        std::size_t count { node.panels.size() };
        for (const auto& child : node.children)
            count += panel_count(child);
        return count;
    }

    std::size_t panel_count(const luil::dock_layout& layout)
    {
        std::size_t count { panel_count(layout.root) };
        for (const auto& item : layout.floating)
            count += panel_count(item.group);
        return count;
    }

    // 떠 있는 패널의 머리 자리에 세우는 시험용 손잡이다. 끈 만큼(tree의 물리 픽셀)을 받은 함수로 메시지로 만든다.
    class drag_strip final : public luil::ui_element
    {
    public:
        drag_strip(luil::ui_element_id id, std::function<luil::input_action(float, float)> emit)
            : ui_element { std::move(id) }
        {
            luil::pointer_drag_target target {};
            target.follows_pointer = true;
            target.on_move = [emit = std::move(emit)](const luil::ui_action_context& previous, const luil::ui_action_context& current) -> std::vector<luil::input_action> {
                return { emit(current.x - previous.x, current.y - previous.y) };
            };
            set_pointer_drag_target(std::move(target));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    struct dock_fixture
    {
        luil::dock_layout layout {};
        std::shared_ptr<luil::ui_tree> tree {};
        std::function<std::unique_ptr<luil::ui_element>(const luil::dock_floating_context&)> floating_header {};
        float floating_header_height { 0.0f };
        // dock이 서는 자리다 (논리 픽셀).
        luil::size_f extent { 1000.0f, 600.0f };

        std::shared_ptr<luil::ui_tree> build(const float scale = 1.0f)
        {
            luil::dock_config config {};
            config.owner = u8"d";
            config.layout = layout;
            config.panels = { { u8"editor", u8"Editor" }, { u8"inspector", u8"Inspector" }, { u8"console", u8"Console" }, { u8"notes", u8"Notes" } };
            config.change = [](luil::dock_command command) { return luil::make_app_action(std::move(command)); };
            config.content = [](const std::u8string& panel) {
                return std::make_unique<luil::label_element>(luil::ui_element_id { luil::application_element_kind(900), panel }, luil::label_config { .text = panel });
            };
            config.floating_header = floating_header;
            config.floating_header_height = floating_header_height;
            tree =std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::dock_element>(std::move(config)), { 0.0f, 0.0f, extent.width * scale, extent.height * scale }, scale));
            return tree;
        }
    };

    // ---------- websocket ----------
    struct ws_log
    {
        std::mutex mutex {};
        std::condition_variable changed {};
        std::vector<luil::net::websocket_event> events {};
        void push(luil::net::websocket_event event)
        {
            {
                const std::scoped_lock lock { mutex };
                events.push_back(std::move(event));
            }
            changed.notify_all();
        }
        bool wait(const std::function<bool(const std::vector<luil::net::websocket_event>&)>& done, const std::chrono::milliseconds timeout = 5000ms)
        {
            std::unique_lock lock { mutex };
            return changed.wait_for(lock, timeout, [&] { return done(events); });
        }
        std::vector<luil::net::websocket_event> snapshot()
        {
            const std::scoped_lock lock { mutex };
            return events;
        }
    };

    bool has_kind(const std::vector<luil::net::websocket_event>& events, const luil::net::websocket_event_kind kind)
    {
        return std::ranges::any_of(events, [&](const auto& e) { return e.kind == kind; });
    }

    std::size_t count_kind(const std::vector<luil::net::websocket_event>& events, const luil::net::websocket_event_kind kind)
    {
        return static_cast<std::size_t>(std::ranges::count_if(events, [&](const auto& e) { return e.kind == kind; }));
    }

    std::string text_of(const luil::net::websocket_event& event)
    {
        return event.data != nullptr ? std::string { event.data->begin(), event.data->end() } : std::string {};
    }

    std::u8string u8(const std::string& text)
    {
        return { text.begin(), text.end() };
    }

    // 서버가 되돌이 주소라 시스템 proxy를 찾지 않는다. 기본값의 길은 echo 시험 하나가 본다.
    std::unique_ptr<luil::net::websocket_client> connect(ws_log& log, const luil::testing::websocket_test_server& server, const std::string_view path
        , luil::net::websocket_client_config config = {}, const std::chrono::milliseconds connect_timeout = 3000ms
    )
    {
        config.deliver = [&log](luil::net::websocket_event event) { log.push(std::move(event)); };
        std::u8string error {};
        auto client { luil::net::websocket_client::create({ .url = server.url(path), .connect_timeout = connect_timeout, .use_system_proxy = false }, std::move(config), error) };
        REQUIRE(client != nullptr);
        return client;
    }

    // 들어온 연결을 완성하지 않는 port다. 여기 잇는 client는 잇는 중에 머문다.
    class held_connect_port
    {
    public:
        held_connect_port()
        {
            sockets_ready_ = luil::testing::loopback_socket::startup();
            if (sockets_ready_ == false)
                return;
            socket_ = luil::testing::loopback_socket::bind_loopback(false, port_);
            if (socket_ == luil::testing::loopback_no_socket || luil::testing::loopback_socket::listen_without_connecting(socket_) == false)
                port_ = 0;
        }

        held_connect_port(const held_connect_port&) = delete;
        held_connect_port& operator=(const held_connect_port&) = delete;

        ~held_connect_port()
        {
            if (socket_ != luil::testing::loopback_no_socket)
                luil::testing::loopback_socket::close(socket_);
            if (sockets_ready_)
                luil::testing::loopback_socket::cleanup();
        }

        // 0이면 세우지 못했다.
        [[nodiscard]] std::uint16_t port() const noexcept
        {
            return port_;
        }

        // client의 연결 요청이 닿을 때까지 기다린다.
        [[nodiscard]] bool wait_connecting(const std::chrono::microseconds limit) const
        {
            bool failed { false };
            return luil::testing::loopback_socket::wait_readable(socket_, limit, failed);
        }

    private:
        std::uintptr_t socket_ { luil::testing::loopback_no_socket };
        std::uint16_t port_ { 0 };
        bool sockets_ready_ { false };
    };

    // ---------- media ----------
    struct media_log
    {
        std::mutex mutex {};
        std::vector<luil::win32::media_event> events {};
        std::thread::id thread {};
        void push(luil::win32::media_event event)
        {
            const std::scoped_lock lock { mutex };
            thread = std::this_thread::get_id();
            events.push_back(std::move(event));
        }
        std::vector<luil::win32::media_event> snapshot()
        {
            const std::scoped_lock lock { mutex };
            return events;
        }
        bool saw(const luil::win32::media_state state)
        {
            const std::scoped_lock lock { mutex };
            return std::ranges::any_of(events, [&](const auto& e) { return e.state == state; });
        }
    };

    // UI thread의 메시지를 돌리며 조건을 기다린다.
    bool pump_until(const std::function<bool()>& done, const std::chrono::milliseconds timeout = 8000ms)
    {
        const auto until { std::chrono::steady_clock::now() + timeout };
        while (std::chrono::steady_clock::now() < until)
        {
            MSG message {};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (done())
                return true;
            std::this_thread::sleep_for(10ms);
        }
        return done();
    }

    // 임시 폴더에 내용을 써 두고 소멸할 때 지우는 파일이다. 이름에 process id를 넣어 함께 도는 실행과 겹치지 않는다.
    class temporary_file
    {
    public:
        temporary_file(const std::string_view extension, const std::string& bytes)
        {
            static std::atomic<int> next { 0 };
            path_ = std::filesystem::temp_directory_path()
                / ("luil-media-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++next) + std::string { extension });
            std::ofstream stream { path_, std::ios::binary };
            stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            stream.close();
            REQUIRE(stream.good());
        }

        temporary_file(const temporary_file&) = delete;
        temporary_file& operator=(const temporary_file&) = delete;

        ~temporary_file()
        {
            std::error_code ignored {};
            std::filesystem::remove(path_, ignored);
        }

        [[nodiscard]] const std::filesystem::path& file() const noexcept
        {
            return path_;
        }

        [[nodiscard]] std::u8string path() const
        {
            return path_.u8string();
        }

    private:
        std::filesystem::path path_ {};
    };

    // RIFF 계열(WAV·AVI)의 값은 little endian이다.
    void put_u16(std::string& out, const std::uint32_t value)
    {
        out.push_back(static_cast<char>(value & 0xffu));
        out.push_back(static_cast<char>((value >> 8u) & 0xffu));
    }

    void put_u32(std::string& out, const std::uint32_t value)
    {
        put_u16(out, value & 0xffffu);
        put_u16(out, value >> 16u);
    }

    // `tag`, 길이, 내용이다. 여기서 만드는 내용은 모두 짝수 길이라 채움 바이트가 없다.
    std::string riff_chunk(const std::string_view tag, const std::string& body)
    {
        std::string out { tag };
        put_u32(out, static_cast<std::uint32_t>(body.size()));
        out += body;
        return out;
    }

    // 표본이 모두 0인 PCM WAV다 (8 kHz, 16 bit, mono). 음량과 무관하게 소리가 나지 않는다.
    std::string silent_wav(const std::chrono::milliseconds length)
    {
        constexpr std::uint32_t rate { 8000 };
        std::string format {};
        put_u16(format, 1);
        put_u16(format, 1);
        put_u32(format, rate);
        put_u32(format, rate * 2u);
        put_u16(format, 2);
        put_u16(format, 16);
        const std::string samples(static_cast<std::size_t>(rate) * static_cast<std::size_t>(length.count()) / 1000u * 2u, '\0');
        return riff_chunk("RIFF", "WAVE" + riff_chunk("fmt ", format) + riff_chunk("data", samples));
    }

    // 압축하지 않은 검은 frame만 든 AVI다 (RGB24, 초당 10 frame). `width`는 4의 배수여야 한다.
    std::string black_avi(const std::uint32_t width, const std::uint32_t height, const std::uint32_t frames)
    {
        const std::uint32_t frame_bytes { width * height * 3u };
        std::string main_header {};
        for (const std::uint32_t value : { 100000u, frame_bytes * 10u, 0u, 0x10u, frames, 0u, 1u, frame_bytes, width, height, 0u, 0u, 0u, 0u })
            put_u32(main_header, value);
        std::string stream_header { "vidsDIB " };
        for (const std::uint32_t value : { 0u, 0u, 0u, 1u, 10u, 0u, frames, frame_bytes, 0xffffffffu, 0u })
            put_u32(stream_header, value);
        put_u32(stream_header, 0);
        put_u16(stream_header, width);
        put_u16(stream_header, height);
        std::string format {};
        put_u32(format, 40);
        put_u32(format, width);
        put_u32(format, height);
        put_u16(format, 1);
        put_u16(format, 24);
        for (const std::uint32_t value : { 0u, frame_bytes, 0u, 0u, 0u, 0u })
            put_u32(format, value);

        const std::string frame { riff_chunk("00db", std::string(frame_bytes, '\0')) };
        std::string movie { "movi" };
        std::string index {};
        for (std::uint32_t at { 0 }; at < frames; ++at)
        {
            index += "00db";
            put_u32(index, 0x10);
            put_u32(index, static_cast<std::uint32_t>(movie.size()));
            put_u32(index, frame_bytes);
            movie += frame;
        }
        const std::string streams { riff_chunk("LIST", "strl" + riff_chunk("strh", stream_header) + riff_chunk("strf", format)) };
        const std::string headers { riff_chunk("LIST", "hdrl" + riff_chunk("avih", main_header) + streams) };
        return riff_chunk("RIFF", "AVI " + headers + riff_chunk("LIST", movie) + riff_chunk("idx1", index));
    }

    // Media Foundation이 없는 Windows(미디어 기능을 뺀 구성)에서만 건너뛴다.
    void require_media_foundation()
    {
        if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE)))
            SKIP("Media Foundation is not available on this machine.");
        (void)MFShutdown();
    }

    // `state`나 `failed`가 올 때까지 기다린다. 참이면 `state`를 보았다.
    //  - 소리 장치가 없는 기계에서는 재생기가 그 오류로 답한다. 그때만 건너뛴다.
    bool await_state(media_log& log, const luil::win32::media_state state, const std::chrono::milliseconds timeout = 8000ms)
    {
        pump_until([&] { return log.saw(state) || log.saw(luil::win32::media_state::failed); }, timeout);
        for (const auto& event : log.snapshot())
            if (event.native_error == MF_E_NO_AUDIO_PLAYBACK_DEVICE)
                SKIP("There is no audio playback device.");
        return log.saw(state);
    }

    // ---------- GDEF 표 짓기 ----------
    struct caret_spec
    {
        std::uint16_t format { 1 };
        std::int16_t value { 0 };
        std::uint16_t device { 0 };
    };

    void put(std::vector<std::uint8_t>& bytes, const std::size_t at, const std::uint16_t value)
    {
        if (bytes.size() < at + 2)
            bytes.resize(at + 2);
        bytes[at] = static_cast<std::uint8_t>(value >> 8);
        bytes[at + 1] = static_cast<std::uint8_t>(value & 0xff);
    }

    // glyph마다 caret 목록이 있는 GDEF 1.0 표다. coverage_format 2면 연속 범위 하나로 적는다.
    std::vector<std::uint8_t> gdef_table(const std::vector<std::pair<std::uint16_t, std::vector<caret_spec>>>& glyphs, const int coverage_format = 1)
    {
        std::vector<std::uint8_t> b(12, 0);
        put(b, 0, 1);
        put(b, 2, 0);
        put(b, 8, 12);
        const std::size_t list { 12 };
        const std::size_t count { glyphs.size() };
        std::size_t at { list + 4 + count * 2 };
        put(b, list + 2, static_cast<std::uint16_t>(count));
        // coverage
        put(b, list, static_cast<std::uint16_t>(at - list));
        if (coverage_format == 1)
        {
            put(b, at, 1);
            put(b, at + 2, static_cast<std::uint16_t>(count));
            for (std::size_t i { 0 }; i < count; ++i)
                put(b, at + 4 + i * 2, glyphs[i].first);
            at += 4 + count * 2;
        }
        else
        {
            put(b, at, 2);
            put(b, at + 2, 1);
            put(b, at + 4, glyphs.front().first);
            put(b, at + 6, glyphs.back().first);
            put(b, at + 8, 0);
            at += 10;
        }
        for (std::size_t i { 0 }; i < count; ++i)
        {
            const auto& carets { glyphs[i].second };
            put(b, list + 4 + i * 2, static_cast<std::uint16_t>(at - list));
            const std::size_t lig { at };
            put(b, lig, static_cast<std::uint16_t>(carets.size()));
            std::size_t value { lig + 2 + carets.size() * 2 };
            for (std::size_t j { 0 }; j < carets.size(); ++j)
            {
                put(b, lig + 2 + j * 2, static_cast<std::uint16_t>(value - lig));
                put(b, value, carets[j].format);
                put(b, value + 2, static_cast<std::uint16_t>(carets[j].value));
                value += 4;
                if (carets[j].format == 3)
                {
                    put(b, value, carets[j].device);
                    value += 2;
                }
            }
            at = value;
        }
        b.resize(at);
        return b;
    }
}

// =====================================================================
// 도킹 패널
// =====================================================================

TEST_CASE("dock: moves keep every panel and refuse bad targets without changing the layout", "[selected][dock]")
{
    auto layout { three_groups() };
    REQUIRE(luil::valid_dock_layout(layout));
    REQUIRE(layout.root.children.size() == 2);
    REQUIRE(panel_count(layout) == 3);

    SECTION("같은 그룹 안의 순서 바꾸기")
    {
        const auto key { group_of(layout, u8"editor")->key };
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"editor", .target = key, .relative_to = u8"inspector", .side = luil::drop_side::after }));
        REQUIRE(group_of(layout, u8"editor")->panels == std::vector<std::u8string> { u8"inspector", u8"editor" });
        REQUIRE(group_of(layout, u8"editor")->selected == u8"editor");
        // 자기 자신 앞에 놓기는 이동이 아니다.
        const auto before { layout };
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .panel = u8"editor", .target = key, .relative_to = u8"editor" }));
        REQUIRE(group_of(layout, u8"editor")->panels == group_of(before, u8"editor")->panels);
    }
    SECTION("다른 그룹으로 옮기면 빈 그룹과 한쪽만 남은 분할이 정리된다")
    {
        const auto target { group_of(layout, u8"editor")->key };
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = target }));
        REQUIRE(layout.root.children.empty());
        REQUIRE(layout.root.panels.size() == 3);
        REQUIRE(layout.root.selected == u8"console");
        REQUIRE(luil::valid_dock_layout(layout));
    }
    SECTION("가장자리 놓기는 분할을 만든다 (네 방향)")
    {
        for (const auto placement : { luil::dock_placement::left, luil::dock_placement::right, luil::dock_placement::top, luil::dock_placement::bottom })
        {
            auto copy { layout };
            const auto target { group_of(copy, u8"editor")->key };
            REQUIRE(luil::apply_dock_command(copy, { .panel = u8"inspector", .target = target, .placement = placement }));
            REQUIRE(luil::valid_dock_layout(copy));
            REQUIRE(panel_count(copy) == 3);
            REQUIRE(group_of(copy, u8"inspector")->panels == std::vector<std::u8string> { u8"inspector" });
            REQUIRE(group_of(copy, u8"inspector") != group_of(copy, u8"editor"));
        }
    }
    SECTION("한 패널뿐인 그룹을 자기 가장자리에 놓아도 패널이 사라지지 않는다")
    {
        const auto target { group_of(layout, u8"console")->key };
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = target, .placement = luil::dock_placement::left }) == true);
        REQUIRE(panel_count(layout) == 3);
        REQUIRE(group_of(layout, u8"console") != nullptr);
        REQUIRE(luil::valid_dock_layout(layout));
    }
    SECTION("중첩 분할 셋")
    {
        layout.root = { .key = u8"root", .panels = { u8"editor", u8"inspector", u8"console", u8"notes" }, .selected = u8"editor" };
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"inspector", .target = u8"root", .placement = luil::dock_placement::right }));
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = group_of(layout, u8"inspector")->key, .placement = luil::dock_placement::bottom }));
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"notes", .target = group_of(layout, u8"console")->key, .placement = luil::dock_placement::left }));
        REQUIRE(luil::valid_dock_layout(layout));
        REQUIRE(panel_count(layout) == 4);
        // 하나씩 되붙이면 다시 한 그룹이 된다.
        const auto home { group_of(layout, u8"editor")->key };
        for (const auto* panel : { u8"notes", u8"console", u8"inspector" })
            REQUIRE(luil::apply_dock_command(layout, { .panel = panel, .target = group_of(layout, u8"editor")->key }));
        REQUIRE(layout.root.children.empty());
        REQUIRE(layout.root.panels.size() == 4);
        REQUIRE(layout.root.key == home);
    }
    SECTION("떼어 띄우고 다시 붙이기")
    {
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::detach, .panel = u8"inspector", .bounds = { 10.0f, 20.0f, 200.0f, 100.0f } }));
        REQUIRE(layout.floating.size() == 1);
        REQUIRE(layout.floating[0].bounds.x == 10.0f);
        REQUIRE(layout.floating[0].group.panels == std::vector<std::u8string> { u8"inspector" });
        const auto floating_key { layout.floating[0].group.key };
        // 떠 있는 그룹에 다른 패널을 합친다.
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = floating_key }));
        REQUIRE(layout.floating[0].group.panels.size() == 2);
        REQUIRE(layout.root.children.empty());
        // 띄운 것의 위치 옮기기·앞으로 세우기
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::reposition, .target = floating_key, .bounds = { 5.0f, -5.0f } }));
        REQUIRE(layout.floating[0].bounds.x == 15.0f);
        REQUIRE(layout.floating[0].bounds.y == 15.0f);
        // 모두 되붙이면 떠 있는 그룹이 사라진다.
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"inspector", .target = layout.root.key }));
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = layout.root.key }));
        REQUIRE(layout.floating.empty());
        REQUIRE(panel_count(layout) == 3);
    }
    SECTION("잘못된 명령은 거절하고 원본을 지킨다")
    {
        const auto before { layout };
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .panel = u8"nope", .target = u8"root" }));
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .panel = u8"editor", .target = u8"missing" }));
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::select, .panel = u8"console", .target = group_of(layout, u8"editor")->key }));
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize, .target = group_of(layout, u8"editor")->key, .delta = 0.1f }));
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::raise, .target = u8"root" }));
        // 분할(자식 있는 node) 위로의 move는 받지 않는다.
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .panel = u8"editor", .target = layout.root.key }));
        REQUIRE(panel_count(layout) == panel_count(before));
        REQUIRE(layout.root.children.size() == before.root.children.size());
    }
    SECTION("resize는 비율을 0.05~0.95로 묶는다")
    {
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize, .target = layout.root.key, .delta = 5.0f }));
        REQUIRE(layout.root.ratio == Catch::Approx(0.95f));
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize, .target = layout.root.key, .delta = -5.0f }));
        REQUIRE(layout.root.ratio == Catch::Approx(0.05f));
        REQUIRE_FALSE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize, .target = layout.root.key, .delta = std::numeric_limits<float>::quiet_NaN() }));
    }
    SECTION("resize_to는 비율을 그 값으로 정하고 같은 범위로 묶는다")
    {
        const auto resize_to = [&layout](const std::u8string& target, const float ratio) {
            return luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize_to, .target = target, .ratio = ratio });
        };
        REQUIRE(resize_to(layout.root.key, 0.3f));
        REQUIRE(layout.root.ratio == 0.3f);
        REQUIRE(resize_to(layout.root.key, 0.3f));
        REQUIRE(layout.root.ratio == 0.3f);
        REQUIRE(resize_to(layout.root.key, 5.0f));
        REQUIRE(layout.root.ratio == 0.95f);
        REQUIRE(resize_to(layout.root.key, -5.0f));
        REQUIRE(layout.root.ratio == 0.05f);
        // 분할이 아닌 것, 없는 것, 유한하지 않은 값은 거절하고 원본을 지킨다.
        REQUIRE_FALSE(resize_to(layout.root.key, std::numeric_limits<float>::quiet_NaN()));
        REQUIRE_FALSE(resize_to(group_of(layout, u8"editor")->key, 0.4f));
        REQUIRE_FALSE(resize_to(u8"missing", 0.4f));
        REQUIRE(layout.root.ratio == 0.05f);
        REQUIRE(panel_count(layout) == 3);
    }
    SECTION("중복 key·panel은 잘못된 layout이다")
    {
        auto bad { layout };
        bad.root.children[1].panels.push_back(u8"editor");
        REQUIRE_FALSE(luil::valid_dock_layout(bad));
        REQUIRE_FALSE(luil::apply_dock_command(bad, { .panel = u8"inspector", .target = bad.root.children[1].key }));
    }
}

TEST_CASE("dock: an element wires tab select, group edge drop, tab-bar drop, and unclaimed detach to commands", "[selected][dock]")
{
    dock_fixture fixture {};
    fixture.layout = three_groups();
    auto tree { fixture.build() };
    const auto& root { *tree->root() };
    const auto left_key { group_of(fixture.layout, u8"editor")->key };
    const auto right_key { group_of(fixture.layout, u8"console")->key };

    // 탭은 tab_bar 안의 tab이다. 같은 key의 탭이 다른 그룹에 둘 있지 않으니 kind+owner로 찾는다.
    const auto* editor_tab { find_id(root, { luil::ui_element_kind::tab, u8"editor" }) };
    const auto* console_tab { find_id(root, { luil::ui_element_kind::tab, u8"console" }) };
    const auto* inspector_tab { find_id(root, { luil::ui_element_kind::tab, u8"inspector" }) };
    REQUIRE(editor_tab != nullptr);
    REQUIRE(console_tab != nullptr);
    REQUIRE(inspector_tab != nullptr);

    SECTION("탭 누르기는 select 명령이다")
    {
        const auto* action { inspector_tab->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        const auto commands { messages_of<luil::dock_command>((*action)({ inspector_tab->id(), 0.0f, 0.0f })) };
        REQUIRE(commands.size() == 1);
        REQUIRE(commands[0].operation == luil::dock_operation::select);
        REQUIRE(commands[0].target == left_key);
        REQUIRE(luil::apply_dock_command(fixture.layout, commands[0]));
        REQUIRE(group_of(fixture.layout, u8"inspector")->selected == u8"inspector");
    }
    SECTION("다른 그룹 본문의 가장자리로 놓으면 그 방향 분할이다")
    {
        REQUIRE(console_tab->drag() != nullptr);
        const auto payload { console_tab->drag()->make_payload({ console_tab->id(), console_tab->bounds().x + 5.0f, console_tab->bounds().y + 5.0f }) };
        const auto* group { find_id(root, { luil::ui_element_kind::dock_group, u8"d/" + left_key }) };
        REQUIRE(group != nullptr);
        REQUIRE(group->drop() != nullptr);
        REQUIRE(group->drop()->accepts(payload));
        const auto box { group->bounds() };
        struct probe
        {
            float fx;
            float fy;
            luil::dock_placement expected;
        };
        const probe probes[] {
            { 0.05f, 0.5f, luil::dock_placement::left }
            , { 0.95f, 0.5f, luil::dock_placement::right }
            , { 0.5f, 0.05f, luil::dock_placement::top }
            , { 0.5f, 0.95f, luil::dock_placement::bottom }
            , { 0.5f, 0.5f, luil::dock_placement::center }
            // 경계는 가장 가까운 가장자리에서 25%다. 그 안쪽 바로 앞뒤로 판정이 갈린다.
            , { 0.2f, 0.5f, luil::dock_placement::left }
            , { 0.3f, 0.5f, luil::dock_placement::center }
            , { 0.8f, 0.5f, luil::dock_placement::right }
            , { 0.7f, 0.5f, luil::dock_placement::center }
            , { 0.5f, 0.2f, luil::dock_placement::top }
            , { 0.5f, 0.3f, luil::dock_placement::center }
            , { 0.5f, 0.8f, luil::dock_placement::bottom }
            , { 0.5f, 0.7f, luil::dock_placement::center }
        };
        for (const auto& p : probes)
        {
            const auto commands { messages_of<luil::dock_command>(group->drop()->on_drop(payload, { group->id(), box.x + box.width * p.fx, box.y + box.height * p.fy })) };
            REQUIRE(commands.size() == 1);
            CHECK(commands[0].placement == p.expected);
            CHECK(commands[0].panel == u8"console");
            auto copy { fixture.layout };
            REQUIRE(luil::apply_dock_command(copy, commands[0]));
            REQUIRE(panel_count(copy) == 3);
        }
    }
    SECTION("다른 그룹의 탭 막대로 놓으면 탭 사이에 들어간다")
    {
        const auto payload { console_tab->drag()->make_payload({ console_tab->id(), console_tab->bounds().x + 5.0f, console_tab->bounds().y + 5.0f }) };
        REQUIRE(editor_tab->drop() != nullptr);
        REQUIRE(editor_tab->drop()->accepts(payload));
        const auto commands { messages_of<luil::dock_command>(editor_tab->drop()->on_drop(payload, { editor_tab->id(), editor_tab->bounds().x + 2.0f, editor_tab->bounds().y + 2.0f })) };
        REQUIRE(commands.size() == 1);
        REQUIRE(commands[0].target == left_key);
        REQUIRE(luil::apply_dock_command(fixture.layout, commands[0]));
        REQUIRE(group_of(fixture.layout, u8"console")->panels.size() == 3);
        REQUIRE(fixture.layout.root.children.empty());
    }
    SECTION("받는 곳 없이 놓으면 그 자리에 떠 있는 패널이 된다")
    {
        const auto payload { console_tab->drag()->make_payload({ console_tab->id(), console_tab->bounds().x + 5.0f, console_tab->bounds().y + 5.0f }) };
        REQUIRE(console_tab->drag()->on_unclaimed_drop != nullptr);
        luil::drag_release release {};
        release.x = 300.0f;
        release.y = 200.0f;
        const auto commands { messages_of<luil::dock_command>(console_tab->drag()->on_unclaimed_drop(payload, release)) };
        REQUIRE(commands.size() == 1);
        REQUIRE(commands[0].operation == luil::dock_operation::detach);
        REQUIRE(commands[0].release.has_value());
        REQUIRE(luil::apply_dock_command(fixture.layout, commands[0]));
        REQUIRE(fixture.layout.floating.size() == 1);
        // 띄운 자리는 놓은 자리에서 잡은 지점만큼 뺀 dock 좌표다.
        CHECK(fixture.layout.floating[0].bounds.x == Catch::Approx(300.0f - payload.grab_offset_x));
        CHECK(fixture.layout.floating[0].bounds.y == Catch::Approx(200.0f - payload.grab_offset_y));
        // 새 tree에 떠 있는 그룹이 선다.
        auto rebuilt { fixture.build() };
        REQUIRE(find_id(*rebuilt->root(), { luil::ui_element_kind::dock_group, u8"d/" + fixture.layout.floating[0].group.key }) != nullptr);
    }
    SECTION("다른 dock의 탭은 받지 않는다")
    {
        auto payload { console_tab->drag()->make_payload({ console_tab->id(), 0.0f, 0.0f }) };
        payload.container.owner = u8"other/" + right_key;
        const auto* group { find_id(root, { luil::ui_element_kind::dock_group, u8"d/" + left_key }) };
        CHECK_FALSE(group->drop()->accepts(payload));
        CHECK_FALSE(editor_tab->drop()->accepts(payload));
    }
}

TEST_CASE("dock: the split handle resize is a ratio delta of the pane extent at any scale", "[selected][dock]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        dock_fixture fixture {};
        fixture.layout = three_groups();
        auto tree { fixture.build(scale) };
        const auto* handle { find_id(*tree->root(), { luil::ui_element_kind::dock_drop, u8"d/" + fixture.layout.root.key }) };
        REQUIRE(handle != nullptr);
        // 손잡이는 가운데 근처(ratio 0.5)에 선다.
        const auto* left { find_id(*tree->root(), { luil::ui_element_kind::dock_group, u8"d/" + group_of(fixture.layout, u8"editor")->key }) };
        REQUIRE(left != nullptr);
        CHECK(left->bounds().width == Catch::Approx((1000.0f - 6.0f) * scale * 0.5f).margin(1.0f));
        CHECK(handle->bounds().width == Catch::Approx(6.0f * scale));
    }
}

namespace {
    luil::ui_element_id divider_id(const std::u8string& key)
    {
        return { luil::ui_element_kind::dock_drop, u8"d/" + key };
    }

    // 게시한 tree의 분할 손잡이가 보조 기술에 알리는 범위다.
    luil::access_range divider_range(const dock_fixture& fixture, const std::u8string& key)
    {
        const auto* handle { fixture.tree->find(divider_id(key)) };
        REQUIRE(handle != nullptr);
        const auto range { handle->accessibility().range };
        REQUIRE(range.has_value());
        return *range;
    }

    // 지금 tree의 손잡이에 값을 정하고 나온 명령을 돌려준다.
    std::vector<luil::dock_command> set_divider(const dock_fixture& fixture, const std::u8string& key, const float value)
    {
        const auto* handle { fixture.tree->find(divider_id(key)) };
        REQUIRE(handle != nullptr);
        const auto actions { luil::plan_access_request(*handle, { .command = luil::access_command::set_value, .value = value }) };
        REQUIRE(actions.has_value());
        return messages_of<luil::dock_command>(*actions);
    }
}

TEST_CASE("dock: assistive tech reads a split handle as the length of the first pane and sets it", "[selected][dock][accessibility]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        INFO("scale " << scale);
        dock_fixture fixture {};
        fixture.layout = three_groups();
        const auto key { fixture.layout.root.key };
        const luil::ui_element_id left { luil::ui_element_kind::dock_group, u8"d/" + group_of(fixture.layout, u8"editor")->key };
        fixture.build(scale);

        // 손잡이 6을 뺀 994를 반씩 나눈다. 끝은 칸의 하한 80이다. 모두 논리 픽셀이다.
        const auto range { divider_range(fixture, key) };
        CHECK(range.value == Catch::Approx(497.0f));
        CHECK(range.minimum == Catch::Approx(80.0f));
        CHECK(range.maximum == Catch::Approx(914.0f));

        const auto commands { set_divider(fixture, key, 300.0f) };
        REQUIRE(commands.size() == 1);
        CHECK(commands[0].operation == luil::dock_operation::resize_to);
        CHECK(commands[0].target == key);
        // 같은 tree에서 거듭 정하면 마지막 값이 남는다.
        const auto later { set_divider(fixture, key, 700.0f) };
        REQUIRE(later.size() == 1);
        REQUIRE(luil::apply_dock_command(fixture.layout, commands[0]));
        REQUIRE(luil::apply_dock_command(fixture.layout, later[0]));
        REQUIRE(luil::apply_dock_command(fixture.layout, later[0]));
        fixture.build(scale);
        CHECK(divider_range(fixture, key).value == Catch::Approx(700.0f));
        CHECK(fixture.tree->find(left)->bounds().width == Catch::Approx(700.0f * scale));
        // 이미 그 길이면 할 일이 없다. 플랫폼 다리가 읽기 전용인지 이렇게 묻는다.
        CHECK(set_divider(fixture, key, divider_range(fixture, key).value).empty());
    }
}

TEST_CASE("dock: a split handle set to either end reads that end back at any size", "[selected][dock][accessibility]")
{
    struct size_case
    {
        float width;
        float minimum;
        float maximum;
    };
    const size_case cases[] {
        { 1000.0f, 80.0f, 914.0f }
        // 넓으면 비율의 끝(0.05, 0.95)이 칸의 하한보다 먼저 막는다.
        , { 4006.0f, 200.0f, 3800.0f }
        // 두 칸이 하한을 지킬 수 없게 좁으면 반씩이고 움직일 자리가 없다.
        , { 126.0f, 60.0f, 60.0f }
    };
    for (const float scale : { 1.0f, 1.5f, 2.0f })
        for (const auto& expected : cases)
        {
            INFO("scale " << scale << " width " << expected.width);
            dock_fixture fixture {};
            fixture.extent.width = expected.width;
            fixture.layout = three_groups();
            const auto key { fixture.layout.root.key };
            fixture.build(scale);
            const auto range { divider_range(fixture, key) };
            CHECK(range.minimum == Catch::Approx(expected.minimum));
            CHECK(range.maximum == Catch::Approx(expected.maximum));
            for (const float end : { range.minimum, range.maximum })
            {
                for (const auto& command : set_divider(fixture, key, end))
                    REQUIRE(luil::apply_dock_command(fixture.layout, command));
                fixture.build(scale);
                CHECK(divider_range(fixture, key).value == Catch::Approx(end));
                // 값이 끝에 서도 알리는 범위는 그대로다.
                CHECK(divider_range(fixture, key).minimum == range.minimum);
                CHECK(divider_range(fixture, key).maximum == range.maximum);
            }
        }
}

TEST_CASE("dock: a split handle reports its range on either axis, inside a floating group, and read-only without a change factory", "[selected][dock][accessibility]")
{
    dock_fixture fixture {};
    fixture.layout.root = { .key = u8"root", .panels = { u8"editor", u8"inspector", u8"console" }, .selected = u8"editor" };
    REQUIRE(luil::apply_dock_command(fixture.layout, { .panel = u8"console", .target = u8"root", .placement = luil::dock_placement::bottom }));
    REQUIRE(luil::apply_dock_command(fixture.layout, { .operation = luil::dock_operation::detach, .panel = u8"inspector", .bounds = { 100.0f, 100.0f, 406.0f, 300.0f } }));
    const auto floating { fixture.layout.floating[0].group.key };
    fixture.layout.floating[0].group.panels.push_back(u8"notes");
    REQUIRE(luil::apply_dock_command(fixture.layout, { .panel = u8"notes", .target = floating, .placement = luil::dock_placement::right }));
    const auto inner { fixture.layout.floating[0].group.key };
    const auto outer { fixture.layout.root.key };
    fixture.build();

    // 위아래로 나눈 분할은 높이(600 - 6)를 읽는다.
    CHECK(divider_range(fixture, outer).value == Catch::Approx(297.0f));
    CHECK(divider_range(fixture, outer).maximum == Catch::Approx(514.0f));
    CHECK(divider_range(fixture, inner).value == Catch::Approx(200.0f));

    // 떠 있는 묶음 안의 분할은 비율만 바뀌고 묶음의 크기는 그대로다.
    const auto commands { set_divider(fixture, inner, 120.0f) };
    REQUIRE(commands.size() == 1);
    REQUIRE(luil::apply_dock_command(fixture.layout, commands[0]));
    CHECK(fixture.layout.floating[0].group.ratio == Catch::Approx(0.3f));
    CHECK(fixture.layout.floating[0].bounds.width == 406.0f);
    CHECK(fixture.layout.root.ratio == Catch::Approx(0.5f));

    luil::dock_config fixed {};
    fixed.owner = u8"d";
    fixed.layout = fixture.layout;
    fixture.tree = std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::dock_element>(fixed), { 0.0f, 0.0f, 1000.0f, 600.0f }, 1.0f));
    const float value { divider_range(fixture, outer).value };
    CHECK(value == Catch::Approx(297.0f));
    CHECK_FALSE(luil::plan_access_request(*fixture.tree->find(divider_id(outer)), { .command = luil::access_command::set_value, .value = value }).has_value());

    // 나눌 길이가 없는 dock은 값을 알리지 않는다.
    fixture.tree = std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::dock_element>(fixed), { 0.0f, 0.0f, 1000.0f, 0.0f }, 1.0f));
    CHECK_FALSE(fixture.tree->find(divider_id(outer))->accessibility().range.has_value());
}

TEST_CASE("dock: a real mouse drag through the interaction controller docks a tab to an edge", "[selected][dock][interaction]")
{
    dock_fixture fixture {};
    fixture.layout = three_groups();
    auto tree { fixture.build() };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    const auto* console_tab { find_id(*tree->root(), { luil::ui_element_kind::tab, u8"console" }) };
    const auto* left { find_id(*tree->root(), { luil::ui_element_kind::dock_group, u8"d/" + group_of(fixture.layout, u8"editor")->key }) };
    REQUIRE(console_tab != nullptr);
    REQUIRE(left != nullptr);
    const auto start_x { console_tab->bounds().x + 10.0f };
    const auto start_y { console_tab->bounds().y + 10.0f };
    const auto now { std::chrono::steady_clock::now() };
    std::vector<luil::input_action> all {};
    const auto take = [&](std::vector<luil::input_action> actions) { all.insert(all.end(), actions.begin(), actions.end()); };
    take(controller.process(luil::pointer_moved_event { start_x, start_y, now }));
    take(controller.process(luil::pointer_pressed_event { start_x, start_y, luil::pointer_button::left, now }));
    // 왼쪽 그룹 본문의 아래 가장자리로 끈다.
    const auto box { left->bounds() };
    const float end_x { box.x + box.width * 0.5f };
    const float end_y { box.y + box.height * 0.95f };
    for (int step { 1 }; step <= 20; ++step)
    {
        const float t { static_cast<float>(step) / 20.0f };
        take(controller.process(luil::pointer_moved_event { start_x + (end_x - start_x) * t, start_y + (end_y - start_y) * t, now + std::chrono::milliseconds { step * 16 } }));
    }
    REQUIRE(controller.snapshot().drag.has_value());
    CHECK(controller.snapshot().drag->hovered_drop_target == left->id());
    take(controller.process(luil::pointer_released_event { end_x, end_y, luil::pointer_button::left, now + 400ms }));
    const auto commands { messages_of<luil::dock_command>(all) };
    REQUIRE(commands.empty() == false);
    const auto& last { commands.back() };
    CHECK(last.placement == luil::dock_placement::bottom);
    REQUIRE(luil::apply_dock_command(fixture.layout, last));
    REQUIRE(panel_count(fixture.layout) == 3);
    REQUIRE(luil::valid_dock_layout(fixture.layout));
}

TEST_CASE("dock: content is built only for selected panels and names are exposed to assistive tech", "[selected][dock][accessibility]")
{
    dock_fixture fixture {};
    fixture.layout = three_groups();
    auto tree { fixture.build() };
    const auto& root { *tree->root() };
    CHECK(find_id(root, { luil::application_element_kind(900), u8"editor" }) != nullptr);
    CHECK(find_id(root, { luil::application_element_kind(900), u8"inspector" }) == nullptr);
    CHECK(find_id(root, { luil::application_element_kind(900), u8"console" }) != nullptr);
    // 탭 막대(묶음)와 분할 손잡이의 접근 이름. 비면 화면 읽기가 "탭", "엄지"로만 읽는다.
    std::vector<const luil::ui_element*> all {};
    collect(root, all);
    for (const auto* element : all)
    {
        const auto info { element->accessibility() };
        if (element->id().kind == luil::ui_element_kind::tab_bar || element->id().kind == luil::ui_element_kind::dock_drop)
        {
            INFO("kind " << static_cast<int>(element->id().kind) << " owner " << s8(element->id().owner));
            CHECK(info.name.empty() == false);
        }
    }
}

TEST_CASE("dock: the drop preview stroke and inset follow the scale", "[selected][dock][raster]")
{
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
    for (const int scale : { 1, 2, 3 })
    {
        dock_fixture fixture {};
        fixture.layout = three_groups();
        const float factor { static_cast<float>(scale) };
        auto tree { fixture.build(factor) };
        const auto* group { find_id(*tree->root(), { luil::ui_element_kind::dock_group, u8"d/" + group_of(fixture.layout, u8"editor")->key }) };
        REQUIRE(group != nullptr);
        const auto box { group->bounds() };

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(1000 * scale, 600 * scale);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context draw { .canvas = canvas, .palette = palette, .scale = factor };
        luil::interaction_snapshot interaction {};
        // 가운데에 겨눈 끌기라 미리 보기는 묶음 전체다.
        interaction.drag = luil::drag_visual { .x = box.x + box.width / 2.0f, .y = box.y + box.height / 2.0f, .hovered_drop_target = group->id() };
        group->draw(draw, interaction);

        // 왼쪽 선을 가로지르며 강조색으로 꽉 찬 픽셀을 센다. 배율 1의 선은 [0.5, 3.5]라 꽉 찬 것이 둘이고,
        // 배율 s의 선은 [0.5s, 3.5s]다.
        const int row { static_cast<int>(box.y + box.height / 2.0f) };
        std::vector<int> filled {};
        for (int offset { 0 }; offset < 12 * scale; ++offset)
            if ((bitmap.getColor(static_cast<int>(box.x) + offset, row) & 0x00ffffffU) == (palette.accent & 0x00ffffffU))
                filled.push_back(offset);
        INFO("scale " << scale);
        const int first { (scale + 1) / 2 };
        const int last { 7 * scale / 2 };
        REQUIRE(filled.size() == static_cast<std::size_t>(last - first));
        CHECK(filled.front() == first);
        CHECK(filled.back() == last - 1);
    }
}

namespace {
    // 속성 패널을 (100, 100)에 200×150으로 띄운 배치다.
    luil::dock_layout floating_layout()
    {
        auto layout { three_groups() };
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::detach, .panel = u8"inspector", .bounds = { 100.0f, 100.0f, 200.0f, 150.0f } }));
        return layout;
    }

    constexpr auto kind_header { luil::application_element_kind(903) };

    luil::ui_element_id header_id(const std::u8string& key)
    {
        return { kind_header, key };
    }

    luil::ui_element_id floating_id(const std::u8string& key)
    {
        return { luil::ui_element_kind::dock, u8"d/" + key + u8"/floating" };
    }

    // 머리 전체가 옮기기 손잡이다.
    std::unique_ptr<luil::ui_element> move_header(const luil::dock_floating_context& context)
    {
        return std::make_unique<drag_strip>(header_id(context.group.key), context.move);
    }

    // 머리 전체가 오른쪽 위 크기 손잡이다.
    std::unique_ptr<luil::ui_element> resize_header(const luil::dock_floating_context& context)
    {
        return std::make_unique<drag_strip>(header_id(context.group.key), [resize = context.resize](const float dx, const float dy) {
            return resize({ 0.0f, dy, dx, -dy });
        });
    }

    // 누른 채 끄는 손을 흉내 낸다. 메시지마다 배치에 적용하고 tree를 새로 지어 넘긴다.
    struct drag_session
    {
        dock_fixture& fixture;
        float scale { 1.0f };
        luil::interaction_controller controller {};
        std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
        float x { 0.0f };
        float y { 0.0f };

        void apply(const std::vector<luil::input_action>& actions)
        {
            const auto commands { messages_of<luil::dock_command>(actions) };
            for (const auto& command : commands)
                REQUIRE(luil::apply_dock_command(fixture.layout, command));
            if (commands.empty() == false)
                controller.set_tree(fixture.build(scale));
        }

        void press(const luil::ui_element_id& id)
        {
            controller.set_tree(fixture.build(scale));
            const auto* element { fixture.tree->find(id) };
            REQUIRE(element != nullptr);
            x = element->bounds().x + element->bounds().width / 2.0f;
            y = element->bounds().y + element->bounds().height / 2.0f;
            apply(controller.process(luil::pointer_moved_event { x, y, now }));
            apply(controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, now }));
        }

        // 인자는 논리 픽셀이다.
        void move(const float dx, const float dy)
        {
            x += dx * scale;
            y += dy * scale;
            now += 16ms;
            apply(controller.process(luil::pointer_moved_event { x, y, now }));
        }

        void release()
        {
            now += 400ms;
            apply(controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, now }));
        }
    };

    // 저장한 자리가 보이는 자리와 같은가다. dock은 원점에 선다.
    void check_shown_as_stored(const dock_fixture& fixture, const float scale)
    {
        const auto& item { fixture.layout.floating.back() };
        const auto* shown { fixture.tree->find(floating_id(item.group.key)) };
        REQUIRE(shown != nullptr);
        CHECK(shown->bounds().x == Catch::Approx(item.bounds.x * scale).margin(0.01));
        CHECK(shown->bounds().y == Catch::Approx(item.bounds.y * scale).margin(0.01));
        CHECK(shown->bounds().width == Catch::Approx(item.bounds.width * scale).margin(0.01));
        CHECK(shown->bounds().height == Catch::Approx(item.bounds.height * scale).margin(0.01));
    }

    void check_box(const luil::rect_f& box, const float x, const float y, const float width, const float height)
    {
        CHECK(box.x == Catch::Approx(x));
        CHECK(box.y == Catch::Approx(y));
        CHECK(box.width == Catch::Approx(width));
        CHECK(box.height == Catch::Approx(height));
    }
}

TEST_CASE("dock: resizing a floating panel moves the dragged edges and stops at the minimum", "[selected][dock]")
{
    auto layout { floating_layout() };
    const auto key { layout.floating[0].group.key };
    const auto resize = [&](const luil::rect_f& change, const luil::size_f area = {}, const float minimum = 0.0f) {
        return luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize_floating, .target = key, .bounds = change, .area = area, .minimum = minimum });
    };

    SECTION("오른쪽·아래 가장자리")
    {
        REQUIRE(resize({ 0.0f, 0.0f, 50.0f, 30.0f }));
        check_box(layout.floating[0].bounds, 100.0f, 100.0f, 250.0f, 180.0f);
    }
    SECTION("왼쪽·위 가장자리")
    {
        REQUIRE(resize({ -5.0f, -7.0f, 5.0f, 7.0f }));
        check_box(layout.floating[0].bounds, 95.0f, 93.0f, 205.0f, 157.0f);
    }
    SECTION("하한에 닿으면 끄는 쪽이 멈춘다")
    {
        REQUIRE(resize({ 0.0f, 0.0f, -1000.0f, -1000.0f }));
        check_box(layout.floating[0].bounds, 100.0f, 100.0f, luil::dock_floating_minimum, luil::dock_floating_minimum);
        REQUIRE(resize({ 1000.0f, 1000.0f, -1000.0f, -1000.0f }));
        // 반대쪽 가장자리(180, 180)는 제자리다.
        check_box(layout.floating[0].bounds, 100.0f, 100.0f, 80.0f, 80.0f);
        REQUIRE(resize({ 0.0f, 0.0f, 100.0f, 100.0f }));
        REQUIRE(resize({ 1000.0f, 0.0f, -1000.0f, 0.0f }, {}, 40.0f));
        check_box(layout.floating[0].bounds, 240.0f, 100.0f, 40.0f, 180.0f);
    }
    SECTION("dock의 크기를 받으면 그 안에 머문다")
    {
        const luil::size_f area { 1000.0f, 600.0f };
        REQUIRE(resize({ 0.0f, 0.0f, 5000.0f, 5000.0f }, area));
        check_box(layout.floating[0].bounds, 100.0f, 100.0f, 900.0f, 500.0f);
        REQUIRE(resize({ -5000.0f, -5000.0f, 5000.0f, 5000.0f }, area));
        check_box(layout.floating[0].bounds, 0.0f, 0.0f, 1000.0f, 600.0f);
        // 넘긴 만큼이 남지 않아 곧바로 줄어든다.
        REQUIRE(resize({ 0.0f, 0.0f, -10.0f, -10.0f }, area));
        check_box(layout.floating[0].bounds, 0.0f, 0.0f, 990.0f, 590.0f);
    }
    SECTION("dock 밖에 저장한 자리는 보이는 자리에서 셈한다")
    {
        layout.floating[0].bounds = { 5000.0f, 100.0f, 2000.0f, 150.0f };
        REQUIRE(resize({ 0.0f, 0.0f, -10.0f, 0.0f }, { 1000.0f, 600.0f }));
        check_box(layout.floating[0].bounds, 0.0f, 100.0f, 990.0f, 150.0f);
    }
    SECTION("dock이 하한보다 좁으면 dock에 맞춘다")
    {
        REQUIRE(resize({ 0.0f, 0.0f, -10.0f, -10.0f }, { 50.0f, 60.0f }));
        check_box(layout.floating[0].bounds, 0.0f, 0.0f, 50.0f, 60.0f);
    }
    SECTION("앞으로 올라온다")
    {
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::detach, .panel = u8"console" }));
        REQUIRE(layout.floating.back().group.key != key);
        REQUIRE(resize({ 0.0f, 0.0f, 1.0f, 1.0f }));
        CHECK(layout.floating.back().group.key == key);
    }
    SECTION("안을 다시 나눈 떠 있는 묶음은 크기와 비율이 같은 key를 가리킨다")
    {
        REQUIRE(luil::apply_dock_command(layout, { .panel = u8"console", .target = key, .placement = luil::dock_placement::right }));
        const auto split { layout.floating[0].group.key };
        REQUIRE(layout.floating[0].group.children.size() == 2);
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize_floating, .target = split, .bounds = { 0.0f, 0.0f, 20.0f, 0.0f } }));
        CHECK(layout.floating[0].bounds.width == Catch::Approx(220.0f));
        CHECK(layout.floating[0].group.ratio == Catch::Approx(0.5f));
        REQUIRE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize, .target = split, .delta = 0.1f }));
        CHECK(layout.floating[0].bounds.width == Catch::Approx(220.0f));
        CHECK(layout.floating[0].group.ratio == Catch::Approx(0.6f));
    }
    SECTION("잘못된 명령은 거절하고 원본을 지킨다")
    {
        const auto before { layout.floating[0].bounds };
        constexpr float nan { std::numeric_limits<float>::quiet_NaN() };
        constexpr float infinity { std::numeric_limits<float>::infinity() };
        CHECK_FALSE(resize({ nan, 0.0f, 0.0f, 0.0f }));
        CHECK_FALSE(resize({ 0.0f, 0.0f, infinity, 0.0f }));
        CHECK_FALSE(resize({ 0.0f, 0.0f, 0.0f, nan }));
        CHECK_FALSE(resize({ 0.0f, 0.0f, 1.0f, 0.0f }, { infinity, 600.0f }));
        CHECK_FALSE(resize({ 0.0f, 0.0f, 1.0f, 0.0f }, {}, nan));
        CHECK_FALSE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize_floating, .target = u8"root", .bounds = { 0.0f, 0.0f, 1.0f, 1.0f } }));
        CHECK_FALSE(luil::apply_dock_command(layout, { .operation = luil::dock_operation::resize_floating, .target = u8"missing", .bounds = { 0.0f, 0.0f, 1.0f, 1.0f } }));
        CHECK(layout.floating[0].bounds == before);
    }
}

TEST_CASE("dock: reposition stays inside the dock area only when the command carries it", "[selected][dock]")
{
    auto layout { floating_layout() };
    const auto key { layout.floating[0].group.key };
    const auto move = [&](const float dx, const float dy, const luil::size_f area) {
        return luil::apply_dock_command(layout, { .operation = luil::dock_operation::reposition, .target = key, .bounds = { dx, dy }, .area = area });
    };
    const luil::size_f area { 1000.0f, 600.0f };

    REQUIRE(move(-500.0f, -500.0f, area));
    check_box(layout.floating[0].bounds, 0.0f, 0.0f, 200.0f, 150.0f);
    REQUIRE(move(30.0f, 40.0f, area));
    check_box(layout.floating[0].bounds, 30.0f, 40.0f, 200.0f, 150.0f);
    REQUIRE(move(5000.0f, 5000.0f, area));
    check_box(layout.floating[0].bounds, 800.0f, 450.0f, 200.0f, 150.0f);
    // dock보다 큰 묶음은 처음에 서고, 저장한 크기는 옮기기가 줄이지 않는다.
    REQUIRE(move(10.0f, 10.0f, { 100.0f, 100.0f }));
    check_box(layout.floating[0].bounds, 0.0f, 0.0f, 200.0f, 150.0f);
    // dock의 크기가 없는 명령은 더하기만 한다.
    REQUIRE(move(-500.0f, -500.0f, {}));
    check_box(layout.floating[0].bounds, -500.0f, -500.0f, 200.0f, 150.0f);
}

TEST_CASE("dock: the floating header slot sits above each floating group and only when a factory is set", "[selected][dock]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        dock_fixture fixture {};
        fixture.layout = floating_layout();
        const auto key { fixture.layout.floating[0].group.key };
        const luil::ui_element_id group { luil::ui_element_kind::dock_group, u8"d/" + key };
        INFO("scale " << scale);

        auto tree { fixture.build(scale) };
        CHECK(tree->find(floating_id(key)) == nullptr);
        REQUIRE(tree->find(group) != nullptr);
        check_box(tree->find(group)->bounds(), 100.0f * scale, 100.0f * scale, 200.0f * scale, 150.0f * scale);

        std::vector<std::u8string> asked {};
        fixture.floating_header = [&asked](const luil::dock_floating_context& context) {
            asked.push_back(context.group.key);
            CHECK(context.group.selected == u8"inspector");
            CHECK(context.move != nullptr);
            CHECK(context.resize != nullptr);
            return move_header(context);
        };
        for (const float height : { 0.0f, 40.0f })
        {
            fixture.floating_header_height = height;
            tree = fixture.build(scale);
            const float header { height > 0.0f ? height : luil::default_control_sizes().header_height };
            REQUIRE(tree->find(header_id(key)) != nullptr);
            REQUIRE(tree->find(floating_id(key)) != nullptr);
            check_box(tree->find(floating_id(key))->bounds(), 100.0f * scale, 100.0f * scale, 200.0f * scale, 150.0f * scale);
            check_box(tree->find(header_id(key))->bounds(), 100.0f * scale, 100.0f * scale, 200.0f * scale, header * scale);
            check_box(tree->find(group)->bounds(), 100.0f * scale, (100.0f + header) * scale, 200.0f * scale, (150.0f - header) * scale);
        }
        // 떠 있는 묶음마다 한 번이고 dock 안의 분할에는 묻지 않는다.
        CHECK(asked == std::vector<std::u8string> { key, key });

        fixture.floating_header = [](const luil::dock_floating_context&) { return std::unique_ptr<luil::ui_element> {}; };
        tree = fixture.build(scale);
        CHECK(tree->find(floating_id(key)) == nullptr);
        check_box(tree->find(group)->bounds(), 100.0f * scale, 100.0f * scale, 200.0f * scale, 150.0f * scale);
    }
}

TEST_CASE("dock: dragging a floating header moves and resizes the panel without drifting past the dock", "[selected][dock][interaction]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        INFO("scale " << scale);
        dock_fixture fixture {};
        fixture.layout = floating_layout();
        const auto key { fixture.layout.floating[0].group.key };

        fixture.floating_header = move_header;
        drag_session session { .fixture = fixture, .scale = scale };
        session.press(header_id(key));
        session.move(30.0f, 40.0f);
        check_box(fixture.layout.floating[0].bounds, 130.0f, 140.0f, 200.0f, 150.0f);
        check_shown_as_stored(fixture, scale);
        // dock 밖으로 넘겨도 저장한 자리는 가장자리에 머문다.
        session.move(-600.0f, -600.0f);
        check_box(fixture.layout.floating[0].bounds, 0.0f, 0.0f, 200.0f, 150.0f);
        check_shown_as_stored(fixture, scale);
        session.release();
        session.press(header_id(key));
        session.move(25.0f, 15.0f);
        session.release();
        check_box(fixture.layout.floating[0].bounds, 25.0f, 15.0f, 200.0f, 150.0f);
        check_shown_as_stored(fixture, scale);

        fixture.floating_header = resize_header;
        session.press(header_id(key));
        session.move(50.0f, 0.0f);
        check_box(fixture.layout.floating[0].bounds, 25.0f, 15.0f, 250.0f, 150.0f);
        check_shown_as_stored(fixture, scale);
        session.move(2000.0f, -500.0f);
        check_box(fixture.layout.floating[0].bounds, 25.0f, 0.0f, 975.0f, 165.0f);
        check_shown_as_stored(fixture, scale);
        session.move(-75.0f, 20.0f);
        check_box(fixture.layout.floating[0].bounds, 25.0f, 20.0f, 900.0f, 145.0f);
        check_shown_as_stored(fixture, scale);
        session.release();
    }
}

TEST_CASE("dock: moves that arrive before the next tree still add up", "[selected][dock][interaction]")
{
    dock_fixture fixture {};
    fixture.layout = floating_layout();
    const auto key { fixture.layout.floating[0].group.key };
    fixture.floating_header = move_header;
    auto tree { fixture.build() };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    const auto box { tree->find(header_id(key))->bounds() };
    const float x { box.x + box.width / 2.0f };
    const float y { box.y + box.height / 2.0f };
    const auto now { std::chrono::steady_clock::now() };
    static_cast<void>(controller.process(luil::pointer_moved_event { x, y, now }));
    static_cast<void>(controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, now }));
    std::vector<luil::dock_command> commands {};
    for (int step { 1 }; step <= 5; ++step)
    {
        const auto made { messages_of<luil::dock_command>(controller.process(luil::pointer_moved_event { x + 10.0f * static_cast<float>(step), y, now + step * 16ms })) };
        commands.insert(commands.end(), made.begin(), made.end());
    }
    REQUIRE(commands.size() == 5);
    for (const auto& command : commands)
        REQUIRE(luil::apply_dock_command(fixture.layout, command));
    check_box(fixture.layout.floating[0].bounds, 150.0f, 100.0f, 200.0f, 150.0f);
}

TEST_CASE("dock: the floating header keeps presses and drops from the groups underneath", "[selected][dock][interaction]")
{
    dock_fixture fixture {};
    fixture.layout = floating_layout();
    const auto key { fixture.layout.floating[0].group.key };
    fixture.floating_header = [](const luil::dock_floating_context& context) {
        return std::make_unique<luil::label_element>(header_id(context.group.key), luil::label_config { .text = u8"title" });
    };
    auto tree { fixture.build() };
    const auto header { tree->find(header_id(key))->bounds() };
    const float x { header.x + header.width / 2.0f };
    const float y { header.y + header.height / 2.0f };
    const auto* hit { tree->hit_test(x, y) };
    REQUIRE(hit != nullptr);
    CHECK(hit->id() == floating_id(key));

    // 머리 위에 놓은 탭은 아래 묶음에 붙지도, 새로 뜨지도 않는다.
    const auto* console_tab { find_id(*tree->root(), { luil::ui_element_kind::tab, u8"console" }) };
    REQUIRE(console_tab != nullptr);
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    const float start_x { console_tab->bounds().x + 10.0f };
    const float start_y { console_tab->bounds().y + 10.0f };
    const auto now { std::chrono::steady_clock::now() };
    std::vector<luil::input_action> all {};
    const auto take = [&](std::vector<luil::input_action> actions) { all.insert(all.end(), actions.begin(), actions.end()); };
    take(controller.process(luil::pointer_moved_event { start_x, start_y, now }));
    take(controller.process(luil::pointer_pressed_event { start_x, start_y, luil::pointer_button::left, now }));
    take(controller.process(luil::pointer_moved_event { x, y, now + 16ms }));
    REQUIRE(controller.snapshot().drag.has_value());
    CHECK(controller.snapshot().drag->hovered_drop_target == luil::ui_element_id {});
    take(controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, now + 400ms }));
    CHECK(messages_of<luil::dock_command>(all).empty());
}

TEST_CASE("dock: a detached tab lands where it was dropped even with a floating header", "[selected][dock]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        dock_fixture fixture {};
        fixture.layout = three_groups();
        fixture.floating_header = move_header;
        auto tree { fixture.build(scale) };
        const auto* console_tab { find_id(*tree->root(), { luil::ui_element_kind::tab, u8"console" }) };
        REQUIRE(console_tab != nullptr);
        const auto payload { console_tab->drag()->make_payload({ console_tab->id(), console_tab->bounds().x + 5.0f, console_tab->bounds().y + 5.0f }) };
        luil::drag_release release {};
        release.x = 300.0f * scale;
        release.y = 200.0f * scale;
        const auto commands { messages_of<luil::dock_command>(console_tab->drag()->on_unclaimed_drop(payload, release)) };
        REQUIRE(commands.size() == 1);
        REQUIRE(luil::apply_dock_command(fixture.layout, commands[0]));
        tree = fixture.build(scale);
        const auto* moved { find_id(*tree->root(), { luil::ui_element_kind::tab, u8"console" }) };
        REQUIRE(moved != nullptr);
        INFO("scale " << scale);
        CHECK(moved->bounds().x == Catch::Approx(release.x - payload.grab_offset_x));
        CHECK(moved->bounds().y == Catch::Approx(release.y - payload.grab_offset_y));
    }
}

TEST_CASE("dock: a tab detached from a small dock stores the size that is shown", "[selected][dock]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        dock_fixture fixture {};
        fixture.layout = three_groups();
        fixture.extent = { 300.0f, 200.0f };
        const auto tree { fixture.build(scale) };
        const auto* console_tab { find_id(*tree->root(), { luil::ui_element_kind::tab, u8"console" }) };
        REQUIRE(console_tab != nullptr);
        const auto payload { console_tab->drag()->make_payload({ console_tab->id(), console_tab->bounds().x + 5.0f, console_tab->bounds().y + 5.0f }) };
        luil::drag_release release {};
        release.x = 30.0f * scale;
        release.y = 20.0f * scale;
        const auto commands { messages_of<luil::dock_command>(console_tab->drag()->on_unclaimed_drop(payload, release)) };
        REQUIRE(commands.size() == 1);
        INFO("scale " << scale);
        CHECK(commands[0].bounds.width == Catch::Approx(300.0f));
        CHECK(commands[0].bounds.height == Catch::Approx(200.0f));
        // 놓은 자리는 그대로 싣는다.
        CHECK(commands[0].bounds.x == Catch::Approx(30.0f - payload.grab_offset_x / scale));
        CHECK(commands[0].bounds.y == Catch::Approx(20.0f - payload.grab_offset_y / scale));
    }
}

TEST_CASE("pager: commands clamp, step from the settled page, and settle by projected velocity", "[selected][pager]")
{
    CHECK(luil::apply_pager_command(0.0f, 3, { .delta = 0.25f }) == Catch::Approx(0.25f));
    CHECK(luil::apply_pager_command(0.0f, 3, { .delta = -1.0f }) == 0.0f);
    CHECK(luil::apply_pager_command(1.75f, 3, { .delta = 5.0f }) == 2.0f);
    CHECK(luil::apply_pager_command(1.4f, 3, { .operation = luil::pager_operation::step, .delta = 1.0f }) == 2.0f);
    CHECK(luil::apply_pager_command(0.6f, 3, { .operation = luil::pager_operation::step, .delta = -1.0f }) == 0.0f);
    CHECK(luil::apply_pager_command(0.0f, 3, { .operation = luil::pager_operation::select, .page = 9 }) == 2.0f);
    CHECK(luil::apply_pager_command(0.0f, 0, { .delta = 3.0f }) == 0.0f);
    CHECK(luil::apply_pager_command(std::numeric_limits<float>::quiet_NaN(), 3, { .delta = 1.0f }) == 1.0f);
    // 느린 놓기: 가까운 쪽
    CHECK(luil::apply_pager_command(0.4f, 3, { .operation = luil::pager_operation::settle }) == 0.0f);
    CHECK(luil::apply_pager_command(0.6f, 3, { .operation = luil::pager_operation::settle }) == 1.0f);
    // 빠른 튕김: 0.2만 넘겨도 다음 장 (0.18초 투영)
    CHECK(luil::apply_pager_command(0.2f, 3, { .operation = luil::pager_operation::settle, .velocity = 3.0f }) == 1.0f);
    // 아주 빠른 튕김도 한 장까지만
    CHECK(luil::apply_pager_command(0.1f, 3, { .operation = luil::pager_operation::settle, .velocity = 100.0f }) == 1.0f);
    CHECK(luil::apply_pager_command(1.0f, 3, { .operation = luil::pager_operation::settle, .velocity = -100.0f }) == 0.0f);
    // 뗄 때의 마지막 이동도 반영한다
    CHECK(luil::apply_pager_command(0.3f, 3, { .operation = luil::pager_operation::settle, .delta = 0.3f }) == 1.0f);
}

namespace {
    struct pager_state
    {
        float offset { 0.0f };
        std::shared_ptr<luil::ui_tree> build(const float scale = 1.0f)
        {
            luil::pager_config config {};
            config.offset = offset;
            config.name = u8"pages";
            config.change = [](luil::pager_command command) { return luil::make_app_action(command); };
            auto pager { std::make_unique<luil::pager_element>(luil::ui_element_id { luil::ui_element_kind::pager, u8"p" }, std::move(config)) };
            for (int i { 0 }; i < 3; ++i)
                pager->add_page(std::make_unique<luil::label_element>(luil::ui_element_id { luil::application_element_kind(901), u8(std::to_string(i)) }, luil::label_config { .text = u8"page" }));
            return std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::move(pager), { 0.0f, 0.0f, 400.0f * scale, 300.0f * scale }, scale));
        }
        void apply(const std::vector<luil::input_action>& actions)
        {
            for (const auto& command : messages_of<luil::pager_command>(actions))
                offset = luil::apply_pager_command(offset, 3, command);
        }
    };
}

TEST_CASE("pager: pages are laid out side by side and clipped", "[selected][pager]")
{
    pager_state state {};
    state.offset = 1.25f;
    auto tree { state.build() };
    const auto* first { find_id(*tree->root(), { luil::application_element_kind(901), u8"0" }) };
    const auto* second { find_id(*tree->root(), { luil::application_element_kind(901), u8"1" }) };
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->bounds().x == Catch::Approx(-500.0f));
    CHECK(second->bounds().x == Catch::Approx(-100.0f));
    CHECK(tree->root()->accessibility().name == u8"pages");
}

TEST_CASE("pager: only pages in view hold Tab stops and accessible controls", "[selected][pager][interaction][keyboard][accessibility]")
{
    const auto button_id = [](const int page) { return luil::ui_element_id { luil::application_element_kind(902), u8(std::to_string(page)) }; };
    const auto build = [&button_id](const float offset, const int hidden_by_app = -1) {
        luil::pager_config config {};
        config.offset = offset;
        config.change = [](luil::pager_command command) { return luil::make_app_action(command); };
        auto pager { std::make_unique<luil::pager_element>(luil::ui_element_id { luil::ui_element_kind::pager, u8"p" }, std::move(config)) };
        for (int page { 0 }; page < 3; ++page)
        {
            auto button { std::make_unique<luil::text_button_element>(button_id(page), luil::text_button_config { .text = u8"go" }) };
            button->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
            button->set_visible(page != hidden_by_app);
            pager->add_page(std::move(button));
        }
        return std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::move(pager), { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f));
    };
    const luil::ui_element_id pager_id { luil::ui_element_kind::pager, u8"p" };

    auto tree { build(0.0f) };
    CHECK(tree->focus_order() == std::vector<luil::ui_element_id> { pager_id, button_id(0) });
    CHECK(tree->access_children_of(*tree->root()).size() == 1u);
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    for (int press { 0 }; press < 4; ++press)
    {
        static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab }));
        CHECK((controller.snapshot().focused == pager_id || controller.snapshot().focused == button_id(0)));
    }

    CHECK(build(1.0f)->focus_order() == std::vector<luil::ui_element_id> { pager_id, button_id(1) });
    // 걸쳐 보이는 두 쪽은 모두 남는다.
    CHECK(build(0.5f)->focus_order() == std::vector<luil::ui_element_id> { pager_id, button_id(0), button_id(1) });
    // 앱이 숨긴 쪽은 창에 들어와도 되살리지 않는다.
    CHECK(build(1.0f, 1)->focus_order() == std::vector<luil::ui_element_id> { pager_id });

    // 초점을 쥔 컨트롤의 쪽이 넘어가면 초점이 그 숨은 자리에 남지 않는다.
    luil::interaction_controller carried {};
    carried.set_tree(build(0.0f));
    static_cast<void>(carried.process(luil::key_pressed_event { luil::key_code::tab }));
    static_cast<void>(carried.process(luil::key_pressed_event { luil::key_code::tab }));
    REQUIRE(carried.snapshot().focused == button_id(0));
    carried.set_tree(build(1.0f));
    CHECK(carried.snapshot().focused != button_id(0));
}

TEST_CASE("pager: a touch swipe moves with the finger and settles on release", "[selected][pager][interaction][touch]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        pager_state state {};
        auto tree { state.build(scale) };
        luil::interaction_controller controller {};
        controller.set_tree(tree);
        const auto now { std::chrono::steady_clock::now() };
        luil::pointer_pressed_event press { 300.0f * scale, 150.0f * scale, luil::pointer_button::left, now };
        press.device = luil::pointer_device::touch;
        press.pointer_id = 1;
        press.scale = scale;
        state.apply(controller.process(press));
        // 천천히 왼쪽으로 120 논리 픽셀(0.3장) 끈다.
        float last_offset { 0.0f };
        for (int step { 1 }; step <= 12; ++step)
        {
            luil::pointer_moved_event move { (300.0f - 10.0f * static_cast<float>(step)) * scale, 150.0f * scale, now + std::chrono::milliseconds { step * 40 } };
            move.device = luil::pointer_device::touch;
            move.pointer_id = 1;
            move.in_contact = true;
            state.apply(controller.process(move));
            controller.set_tree(tree = state.build(scale));
            CHECK(state.offset >= last_offset);
            last_offset = state.offset;
        }
        INFO("scale " << scale << " offset during drag " << state.offset);
        CHECK(state.offset > 0.15f);
        CHECK(state.offset < 0.35f);
        // 멈춘 뒤 뗀다 → 가까운 0장으로 정착
        luil::pointer_released_event release { 180.0f * scale, 150.0f * scale, luil::pointer_button::left, now + 1200ms };
        release.device = luil::pointer_device::touch;
        release.pointer_id = 1;
        state.apply(controller.process(release));
        CHECK(state.offset == 0.0f);

        // 빠른 튕김 → 다음 장
        state.offset = 0.0f;
        controller.set_tree(tree = state.build(scale));
        const auto t0 { now + 3s };
        press.time = t0;
        state.apply(controller.process(press));
        for (int step { 1 }; step <= 4; ++step)
        {
            luil::pointer_moved_event move { (300.0f - 20.0f * static_cast<float>(step)) * scale, 150.0f * scale, t0 + std::chrono::milliseconds { step * 10 } };
            move.device = luil::pointer_device::touch;
            move.pointer_id = 1;
            move.in_contact = true;
            state.apply(controller.process(move));
            controller.set_tree(tree = state.build(scale));
        }
        release.x = 220.0f * scale;
        release.time = t0 + 45ms;
        state.apply(controller.process(release));
        INFO("fling result " << state.offset);
        CHECK(state.offset == 1.0f);
    }
}

TEST_CASE("pager: keyboard arrows step and Home/End jump while focused", "[selected][pager][interaction][keyboard]")
{
    pager_state state {};
    auto tree { state.build() };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    REQUIRE(tree->root()->tab_stop());
    REQUIRE(tree->root()->key_step() != nullptr);
    const auto step = [&](luil::value_step value) {
        auto result { tree->root()->key_step()->on_step(value) };
        REQUIRE(result.has_value());
        state.apply(*result);
        tree = state.build();
    };
    step(luil::value_step::increase);
    CHECK(state.offset == 1.0f);
    step(luil::value_step::increase);
    step(luil::value_step::increase);
    CHECK(state.offset == 2.0f);
    step(luil::value_step::minimum);
    CHECK(state.offset == 0.0f);
    step(luil::value_step::maximum);
    CHECK(state.offset == 2.0f);
    step(luil::value_step::decrease);
    CHECK(state.offset == 1.0f);
}

TEST_CASE("pager: a mouse wheel notch lands on a page instead of a fraction", "[selected][pager][interaction][wheel]")
{
    // 가운데 쪽에서 굴려 어느 쪽으로 갔는지가 드러나게 한다. 눈금이 덜 찬 휠은 controller가 쌓으므로
    // 경우마다 새 controller를 세운다.
    const auto offset_after = [](const std::vector<float>& deltas, const bool horizontal) {
        pager_state state {};
        state.offset = 1.0f;
        luil::interaction_controller controller {};
        controller.set_tree(state.build());
        auto time { std::chrono::steady_clock::now() };
        for (const float delta : deltas)
        {
            luil::mouse_wheel_event wheel { 200.0f, 150.0f, delta, time };
            wheel.horizontal = horizontal;
            state.apply(controller.process(wheel));
            controller.set_tree(state.build());
            time += 100ms;
        }
        return state.offset;
    };
    // 가로 휠은 오른쪽(양수)이 다음 쪽이다.
    CHECK(offset_after({ 120.0f }, true) == 2.0f);
    CHECK(offset_after({ -120.0f }, true) == 0.0f);
    // 세로 휠(가로 내용 위의 일반 마우스)은 아래(음수)가 다음 쪽이다.
    CHECK(offset_after({ -120.0f }, false) == 2.0f);
    CHECK(offset_after({ 120.0f }, false) == 0.0f);
    // 반 눈금은 쪽 사이에 세우지 않고, 마저 차면 한 쪽을 넘긴다.
    CHECK(offset_after({ -60.0f }, false) == 1.0f);
    CHECK(offset_after({ -60.0f, -60.0f }, false) == 2.0f);
    CHECK(offset_after({ 60.0f }, true) == 1.0f);
    CHECK(offset_after({ 60.0f, 60.0f }, true) == 2.0f);
}

// =====================================================================
// 시·분 선택기
// =====================================================================

TEST_CASE("time_picker: reads 24 and 12 hour values and rejects bad input", "[selected][time]")
{
    using luil::time_of_day;
    CHECK(luil::read_time_picker(u8"0", u8"0") == time_of_day { 0, 0 });
    CHECK(luil::read_time_picker(u8"23", u8"59") == time_of_day { 23, 59 });
    CHECK(luil::read_time_picker(u8"07", u8"05") == time_of_day { 7, 5 });
    CHECK_FALSE(luil::read_time_picker(u8"24", u8"00").has_value());
    CHECK_FALSE(luil::read_time_picker(u8"12", u8"60").has_value());
    CHECK_FALSE(luil::read_time_picker(u8"", u8"10").has_value());
    CHECK_FALSE(luil::read_time_picker(u8"1.5", u8"10").has_value());
    CHECK_FALSE(luil::read_time_picker(u8"-1", u8"10").has_value());
    CHECK_FALSE(luil::read_time_picker(u8"ab", u8"10").has_value());
    CHECK(luil::read_time_picker(u8"12", u8"00", true, false) == time_of_day { 0, 0 });
    CHECK(luil::read_time_picker(u8"12", u8"00", true, true) == time_of_day { 12, 0 });
    CHECK(luil::read_time_picker(u8"1", u8"30", true, true) == time_of_day { 13, 30 });
    CHECK(luil::read_time_picker(u8"11", u8"59", true, false) == time_of_day { 11, 59 });
    CHECK_FALSE(luil::read_time_picker(u8"0", u8"00", true, false).has_value());
    CHECK_FALSE(luil::read_time_picker(u8"13", u8"00", true, true).has_value());
    CHECK(luil::format_time_part(5) == u8"05");
    CHECK(luil::format_time_part(59) == u8"59");
    CHECK(luil::format_time_part(60).empty());
}

namespace {
    std::shared_ptr<luil::ui_tree> time_tree(const bool twelve, const bool enabled = true)
    {
        luil::time_picker_config config {};
        config.owner = u8"t";
        config.hour = { .text = u8"09" };
        config.minute = { .text = u8"30" };
        config.twelve_hour = twelve;
        config.hour_to = [](std::u8string text) { return luil::make_app_action(std::pair<int, std::u8string> { 0, std::move(text) }); };
        config.minute_to = [](std::u8string text) { return luil::make_app_action(std::pair<int, std::u8string> { 1, std::move(text) }); };
        config.toggle_period = luil::make_message_action(std::pair<int, std::u8string> { 2, u8"period" });
        auto picker { std::make_unique<luil::time_picker_element>(std::move(config)) };
        picker->set_enabled(enabled);
        return std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::move(picker), { 0.0f, 0.0f, 300.0f, 28.0f }, 1.0f));
    }
}

TEST_CASE("time_picker: a disabled picker disables every part and offers no Tab stop", "[selected][time]")
{
    for (const bool enabled : { false, true })
    {
        auto tree { time_tree(true, enabled) };
        std::vector<const luil::ui_element*> all {};
        collect(*tree->root(), all);
        // 시·분 칸 둘, 칸 안의 스핀 단추, 오전·오후 단추까지 같이 꺼지고 켜진다.
        for (const auto* element : all)
            CHECK(element->enabled() == enabled);
        CHECK(tree->focus_order().empty() == (enabled == false));
    }
}

TEST_CASE("time_picker: every element id in the picker is unique so both spin pairs reach assistive tech", "[selected][time][accessibility]")
{
    for (const bool twelve : { false, true })
    {
        auto tree { time_tree(twelve) };
        std::vector<const luil::ui_element*> all {};
        collect(*tree->root(), all);
        std::set<std::pair<int, std::u8string>> seen {};
        std::vector<std::string> duplicates {};
        for (const auto* element : all)
        {
            if (seen.insert({ static_cast<int>(element->id().kind), element->id().owner }).second == false)
                duplicates.push_back(std::to_string(static_cast<int>(element->id().kind)) + ":" + s8(element->id().owner));
        }
        INFO("twelve_hour " << twelve);
        for (const auto& d : duplicates)
            UNSCOPED_INFO("duplicate id " << d);
        CHECK(duplicates.empty());
        const auto* hour { find_id(*tree->root(), { luil::ui_element_kind::time_picker_hour, u8"t/hour" }) };
        const auto* minute { find_id(*tree->root(), { luil::ui_element_kind::time_picker_minute, u8"t/minute" }) };
        REQUIRE(hour != nullptr);
        REQUIRE(minute != nullptr);
        CHECK(hour->accessibility().name.empty() == false);
        CHECK(minute->accessibility().name.empty() == false);
        CHECK(hour->accessibility().name != minute->accessibility().name);
    }
}

TEST_CASE("time_picker: two pickers in one tree share no element id and keep the separator silent", "[selected][time][accessibility]")
{
    const auto picker_of = [](std::u8string owner, const bool twelve) {
        luil::time_picker_config config {};
        config.owner = std::move(owner);
        config.twelve_hour = twelve;
        return std::make_unique<luil::time_picker_element>(std::move(config));
    };
    auto root { std::make_unique<luil::stack_element>(
        luil::ui_element_id { luil::application_element_kind(0), u8"root" }, luil::stack_config { .direction = luil::stack_direction::column })
    };
    root->add(picker_of(u8"start", false), 28.0f);
    root->add(picker_of(u8"end", true), 28.0f);
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 300.0f, 100.0f }, 1.0f) };
    CHECK(tree.duplicate_ids().empty());
    CHECK(tree.unarranged().empty());
    // 시와 분 사이의 ':'은 그려지기만 한다. 두 칸의 이름이 시와 분을 말하므로 접근 tree에 서지 않는다.
    for (const auto& entry : luil::make_access_snapshot(tree).entries)
        CHECK_FALSE(entry.info.name == u8":");
}

TEST_CASE("time_picker: pressing the minute spin buttons changes the minute, not the hour", "[selected][time][interaction]")
{
    auto tree { time_tree(false) };
    // 분 칸 안의 늘리기 단추를 찾는다(분 칸의 자식).
    const auto* minute { find_id(*tree->root(), { luil::ui_element_kind::time_picker_minute, u8"t/minute" }) };
    REQUIRE(minute != nullptr);
    std::vector<const luil::ui_element*> inside {};
    collect(*minute, inside);
    const luil::ui_element* plus { nullptr };
    for (const auto* element : inside)
        if (element != minute && element->action(luil::ui_trigger::left_click) != nullptr && element->accessibility().name.find(u8"늘") != std::u8string::npos)
            plus = element;
    if (plus == nullptr)
        for (const auto* element : inside)
            if (element != minute && element->action(luil::ui_trigger::left_click) != nullptr)
                plus = element;
    REQUIRE(plus != nullptr);
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    const float x { plus->bounds().x + plus->bounds().width / 2.0f };
    const float y { plus->bounds().y + plus->bounds().height / 2.0f };
    const auto now { std::chrono::steady_clock::now() };
    std::vector<luil::input_action> all {};
    for (auto a : controller.process(luil::pointer_moved_event { x, y, now }))
        all.push_back(std::move(a));
    for (auto a : controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, now }))
        all.push_back(std::move(a));
    for (auto a : controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, now + 50ms }))
        all.push_back(std::move(a));
    const auto changes { messages_of<std::pair<int, std::u8string>>(all) };
    REQUIRE(changes.empty() == false);
    CHECK(changes.back().first == 1);
    CHECK(changes.back().second == u8"31");
}

// =====================================================================
// 합자 caret (GDEF)
// =====================================================================

TEST_CASE("lig_caret: GDEF parser reads formats 1 and 3, both coverage formats, and refuses the rest", "[selected][ligature]")
{
    const auto table { gdef_table({ { 10, { { 1, 300 } } }, { 11, { { 1, 200 }, { 3, 400, 0 } } }, { 12, { { 1, -50 } } } }) };
    CHECK(luil::ligature_caret_coordinates(table, 10) == std::vector<std::int16_t> { 300 });
    CHECK(luil::ligature_caret_coordinates(table, 11) == std::vector<std::int16_t> { 200, 400 });
    CHECK(luil::ligature_caret_coordinates(table, 12) == std::vector<std::int16_t> { -50 });
    CHECK(luil::ligature_caret_coordinates(table, 13).empty());
    const auto ranged { gdef_table({ { 20, { { 1, 111 } } }, { 21, { { 1, 222 } } }, { 22, { { 1, 333 } } } }, 2) };
    CHECK(luil::ligature_caret_coordinates(ranged, 21) == std::vector<std::int16_t> { 222 });
    CHECK(luil::ligature_caret_coordinates(ranged, 22) == std::vector<std::int16_t> { 333 });
    CHECK(luil::ligature_caret_coordinates(ranged, 23).empty());
    // Format 2(윤곽 점)와 device가 붙은 Format 3은 균등 분할로 돌아간다.
    CHECK(luil::ligature_caret_coordinates(gdef_table({ { 5, { { 2, 7 } } } }), 5).empty());
    CHECK(luil::ligature_caret_coordinates(gdef_table({ { 5, { { 3, 100, 40 } } } }), 5).empty());
    // 손상: 잘린 표의 모든 길이에서 넘겨 읽지 않는다.
    for (std::size_t length { 0 }; length < table.size(); ++length)
    {
        const std::span<const std::uint8_t> cut { table.data(), length };
        const auto result { luil::ligature_caret_coordinates(cut, 11) };
        CHECK((result.empty() || result == std::vector<std::int16_t> { 200, 400 }));
    }
    // 버전 2.0이나 offset 0은 읽지 않는다.
    auto v2 { table };
    v2[1] = 2;
    v2[0] = 0;
    put(v2, 0, 2);
    CHECK(luil::ligature_caret_coordinates(v2, 10).empty());
    auto no_list { table };
    put(no_list, 8, 0);
    CHECK(luil::ligature_caret_coordinates(no_list, 10).empty());
    // 큰 count가 표 길이를 넘으면 거절한다.
    auto huge { table };
    put(huge, 12 + 2, 0xffff);
    CHECK(luil::ligature_caret_coordinates(huge, 12).size() <= 1);
}

TEST_CASE("lig_caret: a real font's GDEF moves the inner caret of 'ff' to its table position", "[selected][ligature][native]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("text shaping is off in this configuration");
    struct restore_fonts
    {
        std::u8string ui {};
        std::u8string code {};
        ~restore_fonts() { luil::set_configured_fonts(ui, code); }
    } restore { luil::configured_ui_family(), luil::configured_code_family() };
    luil::set_configured_fonts(u8"Sans Serif Collection", {});
    if (luil::configured_ui_family() != u8"Sans Serif Collection")
        SKIP("Sans Serif Collection is not installed");
    // SansSerifCollection.ttf: 'ff' → glyph 1653, advance 688, caret 301 (0.4375). 'ffi' → 946, carets 315·631 (1/3·2/3).
    struct expected_case
    {
        std::u8string text;
        std::vector<float> fractions;
    };
    for (const auto& item : { expected_case { u8"ff", { 301.0f / 688.0f } }, expected_case { u8"ffi", { 315.0f / 946.0f, 631.0f / 946.0f } }, expected_case { u8"fl", { 301.0f / 602.0f } } })
    {
        const auto layout { luil::make_text_layout({ .text = item.text, .font_size = 48.0f }) };
        REQUIRE(layout.valid());
        INFO("text " << s8(item.text) << " backend " << static_cast<int>(layout.backend()) << " clusters " << layout.clusters().size());
        CHECK(layout.backend() == luil::text_layout_backend::harfbuzz);
        REQUIRE(layout.clusters().size() == 1);
        const auto cluster { layout.clusters()[0] };
        const auto stops { layout.caret_stops() };
        REQUIRE(stops.size() == item.text.size() + 1);
        CHECK_FALSE(layout.approximate_ligature_carets());
        for (std::size_t index { 0 }; index < item.fractions.size(); ++index)
        {
            const float fraction { (stops[index + 1].x - cluster.left) / (cluster.right - cluster.left) };
            INFO("stop " << index + 1 << " x " << stops[index + 1].x << " fraction " << fraction);
            CHECK(fraction == Catch::Approx(item.fractions[index]).margin(0.01));
        }
        // caret 왕복: 각 경계의 x로 hit test하면 그 경계가 나온다. 선택 사각형은 그 x에서 끊긴다.
        for (std::size_t at { 0 }; at <= item.text.size(); ++at)
        {
            const auto rect { layout.caret_rect(at) };
            const auto hit { layout.hit_test({ rect.x + 0.01f, rect.y + rect.height / 2.0f }) };
            INFO("offset " << at << " caret x " << rect.x << " hit " << hit.offset);
            CHECK(hit.offset == at);
        }
        const auto selection { layout.selection_rects(0, 1) };
        REQUIRE(selection.empty() == false);
        CHECK(selection.front().x + selection.front().width == Catch::Approx(stops[1].x).margin(0.5));
    }
    // 합자가 없는 글은 근사 표시가 없다.
    CHECK_FALSE(luil::make_text_layout({ .text = u8"abc", .font_size = 48.0f }).approximate_ligature_carets());
}

TEST_CASE("lig_caret: a ligature in the middle of a longer line keeps its caret offsets aligned", "[selected][ligature][native]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("text shaping is off in this configuration");
    struct restore_fonts
    {
        std::u8string ui {};
        std::u8string code {};
        ~restore_fonts() { luil::set_configured_fonts(ui, code); }
    } restore { luil::configured_ui_family(), luil::configured_code_family() };
    luil::set_configured_fonts(u8"Sans Serif Collection", {});
    if (luil::configured_ui_family() != u8"Sans Serif Collection")
        SKIP("Sans Serif Collection is not installed");
    // 앞에 글이 있고(오프셋 이동), 두 줄로 접히고(줄 시작 이동), 한글이 섞인다.
    const std::u8string text { u8"한글 office ff staff\noffer ff" };
    for (const bool wrap : { false, true })
    {
        const auto layout { luil::make_text_layout({ .text = text, .font_size = 40.0f, .width = wrap ? 260.0f : 0.0f, .wrap = wrap }) };
        REQUIRE(layout.valid());
        const auto stops { layout.caret_stops() };
        // 모든 'ff' 합자 안쪽 경계: 그 cluster 폭의 0.4375 지점이어야 한다.
        int found { 0 };
        for (const auto& cluster : layout.clusters())
        {
            if (cluster.end - cluster.begin != 2 || text.substr(cluster.begin, 2) != u8"ff")
                continue;
            const auto inner { std::ranges::find_if(stops, [&](const auto& s) { return s.offset == cluster.begin + 1; }) };
            REQUIRE(inner != stops.end());
            const float fraction { (inner->x - cluster.left) / (cluster.right - cluster.left) };
            INFO("wrap " << wrap << " cluster at " << cluster.begin << " line " << cluster.line << " fraction " << fraction);
            CHECK(fraction == Catch::Approx(301.0f / 688.0f).margin(0.01));
            ++found;
        }
        INFO("wrap " << wrap);
        CHECK(found >= 3);
    }
}

// =====================================================================
// WebSocket (Windows WinHTTP) — test 안의 되돌이 서버(websocket_test_server.h)와 주고받는다
// =====================================================================

TEST_CASE("websocket: create refuses bad URLs and configurations", "[selected][websocket]")
{
    std::u8string error {};
    const auto refused = [&](std::u8string url, luil::net::websocket_client_config config = {}) {
        error.clear();
        auto client { luil::net::websocket_client::create({ .url = std::move(url) }, std::move(config), error) };
        return client == nullptr && error.empty() == false;
    };
    CHECK(refused(u8"http://example.com/"));
    CHECK(refused(u8"ws://user:pass@example.com/"));
    CHECK(refused(u8"ws://example.com/a b"));
    CHECK(refused(u8"ws://example.com/한"));
    CHECK(refused(u8"ws://example.com/#frag"));
    CHECK(refused(u8"ws://example.com/", { .max_message_bytes = 0 }));
    CHECK(refused(u8"ws://example.com/", { .max_message_bytes = 65u * 1024u * 1024u }));
    CHECK(refused(u8"ws://example.com/", { .max_pending_messages = 0 }));
}

TEST_CASE("websocket: echo of text, binary, empty, Korean, and large messages", "[selected][websocket]")
{
    const luil::testing::websocket_test_server server {};
    REQUIRE(server.port() != 0);
    ws_log log {};
    // 요청의 기본값(시스템 proxy를 따른다)으로 잇는다. 연결이 선 뒤에 멈추므로 멈춤이 WinHTTP의 proxy 찾기와 겹치지 않는다.
    std::u8string error {};
    auto client { luil::net::websocket_client::create({ .url = server.url("/echo") }, { .deliver = [&log](auto e) { log.push(std::move(e)); } }, error) };
    REQUIRE(client != nullptr);
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened) || has_kind(e, luil::net::websocket_event_kind::closed); }));
    REQUIRE(has_kind(log.snapshot(), luil::net::websocket_event_kind::opened));
    REQUIRE(client->send_text(u8"hello"));
    REQUIRE(client->send_text(u8""));
    REQUIRE(client->send_text(u8"한글 메시지 ✓"));
    const std::vector<std::uint8_t> binary { 0, 1, 2, 0xff, 0x80 };
    REQUIRE(client->send_binary(binary));
    REQUIRE(client->send_binary({}));
    std::vector<std::uint8_t> big(200000);
    for (std::size_t i { 0 }; i < big.size(); ++i)
        big[i] = static_cast<std::uint8_t>(i * 7);
    REQUIRE(client->send_binary(big));
    REQUIRE(log.wait([](const auto& e) { return count_kind(e, luil::net::websocket_event_kind::text) + count_kind(e, luil::net::websocket_event_kind::binary) >= 6; }, 8000ms));
    const auto events { log.snapshot() };
    std::vector<luil::net::websocket_event> data {};
    for (const auto& e : events)
        if (e.kind == luil::net::websocket_event_kind::text || e.kind == luil::net::websocket_event_kind::binary)
            data.push_back(e);
    REQUIRE(data.size() == 6);
    CHECK(text_of(data[0]) == "hello");
    CHECK(data[1].kind == luil::net::websocket_event_kind::text);
    CHECK(text_of(data[1]).empty());
    CHECK(text_of(data[2]) == std::string { reinterpret_cast<const char*>(u8"한글 메시지 ✓") });
    CHECK(data[3].kind == luil::net::websocket_event_kind::binary);
    CHECK(*data[3].data == binary);
    CHECK(data[4].kind == luil::net::websocket_event_kind::binary);
    CHECK(data[4].data->empty());
    CHECK(*data[5].data == big);
    // sequence는 1부터 늘기만 한다.
    CHECK(events.front().sequence == 1);
    for (std::size_t i { 1 }; i < events.size(); ++i)
        CHECK(events[i].sequence == events[i - 1].sequence + 1);
    // 정상 닫기
    REQUIRE(client->close(1000, u8"done"));
    CHECK_FALSE(client->send_text(u8"after close"));
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::closed); }, 5000ms));
    const auto closed { log.snapshot().back() };
    CHECK(closed.kind == luil::net::websocket_event_kind::closed);
    CHECK(closed.close_code == 1000);
    CHECK(closed.close_reason == u8"done");
    CHECK(closed.error.empty());
    client->stop();
    client->stop();
}

TEST_CASE("websocket: fragments with an interleaved ping are reassembled", "[selected][websocket]")
{
    const luil::testing::websocket_test_server server {};
    REQUIRE(server.port() != 0);
    ws_log log {};
    auto client { connect(log, server, "/fragment") };
    REQUIRE(log.wait([](const auto& e) { return count_kind(e, luil::net::websocket_event_kind::text) + count_kind(e, luil::net::websocket_event_kind::binary) >= 4 || has_kind(e, luil::net::websocket_event_kind::closed); }));
    const auto events { log.snapshot() };
    std::vector<luil::net::websocket_event> data {};
    for (const auto& e : events)
        if (e.kind == luil::net::websocket_event_kind::text || e.kind == luil::net::websocket_event_kind::binary)
            data.push_back(e);
    REQUIRE(data.size() == 4);
    CHECK(text_of(data[0]) == "hello world");
    CHECK(data[1].kind == luil::net::websocket_event_kind::text);
    CHECK(data[1].data->empty());
    CHECK(data[2].kind == luil::net::websocket_event_kind::binary);
    CHECK(data[2].data->empty());
    CHECK(text_of(data[3]) == std::string { reinterpret_cast<const char*>(u8"한글 ✓") });
    client->stop();
}

TEST_CASE("websocket: protocol errors, limits, and remote endings close with the right code", "[selected][websocket]")
{
    const luil::testing::websocket_test_server server {};
    REQUIRE(server.port() != 0);
    const auto run = [&server](const std::string& path, luil::net::websocket_client_config config = {}) {
        ws_log log {};
        auto client { connect(log, server, path, std::move(config)) };
        const bool ended { log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::closed); }, 8000ms) };
        client->stop();
        auto events { log.snapshot() };
        INFO("path " << path << " ended " << ended);
        REQUIRE(ended);
        REQUIRE(events.back().kind == luil::net::websocket_event_kind::closed);
        // closed는 하나뿐이다.
        REQUIRE(count_kind(events, luil::net::websocket_event_kind::closed) == 1);
        return events;
    };
    SECTION("잘못된 UTF-8 텍스트")
    {
        const auto events { run("/badutf8") };
        INFO("code " << events.back().close_code << " error " << s8(events.back().error.message));
        CHECK(has_kind(events, luil::net::websocket_event_kind::opened));
        CHECK(count_kind(events, luil::net::websocket_event_kind::text) == 0);
        CHECK(events.back().error.empty() == false);
    }
    SECTION("서버가 mask를 켠 frame")
    {
        const auto events { run("/badframe") };
        INFO("code " << events.back().close_code << " error " << s8(events.back().error.message) << " native " << events.back().error.native_error);
        CHECK(has_kind(events, luil::net::websocket_event_kind::opened));
        CHECK(count_kind(events, luil::net::websocket_event_kind::text) == 0);
        CHECK(events.back().error.empty() == false);
    }
    SECTION("메시지 상한을 넘는 바이너리는 받지 않고 닫는다")
    {
        luil::net::websocket_client_config config {};
        config.max_message_bytes = 50000;
        const auto events { run("/big?n=60000", std::move(config)) };
        CHECK(count_kind(events, luil::net::websocket_event_kind::binary) == 0);
        INFO("error kind " << static_cast<int>(events.back().error.kind) << " message " << s8(events.back().error.message));
        // 전송부가 받는 자리에서 상한을 먼저 보아 1009 닫기 frame 없이 끊는다(문서의 남은 일).
        CHECK(events.back().error.kind == luil::net::http_error_kind::body_too_large);
    }
    SECTION("상한 안쪽은 받는다")
    {
        ws_log log {};
        luil::net::websocket_client_config config {};
        config.max_message_bytes = 50000;
        auto client { connect(log, server, "/big?n=50000", std::move(config)) };
        REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::binary) || has_kind(e, luil::net::websocket_event_kind::closed); }));
        const auto events { log.snapshot() };
        REQUIRE(has_kind(events, luil::net::websocket_event_kind::binary));
        CHECK(std::ranges::find_if(events, [](const auto& e) { return e.kind == luil::net::websocket_event_kind::binary; })->data->size() == 50000);
        client->stop();
    }
    SECTION("서버가 먼저 닫으면 그 코드와 이유")
    {
        const auto events { run("/remoteclose") };
        CHECK(events.back().close_code == 4001);
        CHECK(events.back().close_reason == u8"bye");
        CHECK(events.back().error.empty());
    }
    SECTION("서버가 요청한 닫기 코드")
    {
        ws_log log {};
        auto client { connect(log, server, "/echo") };
        REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened); }));
        REQUIRE(client->send_text(u8"close:3005"));
        REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::closed); }));
        CHECK(log.snapshot().back().close_code == 3005);
        CHECK(log.snapshot().back().close_reason == u8"asked");
        client->stop();
    }
    SECTION("TCP가 그냥 끊기면 1006과 오류")
    {
        const auto events { run("/drop") };
        CHECK(has_kind(events, luil::net::websocket_event_kind::opened));
        CHECK(events.back().close_code == 1006);
        CHECK(events.back().error.empty() == false);
    }
    SECTION("upgrade 거절")
    {
        const auto events { run("/reject") };
        CHECK_FALSE(has_kind(events, luil::net::websocket_event_kind::opened));
        CHECK(events.back().error.kind == luil::net::http_error_kind::cannot_connect);
    }
    SECTION("서버 ping에 응답하고 연결이 이어진다")
    {
        ws_log log {};
        auto client { connect(log, server, "/echo") };
        REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened); }));
        REQUIRE(client->send_text(u8"ping-me"));
        REQUIRE(client->send_text(u8"still here"));
        REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::text); }));
        const auto ping_events { log.snapshot() };
        CHECK(text_of(*std::ranges::find_if(ping_events, [](const auto& e) { return e.kind == luil::net::websocket_event_kind::text; })) == "still here");
        CHECK(pump_until([&] { return server.pongs() > 0; }, 5000ms));
        client->stop();
    }
}

TEST_CASE("websocket: an idle connection outlives connect_timeout", "[selected][websocket]")
{
    const luil::testing::websocket_test_server server {};
    REQUIRE(server.port() != 0);
    ws_log log {};
    auto client { connect(log, server, "/echo", {}, 1500ms) };
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened) || has_kind(e, luil::net::websocket_event_kind::closed); }));
    REQUIRE(has_kind(log.snapshot(), luil::net::websocket_event_kind::opened));
    std::this_thread::sleep_for(4000ms);
    CHECK_FALSE(has_kind(log.snapshot(), luil::net::websocket_event_kind::closed));
    REQUIRE(client->send_text(u8"after idle"));
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::text) || has_kind(e, luil::net::websocket_event_kind::closed); }));
    CHECK(has_kind(log.snapshot(), luil::net::websocket_event_kind::text));
    client->stop();
}

TEST_CASE("websocket: a TCP connection that is never accepted ends as timed out", "[selected][websocket]")
{
    const held_connect_port held {};
    REQUIRE(held.port() != 0);
    const std::string url { "ws://127.0.0.1:" + std::to_string(held.port()) + "/" };
    ws_log log {};
    std::u8string error {};
    auto client { luil::net::websocket_client::create({ .url = { url.begin(), url.end() }, .connect_timeout = 300ms, .use_system_proxy = false }, { .deliver = [&log](auto e) { log.push(std::move(e)); } }, error) };
    REQUIRE(client != nullptr);
    // WinHTTP는 시한보다 몇 초 늦게 포기하기도 한다.
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::closed); }, 20000ms));
    CHECK(log.snapshot().back().error.kind == luil::net::http_error_kind::timed_out);
    client->stop();
}

TEST_CASE("websocket: close waits for the reply only up to close_timeout", "[selected][websocket]")
{
    const luil::testing::websocket_test_server server {};
    REQUIRE(server.port() != 0);
    ws_log log {};
    luil::net::websocket_client_config config {};
    config.close_timeout = 700ms;
    auto client { connect(log, server, "/silent", std::move(config)) };
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened); }));
    const auto start { std::chrono::steady_clock::now() };
    REQUIRE(client->close());
    REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::closed); }, 5000ms));
    const auto elapsed { std::chrono::steady_clock::now() - start };
    INFO("elapsed ms " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    CHECK(elapsed >= 600ms);
    CHECK(elapsed < 2500ms);
    CHECK(log.snapshot().back().error.kind == luil::net::http_error_kind::timed_out);
    client->stop();
}

TEST_CASE("websocket: stop during connect, during receive, and from many senders returns promptly with no later callbacks", "[selected][websocket]")
{
    const luil::testing::websocket_test_server server {};
    REQUIRE(server.port() != 0);
    SECTION("upgrade 답을 기다리는 중 stop")
    {
        ws_log log {};
        auto client { connect(log, server, "/mute", {}, 10000ms) };
        REQUIRE(pump_until([&] { return server.upgrades() == 1; }, 5000ms));
        const auto start { std::chrono::steady_clock::now() };
        client->stop();
        const auto elapsed { std::chrono::steady_clock::now() - start };
        INFO("stop took ms " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
        CHECK(elapsed < 2000ms);
        const auto events { log.snapshot() };
        REQUIRE(events.size() == 1);
        CHECK(events.back().kind == luil::net::websocket_event_kind::closed);
        CHECK(events.back().error.kind == luil::net::http_error_kind::stopped);
        std::this_thread::sleep_for(300ms);
        CHECK(log.snapshot().size() == 1);
    }
    SECTION("TCP를 잇는 중 stop")
    {
        const held_connect_port held {};
        REQUIRE(held.port() != 0);
        const std::string url { "ws://127.0.0.1:" + std::to_string(held.port()) + "/" };
        ws_log log {};
        std::u8string error {};
        auto client { luil::net::websocket_client::create({ .url = { url.begin(), url.end() }, .connect_timeout = 10000ms, .use_system_proxy = false }, { .deliver = [&](auto e) { log.push(std::move(e)); } }, error) };
        REQUIRE(client != nullptr);
        REQUIRE(held.wait_connecting(5000ms));
        const auto start { std::chrono::steady_clock::now() };
        client->stop();
        const auto elapsed { std::chrono::steady_clock::now() - start };
        INFO("stop took ms " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
        CHECK(elapsed < 2000ms);
        const auto events { log.snapshot() };
        REQUIRE(events.size() == 1);
        CHECK(events.back().kind == luil::net::websocket_event_kind::closed);
        CHECK(events.back().error.kind == luil::net::http_error_kind::stopped);
        std::this_thread::sleep_for(300ms);
        CHECK(log.snapshot().size() == 1);
    }
    SECTION("수신 대기 중 stop, 여러 thread가 보내는 중 stop")
    {
        for (int round { 0 }; round < 20; ++round)
        {
            ws_log log {};
            auto client { connect(log, server, "/echo") };
            REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened) || has_kind(e, luil::net::websocket_event_kind::closed); }));
            std::atomic<bool> go { true };
            std::vector<std::thread> senders {};
            for (int t { 0 }; t < 4; ++t)
                senders.emplace_back([&] {
                    while (go)
                        (void)client->send_text(u8"spam spam spam");
                });
            std::this_thread::sleep_for(std::chrono::milliseconds { 5 + round * 3 });
            const auto start { std::chrono::steady_clock::now() };
            client->stop();
            const auto elapsed { std::chrono::steady_clock::now() - start };
            go = false;
            for (auto& s : senders)
                s.join();
            CHECK(elapsed < 2000ms);
            const auto count { log.snapshot().size() };
            std::this_thread::sleep_for(50ms);
            CHECK(log.snapshot().size() == count);
            CHECK(count_kind(log.snapshot(), luil::net::websocket_event_kind::closed) <= 1);
        }
    }
    SECTION("상대가 읽지 않아 막힌 송신 중 stop")
    {
        // TCP 버퍼보다 훨씬 커서 받아들인 메시지의 송신이 끝나지 않는다. 막힌 송신과 수신을 함께 깨워야 stop이 돌아온다.
        const std::vector<std::uint8_t> message(8u * 1024u * 1024u, std::uint8_t { 0x5A });
        for (int round { 0 }; round < 20; ++round)
        {
            ws_log log {};
            auto client { connect(log, server, "/noread") };
            REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened) || has_kind(e, luil::net::websocket_event_kind::closed); }));
            REQUIRE(client->send_binary(message));
            std::this_thread::sleep_for(std::chrono::milliseconds { round * 2 });
            const auto start { std::chrono::steady_clock::now() };
            client->stop();
            const auto elapsed { std::chrono::steady_clock::now() - start };
            INFO("stop took ms " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
            CHECK(elapsed < 2000ms);
            CHECK(count_kind(log.snapshot(), luil::net::websocket_event_kind::closed) == 1);
            CHECK(log.snapshot().back().error.kind == luil::net::http_error_kind::stopped);
        }
    }
    SECTION("upgrade 답이 오가는 동안 stop")
    {
        // 답과 연결이 섞이지 않는지를 본다. 손잡이의 수명을 지키는 것은 winhttp_handle_tests.cpp가 본다.
        // 답을 기다리는 중, 답을 읽는 중, WebSocket 손잡이를 여는 중, 막 열린 때에 닫기가 고루 닿게 요청이 서버에 닿은 뒤에
        // 멈춘다. 그보다 앞은 다음 구획이 본다.
        for (int round { 0 }; round < 200; ++round)
        {
            ws_log log {};
            auto client { connect(log, server, "/echo") };
            const auto deadline { std::chrono::steady_clock::now() + 5s };
            while (server.upgrades() <= round && std::chrono::steady_clock::now() < deadline)
                std::this_thread::yield();
            REQUIRE(server.upgrades() == round + 1);
            for (int index { 0 }; index < round * 20; ++index)
                std::this_thread::yield();
            const auto start { std::chrono::steady_clock::now() };
            client->stop();
            CHECK(std::chrono::steady_clock::now() - start < 2000ms);
            const auto events { log.snapshot() };
            REQUIRE(events.empty() == false);
            CHECK(count_kind(events, luil::net::websocket_event_kind::closed) == 1);
            CHECK(events.back().error.kind == luil::net::http_error_kind::stopped);
        }
    }
    SECTION("연결을 시작한 직후 stop")
    {
        // 시스템 proxy를 찾지 않는 연결은 아무 때나 멈춰도 된다. 세션을 여는 중, 보내기를 거는 중, 잇는 중에 닫기가 고루
        // 닿게 0부터 5 ms까지 기다린다. `sleep_for`의 눈금은 이보다 굵다.
        constexpr int rounds { 500 };
        for (int round { 0 }; round < rounds; ++round)
        {
            ws_log log {};
            auto client { connect(log, server, "/echo") };
            const auto until { std::chrono::steady_clock::now() + round * 10us };
            while (std::chrono::steady_clock::now() < until)
                std::this_thread::yield();
            const auto start { std::chrono::steady_clock::now() };
            client->stop();
            CHECK(std::chrono::steady_clock::now() - start < 2000ms);
            const auto events { log.snapshot() };
            REQUIRE(events.empty() == false);
            CHECK(count_kind(events, luil::net::websocket_event_kind::closed) == 1);
            CHECK(events.back().error.kind == luil::net::http_error_kind::stopped);
        }
    }
    SECTION("열리기 전 send는 거절한다")
    {
        ws_log log {};
        auto client { connect(log, server, "/mute", {}, 10000ms) };
        REQUIRE(pump_until([&] { return server.upgrades() == 1; }, 5000ms));
        CHECK_FALSE(client->send_text(u8"too early"));
        client->stop();
    }
    SECTION("대기 개수 상한을 지킨다")
    {
        // 서버가 읽지 않아 writer는 TCP 버퍼가 차면 보내기에서 멈춘다. 그래서 writer가 아무리 빨라도 받아들인 메시지는
        // 버퍼에 드는 만큼과 상한을 넘지 못한다. 모두 더한 크기는 그 버퍼보다 훨씬 크고, 바이트 상한에는 닿지 않는다.
        constexpr int message_count { 1000 };
        const std::vector<std::uint8_t> message(65536u, std::uint8_t { 0x5A });
        ws_log log {};
        luil::net::websocket_client_config config {};
        config.max_pending_messages = 3;
        config.max_pending_bytes = message.size() * (message_count + 1);
        auto client { connect(log, server, "/noread", std::move(config)) };
        REQUIRE(log.wait([](const auto& e) { return has_kind(e, luil::net::websocket_event_kind::opened); }));
        // 대기 줄이 비어 있을 때 보아야 상한이 아니라 닫기의 규칙이 거절한 것이다.
        CHECK_FALSE(client->close(1005));
        CHECK_FALSE(client->close(1000, std::u8string(124, u8'a')));
        int accepted { 0 };
        while (accepted < message_count && client->send_binary(message))
            ++accepted;
        INFO("accepted of " << message_count << ": " << accepted);
        CHECK(accepted >= 3);
        CHECK(accepted < message_count);
        // 연결이 닫혀서 거절한 것이 아니다.
        CHECK_FALSE(has_kind(log.snapshot(), luil::net::websocket_event_kind::closed));
        client->stop();
    }
}

// =====================================================================
// 동영상·소리 (Windows MFPlay) — 열 파일은 test가 그 자리에서 만든다
// =====================================================================

TEST_CASE("media: audio-only open, muted play, pause, seek, end, and stop without later callbacks", "[selected][media]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file audio { ".wav", silent_wav(3000ms) };
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .parent_window = nullptr, .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    REQUIRE(player->open(audio.path(), error));
    REQUIRE(await_state(log, luil::win32::media_state::ready));
    const auto ready { player->snapshot() };
    INFO("duration ms " << ready.duration.count());
    CHECK(ready.duration.count() >= 2900);
    CHECK(ready.duration.count() <= 3100);
    CHECK(log.thread != std::this_thread::get_id());
    REQUIRE(player->volume(0.0f, true, error));
    REQUIRE(player->play(error));
    REQUIRE(await_state(log, luil::win32::media_state::playing));
    REQUIRE(player->pause(error));
    REQUIRE(await_state(log, luil::win32::media_state::paused));
    REQUIRE(player->seek(std::chrono::milliseconds { ready.duration.count() / 2 }, error));
    REQUIRE(pump_until([&] { return player->snapshot().position.count() >= ready.duration.count() / 2 - 50; }, 3000ms));

    REQUIRE(player->play(error));
    REQUIRE(await_state(log, luil::win32::media_state::ended, 10000ms));
    CHECK(log.snapshot().back().duration == ready.duration);
    CHECK_FALSE(player->seek(std::chrono::milliseconds { -1 }, error));
    CHECK_FALSE(player->volume(1.5f, false, error));
    CHECK_FALSE(player->volume(std::numeric_limits<float>::quiet_NaN(), false, error));
    REQUIRE(player->rewind(error));
    REQUIRE(pump_until([&] { return player->snapshot().position.count() == 0; }, 3000ms));
    player->stop();
    const auto count { log.snapshot().size() };
    pump_until([] { return false; }, 300ms);
    CHECK(log.snapshot().size() == count);
    player->stop();
    CHECK_FALSE(player->play(error));
    CHECK_FALSE(player->open(audio.path(), error));
}

TEST_CASE("media: stopping while opening and destroying while playing deliver nothing later", "[selected][media]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file audio { ".wav", silent_wav(3000ms) };
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    REQUIRE(player->open(audio.path(), error));
    SECTION("stop right after open")
    {
        player->stop();
    }
    SECTION("destroy while playing")
    {
        REQUIRE(await_state(log, luil::win32::media_state::ready));
        REQUIRE(player->volume(0.0f, true, error));
        REQUIRE(player->play(error));
        REQUIRE(await_state(log, luil::win32::media_state::playing));
        player.reset();
    }
    const auto count { log.snapshot().size() };
    pump_until([] { return false; }, 700ms);
    CHECK(log.snapshot().size() == count);
}

TEST_CASE("media: a missing or non-media file reports failed with a native error", "[selected][media]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file junk { ".mp4", std::string { "this is not a media file" } };
    const temporary_file gone { ".mp4", std::string {} };
    std::filesystem::remove(gone.file());
    for (const std::u8string& source : { gone.path(), junk.path() })
    {
        media_log log {};
        std::u8string error {};
        auto player { luil::win32::media_player::create({ .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
        REQUIRE(player != nullptr);
        const bool opened { player->open(source, error) };
        INFO("source " << s8(source) << " open returned " << opened);
        if (opened)
        {
            REQUIRE(pump_until([&] { return log.saw(luil::win32::media_state::failed) || log.saw(luil::win32::media_state::ready); }));
            CHECK_FALSE(log.saw(luil::win32::media_state::ready));
            REQUIRE(log.saw(luil::win32::media_state::failed));
            const auto events { log.snapshot() };
            CHECK(events.back().native_error != 0);
            CHECK(events.back().error.empty() == false);
        }
        else
            CHECK(error.empty() == false);
        player->stop();
    }
}

TEST_CASE("media: refusals are told in the library strings and name what was wrong", "[selected][media]")
{
    // 언어를 정하지 않은 process의 라이브러리 문구는 한국어다.
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    std::u8string error {};
    // 창이 아닌 부모에는 표면을 만들 수 없다. 코드는 ERROR_INVALID_WINDOW_HANDLE이다.
    CHECK(luil::win32::media_player::create({ .parent_window = reinterpret_cast<void*>(std::uintptr_t { 1 }) }, error) == nullptr);
    CHECK(error == u8"창의 영상 표면 생성 실패 · 0x80070578");

    const auto player { luil::win32::media_player::create({}, error) };
    REQUIRE(player != nullptr);
    const std::u8string not_utf8 { static_cast<char8_t>(0xff), static_cast<char8_t>(0xfe) };
    for (const std::u8string& source : { std::u8string {}, std::u8string { u8"a\0b", 3 }, not_utf8 })
    {
        error.clear();
        CHECK_FALSE(player->open(source, error));
        CHECK(error == u8"올바르지 않은 미디어 원본");
    }
    error.clear();
    CHECK_FALSE(player->seek(-1ms, error));
    CHECK(error == u8"범위를 벗어난 재생 위치나 음량");
    error.clear();
    CHECK_FALSE(player->volume(1.5f, false, error));
    CHECK(error == u8"범위를 벗어난 재생 위치나 음량");

    player->stop();
    const std::vector<std::function<bool()>> operations {
        [&] { return player->open(u8"clip.mp4", error); }
        , [&] { return player->play(error); }
        , [&] { return player->pause(error); }
        , [&] { return player->rewind(error); }
        , [&] { return player->seek(0ms, error); }
        , [&] { return player->volume(1.0f, false, error); }
    };
    for (const auto& operation : operations)
    {
        error.clear();
        CHECK_FALSE(operation());
        CHECK(error == u8"멈춘 재생기");
    }
}

TEST_CASE("media: a snapshot of a failed player carries the reason until the next open", "[selected][media]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file audio { ".wav", silent_wav(1000ms) };
    const temporary_file gone { ".mp4", std::string {} };
    std::filesystem::remove(gone.file());
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    CHECK(player->snapshot().error.empty());
    REQUIRE(player->open(gone.path(), error));
    REQUIRE(pump_until([&] { return log.saw(luil::win32::media_state::failed); }));
    const auto told { log.snapshot().back() };
    const auto shot { player->snapshot() };
    CHECK(shot.state == luil::win32::media_state::failed);
    CHECK(shot.native_error != 0);
    CHECK(shot.native_error == told.native_error);
    // 글은 라이브러리 문구 표의 것이고 실패 코드를 담는다.
    CHECK(shot.native_error == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
    CHECK(shot.error == u8"미디어 읽기 실패 · 0x80070002");
    CHECK(shot.error == told.error);

    // 새로 열면 앞 원본의 까닭은 남지 않는다.
    REQUIRE(player->open(audio.path(), error));
    const auto reopened { player->snapshot() };
    CHECK(reopened.state != luil::win32::media_state::failed);
    CHECK(reopened.native_error == 0);
    CHECK(reopened.error.empty());
    player->stop();
}

TEST_CASE("media: a failed open stops the source that was playing and a later open plays again", "[selected][media]")
{
    using luil::win32::media_state;
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file audio { ".wav", silent_wav(20000ms) };
    const temporary_file gone { ".mp4", std::string {} };
    std::filesystem::remove(gone.file());
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    REQUIRE(player->volume(0.0f, true, error));
    REQUIRE(player->open(audio.path(), error));
    REQUIRE(await_state(log, media_state::ready));
    REQUIRE(player->play(error));
    REQUIRE(await_state(log, media_state::playing));
    REQUIRE(pump_until([&] { return player->snapshot().position > 200ms; }));

    REQUIRE(player->open(gone.path(), error));
    REQUIRE(pump_until([&] { return log.saw(media_state::failed); }));
    const auto failed_at { log.snapshot().size() };
    // 떼는 일은 비동기라 자리가 가라앉은 것을 본 뒤에 견준다. 재생이 이어지면 가라앉지 않아 시한에 걸린다.
    auto settled { player->snapshot().position };
    auto settled_since { std::chrono::steady_clock::now() };
    const auto at_rest = [&] {
        const auto position { player->snapshot().position };
        const auto now { std::chrono::steady_clock::now() };
        if (position != settled)
        {
            settled = position;
            settled_since = now;
        }
        return now - settled_since >= 300ms;
    };
    REQUIRE(pump_until(at_rest));
    pump_until([] { return false; }, 700ms);
    CHECK(player->snapshot().position == settled);
    CHECK(log.snapshot().size() == failed_at);
    // 뗀 원본은 조작으로도 되살아나지 않는다. 재생할 것이 없다는 실패가 온다.
    (void)player->play(error);
    pump_until([] { return false; }, 700ms);
    CHECK(player->snapshot().position == settled);
    CHECK(player->snapshot().state == media_state::failed);

    const auto count = [&log](const media_state state) { return std::ranges::count_if(log.snapshot(), [state](const auto& e) { return e.state == state; }); };
    const auto failures { count(media_state::failed) };
    REQUIRE(player->open(audio.path(), error));
    REQUIRE(pump_until([&] { return count(media_state::ready) == 2; }));
    REQUIRE(player->play(error));
    REQUIRE(pump_until([&] { return count(media_state::playing) == 2 && player->snapshot().position > 100ms; }));
    CHECK(count(media_state::failed) == failures);
    player->stop();
}

TEST_CASE("media: opening twice keeps only the latest source", "[selected][media]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file first { ".wav", silent_wav(6000ms) };
    const temporary_file second { ".wav", silent_wav(2000ms) };
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    REQUIRE(player->open(first.path(), error));
    REQUIRE(player->open(second.path(), error));
    REQUIRE(await_state(log, luil::win32::media_state::ready));
    pump_until([] { return false; }, 1000ms);
    const auto events { log.snapshot() };
    CHECK(std::ranges::count_if(events, [](const auto& e) { return e.state == luil::win32::media_state::ready; }) == 1);
    const auto shot { player->snapshot() };
    INFO("ready duration ms " << shot.duration.count());
    CHECK(shot.duration.count() >= 1900);
    CHECK(shot.duration.count() <= 2100);
    player->stop();
}

TEST_CASE("media: replacing a source at its end never reports the old source on the new one", "[selected][media]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file audio { ".wav", silent_wav(1000ms) };
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    REQUIRE(player->volume(0.0f, true, error));
    for (int round { 0 }; round < 10; ++round)
    {
        const auto ready_count = [&] { return std::ranges::count_if(log.snapshot(), [](const auto& e) { return e.state == luil::win32::media_state::ready; }); };
        const auto readied { ready_count() };
        REQUIRE(player->open(audio.path(), error));
        const auto opened { log.snapshot().size() };
        REQUIRE(await_state(log, luil::win32::media_state::ready));
        REQUIRE(pump_until([&] { return ready_count() > readied; }));
        // 앞 원본이 끝나던 참이어도 새 원본의 첫 사건은 준비됨이다.
        REQUIRE(log.snapshot()[opened].state == luil::win32::media_state::ready);
        const auto duration { player->snapshot().duration };
        REQUIRE(player->seek(duration - std::min(duration, std::chrono::milliseconds { 60 }), error));
        REQUIRE(player->play(error));
        // 끝을 걸쳐 조금씩 다른 때에 갈아 끼운다.
        pump_until([] { return false; }, std::chrono::milliseconds { 40 + round * 15 });
    }
    player->stop();
}

namespace {
    // 부른 thread가 스스로 초기화한 COM apartment다. 초기화하지 않았으면(다른 thread가 세운 MTA에 얹혀 있어도) 빈 값이다.
    std::optional<APTTYPE> own_apartment()
    {
        APTTYPE type {};
        APTTYPEQUALIFIER qualifier {};
        if (FAILED(CoGetApartmentType(&type, &qualifier)) || qualifier == APTTYPEQUALIFIER_IMPLICIT_MTA)
            return std::nullopt;
        return type;
    }
}

TEST_CASE("media: a frame player opened on an STA thread fails with the COM error", "[selected][media]")
{
    luil::win32::media_state state {};
    std::u8string error {};
    bool needs_tick { true };
    const auto open_on_sta = [&] {
        const luil::win32::com_sta_scope com {};
        luil::win32::video_frame_player player {};
        player.open("missing.mp4");
        state = player.state();
        error = player.error();
        needs_tick = player.needs_tick();
    };
    std::thread { open_on_sta }.join();
    INFO("error " << s8(error));
    CHECK(state == luil::win32::media_state::failed);
    // RPC_E_CHANGED_MODE다.
    CHECK(error.find(u8"0x80010106") != std::u8string::npos);
    CHECK_FALSE(needs_tick);
}

TEST_CASE("media: a frame player initializes MTA in open, reports failures in update, and releases MTA on destruction", "[selected][media]")
{
    require_media_foundation();
    const temporary_file video { ".avi", black_avi(64, 48, 30) };
    const temporary_file gone { ".mp4", std::string {} };
    std::filesystem::remove(gone.file());
    std::optional<APTTYPE> constructed {};
    std::optional<APTTYPE> opened {};
    std::optional<APTTYPE> destroyed {};
    luil::win32::media_state readied {};
    luil::win32::media_state played {};
    luil::win32::media_state stopped {};
    luil::win32::media_state reopened {};
    luil::win32::media_state missing {};
    std::u8string error {};
    // thread에는 메시지 펌프가 없다. 앱의 논리 thread처럼 `update`를 불러 상태를 읽는다.
    const auto run = [&] {
        {
            luil::win32::video_frame_player player {};
            const auto update_while_opening = [&player] {
                const auto deadline { std::chrono::steady_clock::now() + 8000ms };
                while (player.state() == luil::win32::media_state::opening && std::chrono::steady_clock::now() < deadline)
                {
                    player.update();
                    std::this_thread::sleep_for(10ms);
                }
            };
            constructed = own_apartment();
            player.open(video.file());
            opened = own_apartment();
            update_while_opening();
            readied = player.state();
            player.play();
            played = player.state();
            player.update();
            player.stop();
            stopped = player.state();
            player.open(gone.file());
            reopened = player.state();
            update_while_opening();
            missing = player.state();
            error = player.error();
        }
        destroyed = own_apartment();
    };
    std::thread { run }.join();
    INFO("error " << s8(error));
    CHECK(readied == luil::win32::media_state::ready);
    CHECK(played == luil::win32::media_state::playing);
    CHECK(stopped == luil::win32::media_state::stopped);
    // 없는 파일의 실패는 `open`이 돌아온 뒤 `update`가 알아낸다.
    CHECK(reopened == luil::win32::media_state::opening);
    CHECK(missing == luil::win32::media_state::failed);
    CHECK_FALSE(error.empty());
    CHECK_FALSE(constructed.has_value());
    REQUIRE(opened.has_value());
    CHECK(*opened == APTTYPE_MTA);
    CHECK_FALSE(destroyed.has_value());
}

TEST_CASE("media: a closed frame player releases MTA, repeats harmlessly, and opens and plays again", "[selected][media]")
{
    using luil::win32::media_state;
    require_media_foundation();
    const temporary_file video { ".avi", black_avi(64, 48, 30) };
    const temporary_file gone { ".mp4", std::string {} };
    std::filesystem::remove(gone.file());
    struct seen
    {
        media_state state {};
        bool image {};
        bool failed_text {};
        bool needs_tick {};
        std::optional<APTTYPE> apartment {};
    };
    const auto look = [](const luil::win32::video_frame_player& player) {
        return seen { player.state(), player.image().valid(), player.error().empty() == false, player.needs_tick(), own_apartment() };
    };
    seen unopened {};
    seen first {};
    seen closed {};
    seen closed_again {};
    seen idle {};
    seen second {};
    seen failed {};
    seen closed_failure {};
    luil::win32::video_frame_player player {};
    const auto run = [&] {
        const auto play_until_image = [&player] {
            player.play();
            const auto deadline { std::chrono::steady_clock::now() + 8000ms };
            while (player.needs_tick() && player.image().valid() == false && std::chrono::steady_clock::now() < deadline)
            {
                player.update();
                player.play();
                std::this_thread::sleep_for(10ms);
            }
        };
        player.close();
        unopened = look(player);
        player.open(video.file());
        play_until_image();
        first = look(player);
        player.close();
        closed = look(player);
        player.close();
        closed_again = look(player);
        player.play();
        player.stop();
        player.update();
        idle = look(player);

        // 크기가 같은 영상이다. 앞 영상의 크기가 남으면 놓은 표면으로 장을 옮기려 한다.
        player.open(video.file());
        play_until_image();
        second = look(player);
        player.close();

        // 여는 중에 실패한 재생기는 COM을 쥔 채다. 닫으면 그것도 놓는다.
        player.open(gone.file());
        play_until_image();
        failed = look(player);
        player.close();
        closed_failure = look(player);
    };
    // 닫은 재생기는 COM을 쥐지 않으므로 연 thread가 아닌 이 thread에서 없앤다.
    std::thread { run }.join();
    for (const seen& empty : { unopened, closed, closed_again, idle, closed_failure })
    {
        CHECK(empty.state == media_state::empty);
        CHECK_FALSE(empty.image);
        CHECK_FALSE(empty.failed_text);
        CHECK_FALSE(empty.needs_tick);
        CHECK_FALSE(empty.apartment.has_value());
    }
    for (const seen& shown : { first, second })
    {
        CHECK(shown.state == media_state::playing);
        CHECK(shown.image);
        CHECK_FALSE(shown.failed_text);
        CHECK(shown.apartment == APTTYPE_MTA);
    }
    CHECK(failed.state == media_state::failed);
    CHECK(failed.failed_text);
    CHECK(failed.apartment == APTTYPE_MTA);
}

namespace {
    // 자기를 연 번호만 답하는 매체 항목이다.
    class numbered_item final : public IMFPMediaItem
    {
    public:
        explicit numbered_item(const DWORD_PTR number) noexcept
            : number_ { number }
        {
        }

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
        ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
        ULONG STDMETHODCALLTYPE Release() override { return 1; }
        HRESULT STDMETHODCALLTYPE GetMediaPlayer(IMFPMediaPlayer**) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetURL(LPWSTR*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetObject(IUnknown**) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetUserData(DWORD_PTR* const number) override
        {
            *number = number_;
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE SetUserData(DWORD_PTR) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetStartStopPosition(GUID*, PROPVARIANT*, GUID*, PROPVARIANT*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE SetStartStopPosition(const GUID*, const PROPVARIANT*, const GUID*, const PROPVARIANT*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE HasVideo(BOOL*, BOOL*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE HasAudio(BOOL*, BOOL*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE IsProtected(BOOL*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetDuration(REFGUID, PROPVARIANT*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetNumberOfStreams(DWORD*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetStreamSelection(DWORD, BOOL*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE SetStreamSelection(DWORD, BOOL) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetStreamAttribute(DWORD, REFGUID, PROPVARIANT*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetPresentationAttribute(REFGUID, PROPVARIANT*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetCharacteristics(MFP_MEDIAITEM_CHARACTERISTICS*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE SetStreamSink(DWORD, IUnknown*) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetMetadata(IPropertyStore**) override { return E_NOTIMPL; }

    private:
        DWORD_PTR number_ { 0 };
    };

    template <typename event_type>
    [[nodiscard]] bool outdated(const MFP_EVENT_TYPE type, IMFPMediaItem* const item, const bool opening, const HRESULT status = S_OK)
    {
        event_type event {};
        event.header.eEventType = type;
        event.header.hrEvent = status;
        event.pMediaItem = item;
        return luil::win32::media_event_outdated(event.header, 2, opening);
    }
}

TEST_CASE("media: events of the source before the latest open are dropped", "[selected][media]")
{
    numbered_item before { 1 };
    numbered_item latest { 2 };
    // 실패로 온 사건도 같다. 앞 원본의 실패가 새 원본의 실패로 보이지 않는다.
    for (const HRESULT status : { S_OK, E_FAIL })
    {
        for (const bool opening : { true, false })
        {
            CHECK(outdated<MFP_PLAY_EVENT>(MFP_EVENT_TYPE_PLAY, &before, opening, status));
            CHECK(outdated<MFP_PAUSE_EVENT>(MFP_EVENT_TYPE_PAUSE, &before, opening, status));
            CHECK(outdated<MFP_STOP_EVENT>(MFP_EVENT_TYPE_STOP, &before, opening, status));
            CHECK(outdated<MFP_PLAYBACK_ENDED_EVENT>(MFP_EVENT_TYPE_PLAYBACK_ENDED, &before, opening, status));
            CHECK(outdated<MFP_MEDIAITEM_SET_EVENT>(MFP_EVENT_TYPE_MEDIAITEM_SET, &before, opening, status));

            CHECK_FALSE(outdated<MFP_PLAY_EVENT>(MFP_EVENT_TYPE_PLAY, &latest, opening, status));
            CHECK_FALSE(outdated<MFP_PAUSE_EVENT>(MFP_EVENT_TYPE_PAUSE, &latest, opening, status));
            CHECK_FALSE(outdated<MFP_STOP_EVENT>(MFP_EVENT_TYPE_STOP, &latest, opening, status));
            CHECK_FALSE(outdated<MFP_PLAYBACK_ENDED_EVENT>(MFP_EVENT_TYPE_PLAYBACK_ENDED, &latest, opening, status));
            CHECK_FALSE(outdated<MFP_MEDIAITEM_SET_EVENT>(MFP_EVENT_TYPE_MEDIAITEM_SET, &latest, opening, status));
        }
    }
}

TEST_CASE("media: an event without an item is judged by the opening state", "[selected][media]")
{
    CHECK(outdated<MFP_PLAYBACK_ENDED_EVENT>(MFP_EVENT_TYPE_PLAYBACK_ENDED, nullptr, true));
    CHECK_FALSE(outdated<MFP_PLAYBACK_ENDED_EVENT>(MFP_EVENT_TYPE_PLAYBACK_ENDED, nullptr, false));
    // 매체를 걸지 못한 실패는 항목이 없어도 알린다.
    CHECK_FALSE(outdated<MFP_MEDIAITEM_SET_EVENT>(MFP_EVENT_TYPE_MEDIAITEM_SET, nullptr, true, E_FAIL));
    CHECK(outdated<MFP_MEDIAITEM_SET_EVENT>(MFP_EVENT_TYPE_MEDIAITEM_SET, nullptr, true));

    MFP_MEDIAITEM_CREATED_EVENT created {};
    created.header.eEventType = MFP_EVENT_TYPE_MEDIAITEM_CREATED;
    created.dwUserData = 1;
    CHECK(luil::win32::media_event_outdated(created.header, 2, true));
    created.dwUserData = 2;
    CHECK_FALSE(luil::win32::media_event_outdated(created.header, 2, true));

    // 매체를 떼는 일은 앞 원본의 것이라, 떼지 못했어도 새 원본의 실패가 아니다.
    for (const HRESULT status : { S_OK, E_FAIL })
    {
        CHECK(outdated<MFP_MEDIAITEM_CLEARED_EVENT>(MFP_EVENT_TYPE_MEDIAITEM_CLEARED, nullptr, true, status));
        CHECK(outdated<MFP_MEDIAITEM_CLEARED_EVENT>(MFP_EVENT_TYPE_MEDIAITEM_CLEARED, nullptr, false, status));
    }

    MFP_ERROR_EVENT failed {};
    failed.header.eEventType = MFP_EVENT_TYPE_ERROR;
    CHECK_FALSE(luil::win32::media_event_outdated(failed.header, 2, true));
}

TEST_CASE("media: a video child surface follows set_video_bounds and is destroyed by stop", "[selected][media][video]")
{
    require_media_foundation();
    const luil::win32::com_sta_scope com {};
    const temporary_file video { ".avi", black_avi(64, 48, 30) };
    WNDCLASSW window_class {};
    window_class.lpfnWndProc = DefWindowProcW;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.lpszClassName = L"Luil.SelectedNodesTest.Parent";
    RegisterClassW(&window_class);
    // 보이지 않는 부모 창이다. 화면에 띄우지 않는다.
    const HWND parent { CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, window_class.lpszClassName, L"", WS_POPUP, -32000, -32000, 640, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr) };
    REQUIRE(parent != nullptr);
    media_log log {};
    std::u8string error {};
    auto player { luil::win32::media_player::create({ .parent_window = parent, .deliver = [&](luil::win32::media_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(player != nullptr);
    const HWND surface { FindWindowExW(parent, nullptr, L"Luil.Media.Surface", nullptr) };
    REQUIRE(surface != nullptr);
    CHECK((GetWindowLongW(surface, GWL_STYLE) & WS_VISIBLE) == 0);
    REQUIRE(player->open(video.path(), error));
    REQUIRE(await_state(log, luil::win32::media_state::ready, 10000ms));
    player->set_video_bounds({ 10.0f, 20.0f, 320.0f, 180.0f }, true);
    RECT rect {};
    GetWindowRect(surface, &rect);
    POINT origin { rect.left, rect.top };
    ScreenToClient(parent, &origin);
    CHECK(origin.x == 10);
    CHECK(origin.y == 20);
    CHECK(rect.right - rect.left == 320);
    CHECK(rect.bottom - rect.top == 180);
    CHECK((GetWindowLongW(surface, GWL_STYLE) & WS_VISIBLE) != 0);
    REQUIRE(player->volume(0.0f, true, error));
    REQUIRE(player->play(error));
    REQUIRE(await_state(log, luil::win32::media_state::playing));
    REQUIRE(pump_until([&] { return player->snapshot().position.count() > 300; }, 5000ms));
    player->set_video_bounds({ 0.0f, 0.0f, 0.0f, 0.0f }, false);
    CHECK((GetWindowLongW(surface, GWL_STYLE) & WS_VISIBLE) == 0);
    // 무한·NaN bounds는 무시한다.
    player->set_video_bounds({ std::numeric_limits<float>::infinity(), 0.0f, 10.0f, 10.0f }, true);
    CHECK((GetWindowLongW(surface, GWL_STYLE) & WS_VISIBLE) == 0);
    player->stop();
    CHECK(IsWindow(surface) == FALSE);
    DestroyWindow(parent);
}

TEST_CASE("example: the floating panel title and size handles of the selected nodes scene work from the keyboard", "[selected][dock][interaction][accessibility]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        INFO("scale " << scale);
        selected_nodes::scene_state state {};
        REQUIRE(state.dock.floating.size() == 1);
        const std::u8string key { state.dock.floating[0].group.key };
        const auto build = [&state, scale] {
            return std::make_shared<const luil::ui_tree>(
                luil::make_arranged_tree(selected_nodes::make_scene(state), { 0.0f, 0.0f, 1200.0f * scale, 820.0f * scale }, scale));
        };
        const luil::ui_element_id move { selected_nodes::kind_floating_move, key };
        const luil::ui_element_id resize { selected_nodes::kind_floating_resize, key };

        auto tree { build() };
        REQUIRE(tree->find(move) != nullptr);
        REQUIRE(tree->find(resize) != nullptr);
        CHECK(tree->find(move)->accessibility().role == luil::access_role::handle);
        CHECK(tree->find(move)->accessibility().name == u8"메모 옮기기");
        CHECK(tree->find(resize)->accessibility().name == u8"메모 크기");

        luil::interaction_controller controller {};
        controller.set_tree(tree);
        const auto tab_to = [&controller](const luil::ui_element_id& id) {
            for (int count { 0 }; count < 80 && controller.snapshot().focused != id; ++count)
                static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab }));
            REQUIRE(controller.snapshot().focused == id);
        };
        // 키가 낸 도킹 명령을 예제의 driver처럼 배치에 적용하고 다시 짓는다. 초점은 같은 손잡이에 남는다.
        const auto press = [&](const luil::key_code code) {
            int applied { 0 };
            for (const luil::input_action& action : controller.process(luil::key_pressed_event { code }))
                if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                    if (const auto* const command { message->get<luil::dock_command>() }; command != nullptr)
                    {
                        static_cast<void>(luil::apply_dock_command(state.dock, *command));
                        ++applied;
                    }
            tree = build();
            controller.set_tree(tree);
            return applied;
        };
        const auto box = [&state] { return state.dock.floating[0].bounds; };

        const luil::rect_f start { box() };
        tab_to(move);
        // 앞으로 세우는 명령과 옮기는 명령이다.
        CHECK(press(luil::key_code::arrow_right) == 2);
        CHECK(box().x == Catch::Approx(start.x + 16.0f));
        CHECK(press(luil::key_code::arrow_down) == 2);
        CHECK(box().y == Catch::Approx(start.y + 16.0f));
        CHECK(press(luil::key_code::arrow_left) == 2);
        CHECK(press(luil::key_code::arrow_up) == 2);
        CHECK(box().x == Catch::Approx(start.x));
        CHECK(box().y == Catch::Approx(start.y));
        CHECK(box().width == start.width);
        CHECK(box().height == start.height);
        CHECK(controller.snapshot().focused == move);

        // 크기 손잡이는 끌기처럼 오른쪽·위 가장자리를 옮긴다.
        tab_to(resize);
        CHECK(press(luil::key_code::arrow_right) == 2);
        CHECK(box().width == Catch::Approx(start.width + 16.0f));
        CHECK(box().x == Catch::Approx(start.x));
        CHECK(press(luil::key_code::arrow_up) == 2);
        CHECK(box().height == Catch::Approx(start.height + 16.0f));
        CHECK(box().y == Catch::Approx(start.y - 16.0f));
        CHECK(controller.snapshot().focused == resize);
    }
}
