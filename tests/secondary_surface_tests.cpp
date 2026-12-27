#include "win32/secondary_surface.h"
#include "win32/popup_surface.h"

#include "host/frame_state.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/stack_element.h"
#include "luil/win32/app_host.h"

#include <imm.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {
    // 프레임·캡션을 재는 최소 문맥이다. 입력 경계 test만 실제 host를 붙인다.
    // 렌더러·웹뷰는 세우지 않는다. OS 처리는 보이지 않는 HWND로 잰다.
    class fake_surface_context final : public luil::win32::surface_context
    {
    public:
        [[nodiscard]] luil::win32::app_host* host() noexcept override
        {
            return input_host;
        }

        luil::app_host* input_host { nullptr };
        int activation_dismissals { 0 };
        int reports { 0 };
        std::vector<std::u8string> render_failures {};
        bool capture_active { false };
        std::vector<std::u8string> canceled_surfaces {};
        std::vector<std::u8string> scrolled_surfaces {};

        void surface_render_failed(const std::u8string& surface, const std::u8string&) noexcept override
        {
            render_failures.push_back(surface);
        }

        [[nodiscard]] const luil::win32::window_config& config() const noexcept override
        {
            return config_;
        }

        luil::interaction_policy* input_policy { nullptr };
        [[nodiscard]] luil::interaction_policy* policy() noexcept override
        {
            return input_policy;
        }

        // 창 없는 test는 합성하지 않는다 — Direct3D 렌더러를 세우지 않으므로
        // device를 물을 일이 없다.
        [[nodiscard]] IDCompositionDevice* composition_device(std::u8string&) noexcept override
        {
            return nullptr;
        }

        // 창 없는 test는 웹뷰를 세우지 않는다.
        [[nodiscard]] std::span<const luil::pixel_rect> apply_webviews(const std::u8string&, const luil::ui_tree*, luil::win32::composition_renderer*, int, int) override
        {
            return {};
        }

        // 창 없는 test는 웹뷰를 세우지 않는다.
        [[nodiscard]] bool relay_webview_pointer(const std::u8string&, UINT, WPARAM, int, int) override
        {
            return false;
        }

        void webview_pointer_left(const std::u8string&) override
        {
        }
        void cancel_webview_pointer(const std::u8string& surface) override
        {
            canceled_surfaces.push_back(surface);
        }

        luil::color_theme theme { luil::color_theme::dark };
        [[nodiscard]] sk_sp<SkTypeface> apply_frame_appearance(luil::frame_state& state, const luil::win32::ui_frame*) override
        {
            state.theme = theme;
            return nullptr;
        }

        std::vector<std::pair<std::u8string, luil::ui_color>> surface_backgrounds {};
        void apply_surface_appearance(const std::u8string& surface, const luil::frame_state& state) override
        {
            surface_backgrounds.emplace_back(surface, luil::frame_palette(state).window_background);
        }

        bool dismiss_popups(const luil::win32::popup_dismiss_reason reason) override
        {
            if (reason == luil::popup_dismiss_reason::activation_changed)
                ++activation_dismissals;
            return false;
        }

        void surface_moved(const std::u8string&) override
        {
        }
        void surface_scrolled(const std::u8string& surface) override
        {
            scrolled_surfaces.push_back(surface);
        }

        int dispatched { 0 };
        void dispatch_action(luil::input_action) override
        {
            ++dispatched;
        }

        void deliver_file_drop(const std::vector<std::u8string>&) override
        {
        }

        void schedule_update_repaint(const std::u8string&, const luil::interaction_snapshot&) noexcept override
        {
        }

        void surface_focus_lost(const std::u8string&) override
        {
        }

        void surface_focus_gained(const std::u8string&) override
        {
        }

        [[nodiscard]] const luil::win32::window_surface* anchored_popup(const std::u8string&, const std::u8string&) const noexcept override
        {
            return nullptr;
        }

        [[nodiscard]] bool pointer_capture_active() const noexcept override
        {
            return capture_active;
        }

        void set_pointer_capture_active(const bool active) noexcept override
        {
            capture_active = active;
        }

        std::u8string last_report {};
        void report_error(const std::u8string& error) noexcept override
        {
            ++reports;
            last_report = error;
        }

    private:
        luil::win32::window_config config_ {};
    };

    class tool_panel final : public luil::ui_element
    {
    public:
        using ui_element::add_child;
        using ui_element::ui_element;

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    // 주 창과 같은 공통 캡션 경로다. 보조 창의 실제 procedure와 함께 재어,
    // 수정이 어느 한 top-level 창에만 들어가는 회귀를 막는다.
    class test_caption_surface final : public luil::win32::caption_surface
    {
    public:
        using caption_surface::caption_surface;
        using caption_surface::prepare_frame;

    private:
        [[nodiscard]] bool execute_caption_button(WPARAM) override
        {
            return false;
        }
    };

    class test_window
    {
    public:
        test_window(luil::win32::caption_surface& surface, const bool secondary)
            : surface_ { surface }
        {
            WNDCLASSEXW type {};
            type.cbSize = sizeof(type);
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = secondary ? L"Luil.Test.CaptionSecondary" : L"Luil.Test.CaptionCommon";
            type.lpfnWndProc = secondary ? &luil::win32::secondary_surface::static_procedure : &DefWindowProcW;
            if (RegisterClassExW(&type) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                return;
            // 보이지 않는 창으로 OS 제목·아이콘과 실제 기본 처리의 반환값을 잰다.
            window_ = CreateWindowExW(0, type.lpszClassName, L"original", luil::win32::custom_window_style_for(surface.caption().buttons, luil::window_display_mode::normal), 0, 0, 400, 300,
                nullptr, nullptr, type.hInstance, &surface);
            if (secondary == false && window_ != nullptr)
                surface_.attach_window(window_);
        }
        test_window(const test_window&) = delete;
        test_window(test_window&&) = delete;
        test_window& operator=(const test_window&) = delete;
        test_window& operator=(test_window&&) = delete;
        ~test_window()
        {
            if (window_ != nullptr)
                DestroyWindow(window_);
            surface_.detach_window();
        }
        [[nodiscard]] HWND handle() const noexcept
        {
            return window_;
        }

    private:
        luil::win32::caption_surface& surface_;
        HWND window_ { nullptr };
    };

    class popup_test_window final
    {
    public:
        explicit popup_test_window(luil::win32::popup_surface& surface, const bool transparent = false)
        {
            surface.set_placement({ u8"tool", 0, 0, 200, 300, {}, false, transparent });
            surface.set_viewport_height(100);
            WNDCLASSEXW type {};
            type.cbSize = sizeof(type);
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = L"luil.popup.surface.test";
            type.lpfnWndProc = &luil::win32::popup_surface::static_procedure;
            if (RegisterClassExW(&type) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                return;
            window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | (transparent ? WS_EX_LAYERED : 0), type.lpszClassName, L"", WS_POPUP,
                0, 0, 200, 100, nullptr, nullptr, type.hInstance, &surface);
        }
        popup_test_window(const popup_test_window&) = delete;
        popup_test_window(popup_test_window&&) = delete;
        popup_test_window& operator=(const popup_test_window&) = delete;
        popup_test_window& operator=(popup_test_window&&) = delete;
        ~popup_test_window()
        {
            if (window_ != nullptr)
                DestroyWindow(window_);
        }
        [[nodiscard]] HWND handle() const noexcept
        {
            return window_;
        }

    private:
        HWND window_ { nullptr };
    };

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> tool_tree(const std::u8string_view owner)
    {
        auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, std::u8string { owner } }) };
        root->arrange({ { 0.0f, 0.0f, 200.0f, 120.0f }, 1.0f });
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    // 그리다 던지는 앱 element다.
    class throwing_panel final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
            throw std::runtime_error { "draw" };
        }
    };

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> throwing_tree()
    {
        auto root { std::make_unique<throwing_panel>(luil::ui_element_id { luil::ui_element_kind::root, {} }) };
        root->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }
}

TEST_CASE("An element that throws while drawing does not cross the window procedure", "[win32][window][exception-barrier]")
{
    // 예외가 새면 `SendMessageW`가 돌아오지 않고 던지거나 프로세스가 끝난다. 돌아온 것과 보고 한 번이 검증이다.
    fake_surface_context context {};
    std::u8string error {};
    SECTION("secondary window")
    {
        luil::win32::secondary_surface surface { context, u8"tool" };
        const test_window window { surface, true };
        REQUIRE(window.handle() != nullptr);
        REQUIRE(surface.create_renderer(luil::renderer_mode::cpu, {}, 200, 100, error));
        REQUIRE(surface.set_tree(throwing_tree()));
        REQUIRE(SendMessageW(window.handle(), WM_PAINT, 0, 0) == 0);
        REQUIRE(IsWindow(window.handle()) != FALSE);
    }
    SECTION("popup")
    {
        luil::win32::popup_surface surface { context, u8"menu", {} };
        const popup_test_window window { surface };
        REQUIRE(window.handle() != nullptr);
        REQUIRE(surface.create_renderer(luil::renderer_mode::cpu, {}, 200, 100, error));
        REQUIRE(surface.set_tree(throwing_tree()));
        REQUIRE(SendMessageW(window.handle(), WM_PAINT, 0, 0) == 0);
        REQUIRE(IsWindow(window.handle()) != FALSE);
    }
    REQUIRE(context.reports == 1);
}

TEST_CASE("A surface that keeps failing to draw is reported once until it draws again", "[win32][window][runtime-failure]")
{
    fake_surface_context context {};
    luil::win32::secondary_surface surface { context, u8"tool" };
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);
    // 렌더러가 없는 표면은 그릴 때마다 실패한다. 통지가 frame마다 앱에 가면 앱은 그것만 처리한다.
    for (int frame = 0; frame < 3; ++frame)
        SendMessageW(window.handle(), WM_PAINT, 0, 0);
    REQUIRE(context.render_failures == std::vector<std::u8string> { u8"tool" });
    REQUIRE(context.reports == 2);

    std::u8string error {};
    REQUIRE(surface.create_renderer(luil::renderer_mode::cpu, {}, 200, 100, error));
    REQUIRE(surface.set_tree(tool_tree(u8"drawn")));
    SendMessageW(window.handle(), WM_PAINT, 0, 0);
    // 다시 그려진 뒤의 실패는 새 실패다.
    surface.report_render_failure(u8"again");
    REQUIRE(context.render_failures.size() == 2);
}

TEST_CASE("A close factory that throws keeps the secondary window and can be asked again", "[win32][window][exception-barrier]")
{
    fake_surface_context context {};
    luil::win32::secondary_surface surface { context, u8"tool" };
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);
    int asked { 0 };
    luil::win32::ui_window source {};
    source.id = u8"tool";
    source.close = [&asked]() -> luil::input_action {
        ++asked;
        throw std::runtime_error { "close" };
    };
    static_cast<void>(surface.adopt(source));

    // 기본 처리로 새면 `WM_CLOSE`가 창을 없앤다.
    SendMessageW(window.handle(), WM_CLOSE, 0, 0);
    REQUIRE(IsWindow(window.handle()) != FALSE);
    REQUIRE(context.reports == 1);
    SendMessageW(window.handle(), WM_CLOSE, 0, 0);
    REQUIRE(asked == 2);
    REQUIRE(context.reports == 2);
}

TEST_CASE("Only leaving a secondary window and its popup dismisses menus", "[win32][secondary-activation]")
{
    fake_surface_context context {};
    luil::win32::secondary_surface first { context, u8"first" };
    luil::win32::secondary_surface second { context, u8"second" };
    const test_window a { first, true };
    const test_window b { second, true };
    REQUIRE(a.handle() != nullptr);
    REQUIRE(b.handle() != nullptr);
    // 활성화 메시지를 직접 보내면 DefWindowProc가 실제 초점 이동과 추가 비활성 통지를 만든다.
    // 활성화 쪽은 같은 판정 함수로만 묻고 비활성화 쪽은 직접 메시지를 보낸다.
    REQUIRE_FALSE(luil::win32::secondary_loses_activation(a.handle(), WA_ACTIVE, nullptr));
    REQUIRE(context.activation_dismissals == 0);
    const HWND popup { CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP
        , 0, 0, 1, 1, a.handle(), nullptr, GetModuleHandleW(nullptr), nullptr)
    };
    REQUIRE(popup != nullptr);
    SendMessageW(a.handle(), WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(popup));
    DestroyWindow(popup);
    REQUIRE(context.activation_dismissals == 0);
    SendMessageW(a.handle(), WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(b.handle()));
    REQUIRE_FALSE(luil::win32::secondary_loses_activation(b.handle(), WA_ACTIVE, a.handle()));
    REQUIRE(context.activation_dismissals == 1);
    SendMessageW(b.handle(), WM_ACTIVATE, WA_INACTIVE, 0);
    REQUIRE(context.activation_dismissals == 2);
}

TEST_CASE("Windows routes the painted and clear pixels of a layered popup", "[.screen][popup-alpha]")
{
    fake_surface_context context {};
    luil::win32::popup_surface underneath { context, u8"under", {} };
    const popup_test_window backing { underneath };
    luil::win32::popup_surface popup { context, u8"over", {} };
    const popup_test_window window { popup, true };
    REQUIRE(backing.handle() != nullptr);
    REQUIRE(window.handle() != nullptr);
    popup.set_cpu_presentation({ .layered = true, .click_through = true });
    std::u8string error {};
    REQUIRE(popup.create_renderer(luil::renderer_mode::cpu, {}, 200, 100, error));
    auto ink { std::make_unique<luil::panel_element>(luil::ui_element_id {}, luil::panel_config {}) };
    ink->arrange({ { 0, 0, 80, 80 }, 1 });
    luil::ui_popup source {};
    source.tree = std::make_shared<const luil::ui_tree>(std::move(ink));
    source.transparent = true;
    static_cast<void>(popup.adopt(source, { .drop_shadow = false, .line = false }));
    const UINT flags { SWP_NOACTIVATE | SWP_SHOWWINDOW };
    REQUIRE(SetWindowPos(backing.handle(), HWND_TOPMOST, 120, 120, 200, 100, flags));
    REQUIRE(SetWindowPos(window.handle(), HWND_TOPMOST, 120, 120, 200, 100, flags));
    REQUIRE(popup.render(error));
    REQUIRE(WindowFromPoint({ 135, 135 }) == window.handle());
    REQUIRE(WindowFromPoint({ 250, 135 }) == backing.handle());
}

TEST_CASE("A popup reports the final anchor-relative bounds once", "[win32][popup][placed]")
{
    fake_surface_context context {};
    luil::win32::popup_surface surface { context, u8"sample", {} };
    luil::ui_popup source {};
    source.placed = [](const luil::rect_f& bounds) { return luil::app_message { bounds }; };
    static_cast<void>(surface.adopt(source, {}));
    const luil::rect_f flipped { -120, 30, 120, 80 };
    const auto message { surface.report_placement(flipped) };
    REQUIRE(message.get<luil::rect_f>() != nullptr);
    REQUIRE(*message.get<luil::rect_f>() == flipped);
    static_cast<void>(surface.adopt(source, {}));
    REQUIRE(surface.report_placement(flipped).empty());
    REQUIRE_FALSE(surface.report_placement({ -120, 20, 120, 80 }).empty());
}

TEST_CASE("A secondary window adopts the caption and size limits of every frame", "[win32][window][caption]")
{
    // 캡션과 최소 크기는 창을 만들 때 한 번만 실렸다. 그 둘을 읽는 자리는 매번
    // 오는 OS 질문(비클라이언트 hit test·`WM_GETMINMAXINFO`)이라, 앱이 다음
    // frame에서 캡션을 바꾸면 그리기와 판정이 갈라섰다.
    fake_surface_context context {};
    luil::win32::secondary_surface surface { context, u8"tool" };

    luil::win32::ui_window source {};
    source.id = u8"tool";
    source.caption.title = u8"검사 결과";
    source.caption.buttons = { .minimize = true, .maximize = true, .close = true };
    source.minimum_width = 240.0f;
    source.minimum_height = 160.0f;
    source.tree = tool_tree(u8"first");

    // 창을 만들 때의 값이 실리고 첫 tree가 붙는다
    // (실물에서는 `create_secondary`가 이 순서로 한다).
    surface.set_caption(source.caption);
    surface.set_minimum_client_size(source.minimum_width, source.minimum_height);
    REQUIRE(surface.adopt(source));
    REQUIRE(surface.caption().title == u8"검사 결과");

    // 다음 frame이 캡션과 한계를 바꾼다.
    luil::win32::ui_window next { source };
    next.caption.title = u8"검사 결과 (2)";
    next.caption.buttons = { .minimize = false, .maximize = false, .close = true };
    next.caption.metrics.height = 28;
    next.minimum_width = 320.0f;
    next.minimum_height = 200.0f;
    next.tree = source.tree;

    // tree가 그대로라 다시 그릴 것은 없다 — 보이는 캡션은 앱이 tree에 담은
    // `caption_element`가 그리므로 픽셀이 같다. 그래도 값은 닿아야 한다.
    REQUIRE(surface.adopt(next) == false);
    REQUIRE(surface.caption().title == u8"검사 결과 (2)");
    REQUIRE(surface.caption().buttons.maximize == false);
    REQUIRE(surface.caption().buttons.minimize == false);
    // 비클라이언트 hit test가 이 치수로 캡션 자리를 판정한다.
    REQUIRE(surface.caption().metrics.height == 28);
    // `WM_GETMINMAXINFO`가 이 값으로 답한다.
    REQUIRE(surface.minimum_client_width() == 320.0f);
    REQUIRE(surface.minimum_client_height() == 200.0f);

    // tree가 바뀌면 다시 그리기가 필요하다고 보고한다.
    luil::win32::ui_window redrawn { next };
    redrawn.tree = tool_tree(u8"second");
    REQUIRE(surface.adopt(redrawn));
}

TEST_CASE("Caption activation is carried into the frame and repaints the window", "[win32][window][caption][desktop]")
{
    // OS의 활성 전환은 앞 창을 바꿀 수 있어야 서므로 `WM_NCACTIVATE`를 직접 주어 창의 처리만 본다.
    for (const bool secondary : { false, true })
    {
        DYNAMIC_SECTION("secondary=" << secondary)
        {
            fake_surface_context context {};
            test_caption_surface common { context };
            luil::win32::secondary_surface tool { context, u8"tool" };
            luil::win32::caption_surface& surface { secondary ? static_cast<luil::win32::caption_surface&>(tool) : common };
            const test_window window { surface, secondary };
            REQUIRE(window.handle() != nullptr);
            // 활성화 없이 보인 창에는 `WM_NCACTIVATE`가 오지 않는다. 그 창은 활성이 아니다.
            ShowWindow(window.handle(), SW_SHOWNOACTIVATE);
            REQUIRE(surface.window_active() == false);

            const auto activate = [&](const bool active) {
                const WPARAM word { active ? WPARAM { TRUE } : WPARAM { FALSE } };
                if (secondary)
                    SendMessageW(window.handle(), WM_NCACTIVATE, word, 0);
                else
                    static_cast<void>(surface.handle_caption_message(WM_NCACTIVATE, word, 0));
            };
            for (const bool active : { true, false, true })
            {
                ValidateRect(window.handle(), nullptr);
                activate(active);
                REQUIRE(surface.window_active() == active);
                REQUIRE(GetUpdateRect(window.handle(), nullptr, FALSE) != FALSE);
                // 같은 상태가 다시 와도 다시 그리지 않는다.
                ValidateRect(window.handle(), nullptr);
                activate(active);
                REQUIRE(GetUpdateRect(window.handle(), nullptr, FALSE) == FALSE);
                if (secondary == false)
                {
                    luil::frame_state state {};
                    common.prepare_frame(state);
                    REQUIRE(state.window_active == active);
                }
            }
        }
    }
}

TEST_CASE("Caption activation permits both transitions and preserves window metadata", "[win32][window][caption]")
{
    for (const bool secondary : { false, true })
        for (const bool full_buttons : { false, true })
        {
            DYNAMIC_SECTION("secondary=" << secondary << ", full buttons=" << full_buttons)
            {
                fake_surface_context context {};
                test_caption_surface common { context };
                luil::win32::secondary_surface tool { context, u8"tool" };
                luil::win32::caption_surface& surface { secondary ? static_cast<luil::win32::caption_surface&>(tool) : common };
                luil::caption_config caption {};
                caption.buttons = { .minimize = full_buttons, .maximize = full_buttons, .close = true };
                surface.set_caption(caption);
                const test_window window { surface, secondary };
                REQUIRE(window.handle() != nullptr);
                std::u8string error {};
                REQUIRE(luil::win32::caption_surface::remove_system_caption(window.handle(), error));
                const LONG_PTR style { GetWindowLongPtrW(window.handle(), GWL_STYLE) };
                const HICON icon { LoadIconW(nullptr, IDI_APPLICATION) };
                SendMessageW(window.handle(), WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
                REQUIRE(SetWindowTextW(window.handle(), L"updated"));

                for (const auto dpi : std::array<std::uint32_t, 3> { 96, 144, 192 })
                {
                    surface.set_dpi(dpi);
                    for (int repeat { 0 }; repeat < 4; ++repeat)
                        for (const WPARAM active : { WPARAM { FALSE }, WPARAM { TRUE } })
                        {
                            const auto handled { surface.handle_caption_message(WM_NCACTIVATE, active, reinterpret_cast<LPARAM>(window.handle())) };
                            REQUIRE(handled.has_value());
                            if (active == FALSE)
                                REQUIRE(*handled == TRUE);
                            if (secondary)
                                REQUIRE(SendMessageW(window.handle(), WM_NCACTIVATE, active, 0) == *handled);
                        }
                }
                REQUIRE(GetWindowLongPtrW(window.handle(), GWL_STYLE) == style);
                wchar_t title[32] {};
                REQUIRE(GetWindowTextW(window.handle(), title, 32) == 7);
                REQUIRE(std::wcscmp(title, L"updated") == 0);
                REQUIRE(reinterpret_cast<HICON>(SendMessageW(window.handle(), WM_GETICON, ICON_SMALL, 0)) == icon);
                REQUIRE(GetSystemMenu(window.handle(), FALSE) != nullptr);
                // 실제 창을 화면에 띄우지 않고 최소화 분기도 기본 처리와 비교한다.
                SetWindowLongPtrW(window.handle(), GWL_STYLE, style | WS_MINIMIZE);
                REQUIRE(IsIconic(window.handle()));
                for (const WPARAM active : { WPARAM { FALSE }, WPARAM { TRUE } })
                    REQUIRE(surface.handle_caption_message(WM_NCACTIVATE, active, 0) == DefWindowProcW(window.handle(), WM_NCACTIVATE, active, 0));
                SetWindowLongPtrW(window.handle(), GWL_STYLE, style);
                // 필요성이 확인되지 않은 그리기·제목·아이콘 메시지는 가로채지 않는다.
                REQUIRE(surface.handle_caption_message(WM_NCPAINT, 1, 0).has_value() == false);
                REQUIRE(surface.handle_caption_message(WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"next")).has_value() == false);
                REQUIRE(surface.handle_caption_message(WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon)).has_value() == false);
            }
        }
}

namespace {
    struct capture_close
    {
    };

    class capture_driver final : public luil::logic_driver
    {
    public:
        explicit capture_driver(const bool payload_drag)
        {
            auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"root" }) };
            root->arrange({ { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f });
            auto source { std::make_unique<tool_panel>(luil::ui_element_id { luil::application_element_kind(0), u8"source" }) };
            source->arrange({ { 10.0f, 10.0f, 100.0f, 40.0f }, 1.0f });
            source->set_action(luil::ui_trigger::left_click, [this](const luil::ui_action_context&) {
                ++clicks;
                return std::vector<luil::input_action> {};
            });
            if (payload_drag)
                source->set_drag_source(luil::drag_source {
                    [](const luil::ui_action_context&) {
                        luil::drag_payload payload {};
                        payload.dragged_owner = u8"file";
                        return payload;
                    },
                });
            else
            {
                luil::pointer_drag_target target {};
                target.start_distance = 8.0f;
                target.on_press = [this](const luil::ui_action_context&) {
                    ++drag_starts;
                    return std::vector<luil::input_action> {};
                };
                target.on_release = [this](const luil::ui_action_context& context, luil::drag_velocity) {
                    // 취소용 좌표가 보통 해제로 전달되면 Win32 경계에서 cancelled가 빠진 것이다.
                    // 마지막 자리와 수식 키 보존은 core test가 따로 검증한다.
                    if (context.x == -10000.0f || context.y == -10000.0f)
                        ++sentinel_releases;
                    ++drag_releases;
                    return std::vector<luil::input_action> {};
                };
                source->set_pointer_drag_target(std::move(target));
            }
            root->add_child(std::move(source));
            auto folder { std::make_unique<tool_panel>(luil::ui_element_id { luil::application_element_kind(0), u8"folder" }) };
            folder->arrange({ { 10.0f, 80.0f, 100.0f, 40.0f }, 1.0f });
            folder->set_drop_target(luil::drop_target {
                [](const luil::drag_payload&) { return true; },
                [this](const luil::drag_payload&, const luil::ui_action_context&) {
                    ++drops;
                    return std::vector<luil::input_action> {};
                },
            });
            root->add_child(std::move(folder));
            tree = std::make_shared<const luil::ui_tree>(std::move(root));
        }
        void handle(luil::app_message message) override
        {
            if (message.get<capture_close>() != nullptr)
                closed.store(true);
            if (message.get<int>() != nullptr)
                ++measurements;
        }
        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            auto frame { std::make_shared<luil::ui_frame>() };
            // 끌기는 주 tree가 아닌 이름 있는 보조 표면에 속한다.
            frame->windows.push_back(luil::ui_window { .id = u8"tool", .tree = tree });
            frame->style = style;
            return frame;
        }
        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { capture_close {} };
        }
        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }
        std::shared_ptr<const luil::ui_tree> tree {};
        // frame에 싣는 스타일이다. host를 세우기 전에 넣는다.
        std::shared_ptr<const luil::ui_style> style {};
        std::atomic<int> clicks { 0 };
        std::atomic<int> measurements { 0 };
        std::atomic<int> drops { 0 };
        std::atomic<int> drag_starts { 0 };
        std::atomic<int> drag_releases { 0 };
        std::atomic<int> sentinel_releases { 0 };
        std::atomic<bool> closed { false };
    };

    // 앞선 Win32 입력을 모두 처리한 뒤 UI thread가 카운터와 끌기 상태를 읽게 한다.
    class capture_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot& snapshot) override
        {
            dragging.store(snapshot.drag.has_value());
            ++fences;
            return {};
        }
        std::atomic<int> fences { 0 };
        std::atomic<bool> dragging { false };
    };

    void input_fence(luil::app_host& host, capture_policy& policy)
    {
        const int expected { policy.fences.load() + 1 };
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f5 });
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (policy.fences.load() < expected && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        REQUIRE(policy.fences.load() == expected);
        REQUIRE_FALSE(host.faulted());
    }
}

// 끌기의 판정은 UI thread와 input thread가 같은 함수에 묻는다. UI thread에서 던진 끌기를 input thread에도 물으면 worker가
// 멈춰 앱이 끝난다.
TEST_CASE("A drag whose verdict throws on the UI thread never reaches the input thread", "[win32][drop][exception-barrier]")
{
    const bool throws_on_entry { GENERATE(true, false) };
    CAPTURE(throws_on_entry);
    std::atomic<bool> throwing { throws_on_entry };
    std::atomic<int> input_calls { 0 };
    const std::thread::id owner { std::this_thread::get_id() };
    capture_driver driver { false };
    auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"root" }) };
    root->arrange({ { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f });
    auto folder { std::make_unique<tool_panel>(luil::ui_element_id { luil::application_element_kind(0), u8"folder" }) };
    folder->arrange({ { 10.0f, 80.0f, 100.0f, 40.0f }, 1.0f });
    folder->set_drop_target(luil::drop_target {
        [&throwing, &input_calls, owner](const luil::drag_payload&) {
            if (std::this_thread::get_id() != owner)
                ++input_calls;
            if (throwing.load())
                throw std::runtime_error { "accepts" };
            return true;
        },
        {},
    });
    root->add_child(std::move(folder));
    driver.tree = std::make_shared<const luil::ui_tree>(std::move(root));
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::secondary_surface surface { context, u8"tool" };
    REQUIRE(surface.set_tree(driver.tree));
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_frame() != nullptr);

    luil::win32::drop_target_host& drops { surface };
    const auto enter = [&drops] {
        return drops.file_drag_entered(30.0f, 90.0f, luil::win32::os_drag_data { { u8"C:\\a.txt" }, { u8"CF_HDROP" } });
    };
    if (throws_on_entry)
        REQUIRE_THROWS_AS(enter(), std::runtime_error);
    else
    {
        // 받는 끌기는 그대로 input thread에 닿는다.
        REQUIRE(enter());
        input_fence(host, policy);
        REQUIRE(policy.dragging.load());
        REQUIRE(input_calls.load() == 1);
        throwing.store(true);
        REQUIRE_THROWS_AS(drops.file_drag_moved(35.0f, 95.0f), std::runtime_error);
    }
    // OLE 창구가 던진 끌기를 거두는 차례다.
    drops.drop_failed();
    drops.file_drag_left();
    input_fence(host, policy);
    CHECK_FALSE(policy.dragging.load());
    CHECK(input_calls.load() == (throws_on_entry ? 0 : 1));
    host.shutdown();
}

TEST_CASE("A drop callback can remove its secondary window and let the next drag begin", "[win32][drop][drop-lifetime]")
{
    capture_driver driver { false };
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    auto surface { std::make_unique<luil::win32::secondary_surface>(context, u8"tool") };
    auto window { std::make_unique<test_window>(*surface, true) };
    REQUIRE(window->handle() != nullptr);
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_frame() != nullptr);
    REQUIRE(surface->set_tree(driver.tree));

    luil::win32::drop_target_host& drops { *surface };
    const luil::win32::os_drag_data drag { { u8"first.txt" }, { u8"CF_HDROP" } };
    REQUIRE(drops.file_drag_entered(30.0f, 90.0f, drag));
    input_fence(host, policy);
    REQUIRE(policy.dragging.load());

    // 놓는 순간의 tree는 표면만 쥔다. 입력 thread가 앞서 받은 tree에 기대어 수명이 늘어나지 않게 한다.
    std::weak_ptr<const luil::ui_tree> executing {};
    int calls { 0 };
    auto folder { std::make_unique<tool_panel>(luil::ui_element_id { luil::application_element_kind(0), u8"folder" }) };
    folder->arrange({ { 10.0f, 80.0f, 100.0f, 40.0f }, 1.0f });
    luil::drop_target accepting {};
    accepting.accepts = [](const luil::drag_payload&) { return true; };
    accepting.on_drop = [&](const luil::drag_payload&, const luil::ui_action_context&) -> std::vector<luil::input_action> {
        ++calls;
        // 앱이 모달을 띄울 때는 이미 앞 끌기의 강조가 걷혔다.
        input_fence(host, policy);
        REQUIRE_FALSE(policy.dragging.load());
        window.reset();
        surface.reset();
        CHECK_FALSE(executing.expired());
        // 모달에서 시작한 다음 끌기를 앞 놓기의 뒤늦은 떠남이 지우면 안 된다.
        host.post_raw_input(luil::file_drag_entered_event { 30.0f, 90.0f, { u8"next.txt" }, u8"tool" });
        return { luil::make_app_action(1) };
    };
    folder->set_drop_target(std::move(accepting));
    auto tree { std::make_shared<const luil::ui_tree>(std::move(folder)) };
    executing = tree;
    REQUIRE(surface->set_tree(std::move(tree)));
    REQUIRE(drops.file_drag_dropped(30.0f, 90.0f, drag, nullptr, 0));
    CHECK(calls == 1);
    CHECK(surface == nullptr);
    CHECK(executing.expired());
    CHECK(context.dispatched == 1);
    input_fence(host, policy);
    CHECK(policy.dragging.load());
    host.shutdown();
}

TEST_CASE("Secondary metrics recover after a throwing factory", "[win32][secondary-metrics]")
{
    capture_driver driver { false };
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::secondary_surface surface { context, u8"tool" };
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);
    int calls { 0 };
    luil::ui_window source { .id = u8"tool", .tree = driver.tree };
    source.metrics = [&](float, float, float) {
        if (++calls == 1)
            throw std::runtime_error("metrics");
        return luil::app_message { calls };
    };
    static_cast<void>(surface.adopt(source));
    const int previous_reports { context.reports };
    surface.post_metrics();
    REQUIRE(context.reports == previous_reports + 1);
    SendMessageW(window.handle(), WM_SIZE, SIZE_RESTORED, MAKELPARAM(200, 100));
    input_fence(host, policy);
    REQUIRE(driver.measurements.load() == 1);
    const RECT bounds { 0, 0, 400, 300 };
    SendMessageW(window.handle(), WM_DPICHANGED, MAKEWPARAM(144, 144), reinterpret_cast<LPARAM>(&bounds));
    input_fence(host, policy);
    REQUIRE(driver.measurements.load() >= 2);
    REQUIRE(context.reports == previous_reports + 1);
    host.shutdown();
}

namespace {
    // 창 쪽에서 부를 때 던질 앱의 함수다. input thread도 같은 함수를 부르므로 그쪽에서는 던지지 않는다.
    enum class text_failure
    {
        none,
        target,
        document,
        bounds,
        edit,
        composition
    };
    class text_failures
    {
    public:
        void at(const text_failure place) const
        {
            if (std::this_thread::get_id() != owner_ || failing != place)
                return;
            if (once)
                failing = text_failure::none;
            throw std::runtime_error { "text" };
        }
        mutable text_failure failing { text_failure::none };
        // 한 번 던지고 나면 다시 답한다.
        bool once { false };
        // 칸이 암호 칸이라고 답한다. input thread도 읽는다.
        std::atomic<bool> secret { false };

    private:
        std::thread::id owner_ { std::this_thread::get_id() };
    };

    // 글을 받는 앱 element다.
    class failing_field final : public luil::ui_element
    {
    public:
        explicit failing_field(const text_failures& failures)
            : ui_element { id() }
            , failures_ { failures }
        {
            set_tab_stop(true);
        }

        [[nodiscard]] static luil::ui_element_id id()
        {
            return { luil::application_element_kind(0), u8"field" };
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<luil::text_input_snapshot> text_input() const override
        {
            failures_.at(text_failure::document);
            return luil::text_input_snapshot { .text = u8"main", .caret = 4, .anchor = 4, .secret = failures_.secret.load() };
        }

        [[nodiscard]] std::optional<luil::rect_f> text_span_bounds(const luil::text_span_query&, const luil::text_measurer&) const override
        {
            failures_.at(text_failure::bounds);
            return luil::rect_f { 0.0f, 0.0f, 10.0f, 10.0f };
        }

    private:
        const text_failures& failures_;
    };

    class failing_text_policy final : public luil::interaction_policy
    {
    public:
        explicit failing_text_policy(const text_failures& failures)
            : failures_ { failures }
        {
        }

        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            failures_.at(text_failure::target);
            return kind == failing_field::id().kind ? std::optional { luil::text_input_target { 1 } } : std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request& request) const override
        {
            failures_.at(text_failure::edit);
            edits.push_back(request.text);
            return luil::app_message { request };
        }

        [[nodiscard]] luil::input_action make_text_composition_action(const luil::text_composition_event& event) const override
        {
            failures_.at(text_failure::composition);
            return luil::app_message { event };
        }

        mutable std::vector<std::u8string> edits {};

    private:
        const text_failures& failures_;
    };
}

// 입력기는 창 프로시저 밖에서도 표면에 묻고 알린다. 주 창·보조 창·도킹 표면이 같은 창구를 쓴다.
TEST_CASE("An app that throws under the text input bridge loses only that call", "[win32][tsf][exception-barrier]")
{
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct apartment
    {
        ~apartment()
        {
            CoUninitialize();
        }
    };
    const apartment cleanup {};
    text_failures failures {};
    capture_driver driver { false };
    auto field { std::make_unique<failing_field>(failures) };
    field->arrange({ { 0.0f, 0.0f, 200.0f, 40.0f }, 1.0f });
    driver.tree = std::make_shared<const luil::ui_tree>(std::move(field));
    failing_text_policy policy { failures };
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    context.input_policy = &policy;
    luil::win32::secondary_surface surface { context, u8"tool" };
    REQUIRE(surface.set_tree(driver.tree));
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    luil::key_pressed_event tab { luil::key_code::tab };
    tab.surface = u8"tool";
    host.post_raw_input(tab);
    while (host.acquire_interaction().focused_input != failing_field::id() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_interaction().focused_input == failing_field::id());

    luil::win32::surface_tsf_host bridge { context, surface };
    const luil::win32::shadow_document written { u8"main", 4u, 4u };
    REQUIRE(bridge.focused_text_target() == luil::text_input_target { 1 });
    REQUIRE(bridge.committed_document() == written);
    REQUIRE(bridge.text_screen_rect(written, 0, 4).has_value());

    // 물은 것 하나에 진단 하나를 남기고 비켜선 값으로 답한다.
    const auto reported = [&](const text_failure place, const std::u8string_view report, const auto& call) {
        failures.failing = place;
        const int before { context.reports };
        const bool stood_aside { call() };
        failures.failing = text_failure::none;
        return stood_aside && context.reports == before + 1 && context.last_report == report;
    };
    REQUIRE(reported(text_failure::target, u8"The text target policy threw an exception.", [&] { return bridge.focused_text_target().has_value() == false; }));
    // 글을 모르는 칸에는 쓰지도 않는다. 빈 글로 알고 받은 편집은 앱의 글을 모두 지운다.
    CHECK(reported(text_failure::document, u8"The focused text element threw an exception.", [&] {
        const luil::win32::shadow_document document { bridge.committed_document() };
        return document.read_failed && document.text.empty() && document.read_only && document.secret == false;
    }));
    // 암호 칸이었거나 한 번도 답하지 않은 칸은 암호 칸으로 다룬다.
    failures.secret.store(true);
    REQUIRE(bridge.committed_document().secret);
    CHECK(reported(text_failure::document, u8"The focused text element threw an exception.", [&] { return bridge.committed_document().secret; }));
    failures.secret.store(false);
    REQUIRE(bridge.committed_document() == written);
    const luil::win32::surface_tsf_host unasked { context, surface };
    CHECK(reported(text_failure::document, u8"The focused text element threw an exception.", [&] { return unasked.committed_document().secret; }));
    REQUIRE(reported(text_failure::bounds, u8"The focused text element threw an exception.", [&] { return bridge.text_rect(written, 0, 4).has_value() == false; }));
    REQUIRE(reported(text_failure::bounds, u8"The focused text element threw an exception.", [&] { return bridge.text_screen_rect(written, 0, 4).has_value() == false; }));
    REQUIRE(reported(text_failure::composition, u8"The text composition policy threw an exception.", [&] {
        bridge.post_composition({ .target = luil::text_input_target { 1 } });
        return context.dispatched == 0;
    }));
    REQUIRE(reported(text_failure::edit, u8"The text edit policy threw an exception.", [&] {
        bridge.post_edit({ .target = luil::text_input_target { 1 }, .text = u8"lost" });
        return context.dispatched == 0;
    }));

    // 암호 칸이 던지는 동안에도 창의 입력기는 떨어져 있다. 붙으면 암호가 조합 창에 서고 입력기에 넘어간다.
    if (const std::unique_ptr<luil::win32::tsf_input_session> attached { luil::win32::tsf_input_session::create(window.handle(), bridge) }; attached != nullptr)
    {
        const auto detached = [&window, &attached] {
            const HIMC ime { ImmGetContext(window.handle()) };
            if (ime != nullptr)
                ImmReleaseContext(window.handle(), ime);
            return ime == nullptr && attached->owns_tsf_focus() == false;
        };
        attached->set_window_focused(true);
        CHECK_FALSE(detached());
        failures.secret.store(true);
        attached->synchronize();
        CHECK(detached());
        failures.failing = text_failure::document;
        attached->synchronize();
        CHECK(detached());
        failures.failing = text_failure::none;
        attached->synchronize();
        CHECK(detached());
        failures.secret.store(false);
        attached->synchronize();
        CHECK_FALSE(detached());
    }

    std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, bridge) };
    if (session == nullptr)
    {
        host.shutdown();
        SKIP("Text Services Framework is not available on this machine.");
    }
    session->synchronize();
    // 조합을 확정한다.
    const auto commit = [&session] {
        luil::win32::start_session_composition_for_test(*session);
        session->commit_composition();
        return session->composing() == false;
    };
    // 편집을 버린 뒤에도 다음 확정은 앱에 닿는다.
    REQUIRE(reported(text_failure::edit, u8"The text edit policy threw an exception.", commit));
    REQUIRE(policy.edits.empty());
    for (std::size_t round { 1 }; round <= 3; ++round)
    {
        REQUIRE(commit());
        REQUIRE(policy.edits.size() == round);
        REQUIRE(policy.edits.back() == u8"main");
    }

    // 조합 중에 칸이 글을 답하지 못하면 조합을 버린다. 앱의 글을 빈 글로 덮지 않는다.
    luil::win32::start_session_composition_for_test(*session);
    failures.failing = text_failure::document;
    session->synchronize();
    failures.failing = text_failure::none;
    REQUIRE(session->composing() == false);
    REQUIRE(policy.edits.size() == 3u);
    session->synchronize();
    REQUIRE(commit());
    REQUIRE(policy.edits.size() == 4u);
    REQUIRE(policy.edits.back() == u8"main");

    // 암호 칸이 아니라고 답했던 칸이 한 번만 던지면 조합도 그 뒤의 확정도 온전하다.
    luil::win32::start_session_composition_for_test(*session);
    failures.once = true;
    failures.failing = text_failure::document;
    session->synchronize();
    failures.once = false;
    REQUIRE(failures.failing == text_failure::none);
    REQUIRE(session->composing());
    REQUIRE(policy.edits.size() == 4u);
    session->commit_composition();
    REQUIRE(session->composing() == false);
    REQUIRE(policy.edits.size() == 5u);
    REQUIRE(policy.edits.back() == u8"main");

    // 조합 중에 창이 사라져도 정상으로 끝난다.
    luil::win32::start_session_composition_for_test(*session);
    REQUIRE(reported(text_failure::edit, u8"The text edit policy threw an exception.", [&session] {
        session.reset();
        return true;
    }));
    REQUIRE(policy.edits.size() == 5u);
    host.shutdown();
}

TEST_CASE("Releasing over a popup scroll strip cancels the press and releases capture", "[win32][capture][popup]")
{
    capture_driver driver { false };
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_frame() != nullptr);
    luil::ui_popup source {};
    source.tree = driver.tree;
    REQUIRE(surface.adopt(source, {}));

    SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
    REQUIRE(GetCapture() == window.handle());
    SendMessageW(window.handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(30, 80));
    input_fence(host, policy);
    REQUIRE(driver.drag_starts.load() == 1);
    SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 90));
    input_fence(host, policy);
    REQUIRE(GetCapture() != window.handle());
    REQUIRE_FALSE(context.capture_active);
    REQUIRE(driver.drag_releases.load() == 1);
    REQUIRE(driver.clicks.load() == 0);
    REQUIRE(driver.drops.load() == 0);
    REQUIRE(driver.sentinel_releases.load() == 0);
    REQUIRE(host.acquire_interaction().pressed == luil::ui_element_id {});

    SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
    SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 30));
    input_fence(host, policy);
    REQUIRE(driver.clicks.load() == 1);
    host.shutdown();
}

TEST_CASE("ScrollIntoView keeps an item visible when its inner scroller is taller than the popup", "[win32][popup][uia][scroll]")
{
    fake_surface_context context {};
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    const luil::ui_element_id target { luil::application_element_kind(0), u8"first" };
    float delta { 0.0f };
    const auto adopt = [&](const float offset) {
        auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"root" }) };
        root->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
        luil::scroll_area_config config {};
        config.owner = u8"inner";
        config.content_height = 500.0f;
        config.scroll_offset = offset;
        // tree는 그대로 두고, 아래에서 앱이 메시지를 적용한 다음 frame을 따로 게시한다.
        config.scroll = [&](const float requested) {
            delta = requested;
            return luil::input_action {};
        };
        auto inner { std::make_unique<luil::scroll_area_element>(std::move(config)) };
        auto content { std::make_unique<luil::stack_element>(luil::ui_element_id { luil::ui_element_kind::root, u8"content" }, luil::stack_config {}) };
        content->add(std::make_unique<luil::text_button_element>(target, luil::text_button_config { .text = u8"first" }), 26.0f);
        inner->set_content(std::move(content));
        inner->arrange({ { 0.0f, 40.0f, 200.0f, 240.0f }, 1.0f });
        root->add_child(std::move(inner));
        luil::ui_popup popup {};
        popup.tree = std::make_shared<const luil::ui_tree>(std::move(root));
        static_cast<void>(surface.adopt(popup, {}));
        return popup.tree;
    };
    for (const float offset : { 0.0f, 100.0f })
    {
        // 처음부터 보이는 항목과 안쪽 창도 흘려야 하는 항목을 같은 구간으로 들인다.
        delta = 0.0f;
        static_cast<void>(adopt(offset));
        auto* const root { new luil::win32::uia_root_provider { surface } };
        auto* const provider { root->make_element_provider(target) };
        const HRESULT result { provider->ScrollIntoView() };
        provider->Release();
        root->Release();
        REQUIRE(result == S_OK);
        REQUIRE(delta == -offset);
        const auto tree { adopt(offset + delta) };
        const auto box { tree->find(target)->bounds() };
        const float client_y { box.y - static_cast<float>(surface.scroll_offset()) };
        REQUIRE(client_y >= 16.0f);
        REQUIRE(client_y + box.height <= 84.0f);
    }
}

TEST_CASE("A keyboard highlight on a stale hover item still scrolls into view", "[win32][popup]")
{
    fake_surface_context context {};
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    const luil::ui_element_id far_item { luil::ui_element_kind::menu_item, u8"far" };
    auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"tool" }) };
    auto item { std::make_unique<tool_panel>(far_item) };
    item->arrange({ { 0.0f, 200.0f, 200.0f, 26.0f }, 1.0f });
    root->add_child(std::move(item));
    root->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
    luil::ui_popup source {};
    source.tree = std::make_shared<const luil::ui_tree>(std::move(root));
    REQUIRE(surface.adopt(source, {}));

    // 포인터는 이 창 위에 없다. hovered만 낡은 채 남아 있어도 키보드 강조는 그 항목을 보여야 한다.
    luil::interaction_snapshot interaction {};
    interaction.menu_highlight = far_item;
    interaction.hovered = far_item;
    surface.follow_keyboard(interaction);
    REQUIRE(surface.scroll_offset() == 200 + 26 + 16 - 100);
}

TEST_CASE("A press where a spent scroll strip stood does not reach the item under it", "[win32][popup]")
{
    capture_driver driver { false };
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_frame() != nullptr);
    luil::ui_popup source {};
    source.tree = driver.tree;
    REQUIRE(surface.adopt(source, {}));

    // 아래 칸을 끝까지 연타한다 (내용 300, 창 100, 칸 16). 끝에 닿으면 칸이 사라진다.
    for (int press { 0 }; press < 13; ++press)
        SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 90));
    REQUIRE(surface.scroll_offset() == 200);
    // 칸이 없는 자리의 이어진 누름은 삼킨다. 누름이 tree에 가지 않아 눌린 요소가 없다.
    SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 90));
    REQUIRE(GetCapture() != window.handle());
    input_fence(host, policy);
    REQUIRE(host.acquire_interaction().pressed == luil::ui_element_id {});
    // 칸이 있던 자리 밖의 누름은 내용이 받는다.
    SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
    REQUIRE(GetCapture() == window.handle());
    SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 30));
    input_fence(host, policy);
    host.shutdown();
}

TEST_CASE("A wheel over a popup's inner scroller goes to the scroller until it reaches its end", "[win32][popup]")
{
    fake_surface_context context {};
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);

    bool at_end { false };
    const auto adopt = [&] {
        auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"tool" }) };
        auto inner { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::menu_item, u8"inner" }) };
        inner->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
        luil::scroll_source scroll {};
        scroll.scroll = [](float) { return luil::input_action {}; };
        scroll.at_end = at_end;
        inner->set_scroll_source(std::move(scroll));
        root->add_child(std::move(inner));
        root->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
        luil::ui_popup source {};
        source.tree = std::make_shared<const luil::ui_tree>(std::move(root));
        return surface.adopt(source, {});
    };
    static_cast<void>(adopt());

    POINT screen { 30, 30 };
    ClientToScreen(window.handle(), &screen);
    const LPARAM point { MAKELPARAM(screen.x, screen.y) };
    SendMessageW(window.handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), point);
    REQUIRE(surface.scroll_offset() == 0);

    at_end = true;
    static_cast<void>(adopt());
    SendMessageW(window.handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), point);
    REQUIRE(surface.scroll_offset() == 78);
}

TEST_CASE("A popup's wheel notch follows the row height of the style that draws it", "[win32][popup][tree-style]")
{
    const auto style_with_rows = [](const float height) {
        auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
        style->metrics.controls.menu_item_height = height;
        return std::shared_ptr<const luil::ui_style> { std::move(style) };
    };
    const auto frame_rows { style_with_rows(30.0f) };
    capture_driver driver { false };
    driver.style = frame_rows;
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_frame() != nullptr);

    // 흘릴 수 있는 길이(300 - 100)보다 짧은 한 칸으로 재야 끝에서 잘리지 않는다.
    const auto wheel_once = [&context](std::shared_ptr<const luil::ui_style> style) {
        luil::win32::popup_surface surface { context, u8"tool", {} };
        const popup_test_window window { surface };
        REQUIRE(window.handle() != nullptr);
        luil::ui_popup source {};
        source.tree = std::make_shared<const luil::ui_tree>(std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"tool" }), std::move(style));
        REQUIRE(surface.adopt(source, {}));
        SendMessageW(window.handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
        return surface.scroll_offset();
    };
    // popup tree의 스타일이 frame의 것보다 앞선다. 싣지 않은 tree는 frame의 것이다.
    REQUIRE(wheel_once(style_with_rows(40.0f)) == 120);
    REQUIRE(wheel_once({}) == 90);
    host.shutdown();
}

TEST_CASE("A surface draws with the line break and the floor color of its own tree's style", "[win32][window][tree-style]")
{
    struct line_break_scope
    {
        ~line_break_scope()
        {
            luil::set_single_line_break(luil::single_line_break::space);
        }
    } const restore {};
    constexpr luil::ui_color tree_window { luil::make_ui_color(1, 2, 3) };
    auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
    style->text.line_break = luil::single_line_break::symbol;
    style->dark.window_background = tree_window;
    style->light.window_background = tree_window;

    fake_surface_context context {};
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    const std::filesystem::path path { std::filesystem::temp_directory_path() / (L"luil-surface-style-" + std::to_wstring(GetCurrentProcessId()) + L".webp") };
    const auto draw = [&](std::shared_ptr<const luil::ui_style> own) {
        luil::ui_popup source {};
        source.tree = std::make_shared<const luil::ui_tree>(std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"tool" }), std::move(own));
        REQUIRE(surface.adopt(source, {}));
        luil::set_single_line_break(luil::single_line_break::paragraphs);
        std::u8string error {};
        REQUIRE(surface.capture(path.u8string(), error));
    };

    draw(style);
    REQUIRE(luil::single_line_break_mode() == luil::single_line_break::symbol);
    REQUIRE(context.surface_backgrounds.back() == std::pair<std::u8string, luil::ui_color> { u8"tool", tree_window });

    // 싣지 않은 tree는 앞 표면이 건 값을 물려받지 않는다.
    draw({});
    REQUIRE(luil::single_line_break_mode() == luil::default_ui_style().text.line_break);
    REQUIRE(context.surface_backgrounds.back().second != tree_window);
    std::error_code ignored {};
    std::filesystem::remove(path, ignored);
}

TEST_CASE("Popup scrolling notifies its owner when wheel movement or clamping moves anchors", "[win32][popup]")
{
    fake_surface_context context {};
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    SendMessageW(window.handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    REQUIRE(surface.scroll_offset() == 78);
    REQUIRE(context.scrolled_surfaces == std::vector<std::u8string> { u8"tool" });

    surface.set_viewport_height(400);
    REQUIRE(surface.scroll_offset() == 0);
    REQUIRE(context.scrolled_surfaces == std::vector<std::u8string> { u8"tool", u8"tool" });
}

TEST_CASE("Win32 mouse capture loss cancels the owning surface through the input pump", "[win32][capture][surface-input]")
{
    for (const bool payload_drag : { false, true })
    {
        DYNAMIC_SECTION("payload drag=" << payload_drag)
        {
            capture_driver driver { payload_drag };
            capture_policy policy {};
            luil::app_host host { {}, driver, &policy };
            fake_surface_context context {};
            context.input_host = &host;
            luil::win32::secondary_surface surface { context, u8"tool" };
            luil::win32::secondary_surface thief { context, u8"other" };
            const test_window window { surface, true };
            const test_window other { thief, true };
            REQUIRE(window.handle() != nullptr);
            REQUIRE(other.handle() != nullptr);
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            REQUIRE(host.acquire_frame() != nullptr);

            // DOWN/MOVE만 보낸다. SetCapture가 이전 HWND에 WM_CAPTURECHANGED를
            // 동기 전달하게 하여 실제 캡처 상실 경로를 검증한다.
            SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
            REQUIRE(GetCapture() == window.handle());
            REQUIRE(context.capture_active);
            SendMessageW(window.handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(30, 100));
            input_fence(host, policy);
            if (payload_drag)
                REQUIRE(policy.dragging.load());
            else
                REQUIRE(driver.drag_starts.load() == 1);

            REQUIRE(SetCapture(other.handle()) == window.handle());
            REQUIRE(GetCapture() == other.handle());
            REQUIRE_FALSE(context.capture_active);
            REQUIRE(context.canceled_surfaces == std::vector<std::u8string> { u8"tool" });
            input_fence(host, policy);
            REQUIRE_FALSE(policy.dragging.load());
            REQUIRE(driver.drops.load() == 0);
            REQUIRE(driver.clicks.load() == 0);
            REQUIRE(driver.sentinel_releases.load() == 0);
            if (payload_drag == false)
                REQUIRE(driver.drag_releases.load() == 1);

            // 빼앗은 캡처를 풀고, 놓기를 받는 폴더 위에 뒤늦은 UP을 보낸다.
            REQUIRE(ReleaseCapture());
            SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 100));
            input_fence(host, policy);
            REQUIRE(driver.drops.load() == 0);
            REQUIRE(context.canceled_surfaces.size() == 1u);
            if (payload_drag == false)
                REQUIRE(driver.drag_releases.load() == 1);

            // 다음 보통 클릭이 캡처를 풀 때 중첩되는 WM_CAPTURECHANGED는
            // 클릭을 취소하거나 해제를 하나 더 보내면 안 된다.
            SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
            REQUIRE(GetCapture() == window.handle());
            SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 30));
            REQUIRE(GetCapture() == nullptr);
            input_fence(host, policy);
            REQUIRE(driver.clicks.load() == 1);
            REQUIRE(driver.drops.load() == 0);
            REQUIRE(context.canceled_surfaces.size() == 1u);
            if (payload_drag == false)
                REQUIRE(driver.drag_releases.load() == 1);
            if (payload_drag)
            {
                // 같은 Win32 경로에서 정상 끌어 놓기는 여전히 실행되어야 한다.
                SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
                SendMessageW(window.handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(30, 100));
                input_fence(host, policy);
                REQUIRE(policy.dragging.load());
                SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 100));
                input_fence(host, policy);
                REQUIRE(driver.drops.load() == 1);
                REQUIRE_FALSE(policy.dragging.load());
                REQUIRE(context.canceled_surfaces.size() == 1u);
            }
            host.shutdown();
        }
    }
}

namespace {
    // 표면을 덮은 행 하나가 받은 클릭을 단추마다 센다.
    class button_click_driver final : public luil::logic_driver
    {
    public:
        explicit button_click_driver(const bool popup)
            : popup_ { popup }
        {
            auto root { std::make_unique<tool_panel>(luil::ui_element_id { luil::ui_element_kind::root, u8"root" }) };
            root->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
            auto row { std::make_unique<tool_panel>(luil::ui_element_id { luil::application_element_kind(0), u8"row" }) };
            row->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
            const auto count = [](std::atomic<int>& clicks) {
                return [&clicks](const luil::ui_action_context&) {
                    ++clicks;
                    return std::vector<luil::input_action> {};
                };
            };
            row->set_action(luil::ui_trigger::left_click, count(left));
            row->set_action(luil::ui_trigger::right_click, count(right));
            row->set_action(luil::ui_trigger::middle_click, count(middle));
            root->add_child(std::move(row));
            tree = std::make_shared<const luil::ui_tree>(std::move(root));
        }

        void handle(luil::app_message message) override
        {
            if (message.get<capture_close>() != nullptr)
                closed_.store(true);
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            auto frame { std::make_shared<luil::ui_frame>() };
            if (popup_)
                frame->popups.push_back(luil::ui_popup { .id = u8"tool", .width = 200.0f, .height = 300.0f, .tree = tree });
            else
                frame->windows.push_back(luil::ui_window { .id = u8"tool", .tree = tree });
            return frame;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { capture_close {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed_.load();
        }

        std::shared_ptr<const luil::ui_tree> tree {};
        std::atomic<int> left { 0 };
        std::atomic<int> right { 0 };
        std::atomic<int> middle { 0 };

    private:
        bool popup_ { false };
        std::atomic<bool> closed_ { false };
    };

    void wait_for_frame(luil::app_host& host)
    {
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        REQUIRE(host.acquire_frame() != nullptr);
    }
}

TEST_CASE("Losing the mouse capture ends the press of whichever button held it", "[win32][capture][surface-input]")
{
    struct held_button
    {
        const char* name { "" };
        UINT down { 0 };
        UINT up { 0 };
        WPARAM key { 0 };
    };
    enum class next_input
    {
        late_release,
        touch_tap,
        mouse_click,
    };
    const auto button {
        GENERATE(held_button { "left", WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON }
            , held_button { "right", WM_RBUTTONDOWN, WM_RBUTTONUP, MK_RBUTTON }
            , held_button { "middle", WM_MBUTTONDOWN, WM_MBUTTONUP, MK_MBUTTON }
        ),
    };
    const auto next { GENERATE(next_input::late_release, next_input::touch_tap, next_input::mouse_click) };
    CAPTURE(button.name, static_cast<int>(next));

    button_click_driver driver { false };
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::secondary_surface surface { context, u8"tool" };
    luil::win32::secondary_surface thief { context, u8"other" };
    const test_window window { surface, true };
    const test_window other { thief, true };
    REQUIRE(window.handle() != nullptr);
    REQUIRE(other.handle() != nullptr);
    wait_for_frame(host);

    SendMessageW(window.handle(), button.down, button.key, MAKELPARAM(30, 60));
    REQUIRE(GetCapture() == window.handle());
    REQUIRE(SetCapture(other.handle()) == window.handle());
    REQUIRE(ReleaseCapture());
    REQUIRE(context.canceled_surfaces == std::vector<std::u8string> { u8"tool" });
    input_fence(host, policy);

    switch (next)
    {
    case next_input::late_release:
        // 캡처를 잃은 뒤 같은 자리에서 뗀 것은 클릭이 아니다.
        SendMessageW(window.handle(), button.up, 0, MAKELPARAM(30, 60));
        break;
    case next_input::touch_tap: {
        const auto now { std::chrono::steady_clock::now() };
        luil::pointer_pressed_event down { 60.0f, 60.0f, luil::pointer_button::left, now };
        down.device = luil::pointer_device::touch;
        down.pointer_id = 7;
        down.surface = u8"tool";
        luil::pointer_released_event up { 60.0f, 60.0f, luil::pointer_button::left, now + std::chrono::milliseconds { 20 } };
        up.device = luil::pointer_device::touch;
        up.pointer_id = 7;
        up.surface = u8"tool";
        host.post_raw_input(down);
        host.post_raw_input(up);
        break;
    }
    case next_input::mouse_click:
        SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 60));
        SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 60));
        break;
    }
    input_fence(host, policy);
    CHECK(driver.left.load() == (next == next_input::late_release ? 0 : 1));
    CHECK(driver.right.load() == 0);
    CHECK(driver.middle.load() == 0);
    CHECK(context.canceled_surfaces.size() == 1u);
    host.shutdown();
}

TEST_CASE("Releasing one button over a popup scroll strip leaves the other held button its click", "[win32][capture][popup]")
{
    button_click_driver driver { true };
    capture_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::popup_surface surface { context, u8"tool", {} };
    const popup_test_window window { surface };
    REQUIRE(window.handle() != nullptr);
    wait_for_frame(host);
    luil::ui_popup source {};
    source.tree = driver.tree;
    REQUIRE(surface.adopt(source, {}));

    // y 90은 아래쪽 흘리기 칸이고 30은 행이다.
    SECTION("the left button over the strip, the right button over the row")
    {
        SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
        SendMessageW(window.handle(), WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, MAKELPARAM(30, 30));
        SendMessageW(window.handle(), WM_LBUTTONUP, MK_RBUTTON, MAKELPARAM(30, 90));
        SendMessageW(window.handle(), WM_RBUTTONUP, 0, MAKELPARAM(30, 30));
        input_fence(host, policy);
        CHECK(driver.left.load() == 0);
        CHECK(driver.right.load() == 1);
        CHECK(driver.middle.load() == 0);
    }
    SECTION("the middle button over the strip, the left button over the row")
    {
        SendMessageW(window.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
        SendMessageW(window.handle(), WM_MBUTTONDOWN, MK_LBUTTON | MK_MBUTTON, MAKELPARAM(30, 30));
        SendMessageW(window.handle(), WM_MBUTTONUP, MK_LBUTTON, MAKELPARAM(30, 90));
        SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(30, 30));
        input_fence(host, policy);
        CHECK(driver.left.load() == 1);
        CHECK(driver.right.load() == 0);
        CHECK(driver.middle.load() == 0);
    }
    host.shutdown();
}

TEST_CASE("A screen anchor puts the grabbed client point on the drop point", "[win32][window]")
{
    // 끌어 낸 탭을 놓은 화면 점에 그 탭이 오게 새 창을 놓는다. 논리 점은 그 점이 있는 모니터의 배율로 곱한다.
    luil::window_screen_anchor anchor {};
    anchor.screen = luil::screen_point { 1000, 500 };
    anchor.client_x = 80.0f;
    anchor.client_y = 18.0f;

    SECTION("100%")
    {
        const RECT bounds { luil::win32::anchored_client_bounds(anchor, 600.0f, 400.0f, 96) };
        REQUIRE(bounds.left == 920);
        REQUIRE(bounds.top == 482);
        REQUIRE(bounds.right - bounds.left == 600);
        REQUIRE(bounds.bottom - bounds.top == 400);
    }

    SECTION("150%")
    {
        const RECT bounds { luil::win32::anchored_client_bounds(anchor, 600.0f, 400.0f, 144) };
        REQUIRE(bounds.left == 880);
        REQUIRE(bounds.top == 473);
        REQUIRE(bounds.right - bounds.left == 900);
        REQUIRE(bounds.bottom - bounds.top == 600);
    }

    SECTION("왼쪽 모니터의 음수 좌표")
    {
        anchor.screen = luil::screen_point { -1500, -200 };
        const RECT bounds { luil::win32::anchored_client_bounds(anchor, 600.0f, 400.0f, 192) };
        REQUIRE(bounds.left == -1660);
        REQUIRE(bounds.top == -236);
    }
}

TEST_CASE("An independent window stands on the taskbar by itself", "[win32][window]")
{
    REQUIRE((luil::win32::secondary_extended_style(true) & WS_EX_APPWINDOW) != 0);
    REQUIRE(luil::win32::secondary_extended_style(false) == 0);
}

TEST_CASE("A Win32 placement becomes the placement the app stores", "[win32][window]")
{
    WINDOWPLACEMENT recorded {};
    recorded.length = sizeof(recorded);
    recorded.rcNormalPosition = RECT { 100, 50, 900, 650 };

    SECTION("통상")
    {
        recorded.showCmd = SW_SHOWNORMAL;
        const luil::window_placement value { luil::win32::placement_from(recorded) };
        REQUIRE(value == luil::window_placement { 100, 50, 800, 600, false, false });
    }

    SECTION("최대화도 복원 사각형을 싣는다")
    {
        recorded.showCmd = SW_SHOWMAXIMIZED;
        const luil::window_placement value { luil::win32::placement_from(recorded) };
        REQUIRE(value == luil::window_placement { 100, 50, 800, 600, true, false });
    }

    SECTION("최대화로 돌아갈 최소화는 최대화다")
    {
        recorded.showCmd = SW_SHOWMINIMIZED;
        recorded.flags = WPF_RESTORETOMAXIMIZED;
        REQUIRE(luil::win32::placement_from(recorded).maximized);
        recorded.flags = 0;
        REQUIRE(luil::win32::placement_from(recorded).maximized == false);
    }
}

namespace {
    struct placement_seen
    {
        luil::window_placement value {};
    };

    struct placement_close
    {
    };

    // 앞서 게시한 배치가 모두 처리됐다는 표식이다. 앱 메시지는 게시한 차례대로 처리된다.
    struct placement_marker
    {
    };

    // 보조 창이 알린 배치를 받아 적는 logic이다.
    class placement_driver final : public luil::logic_driver
    {
    public:
        void handle(luil::app_message message) override
        {
            if (const auto* const seen { message.get<placement_seen>() }; seen != nullptr)
            {
                last = seen->value;
                ++reports;
            }
            if (message.get<placement_marker>() != nullptr)
                ++markers;
            if (message.get<placement_close>() != nullptr)
                closed.store(true);
        }
        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            return std::make_shared<luil::ui_frame>();
        }
        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { placement_close {} };
        }
        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }
        std::atomic<int> reports { 0 };
        std::atomic<int> markers { 0 };
        luil::window_placement last {};
        std::atomic<bool> closed { false };
    };
}

TEST_CASE("A secondary window reports its placement when moving ends and when it maximizes", "[win32][window][desktop]")
{
    placement_driver driver {};
    luil::app_host host { {}, driver, nullptr };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::secondary_surface surface { context, u8"document" };

    luil::win32::ui_window source {};
    source.id = u8"document";
    source.tree = tool_tree(u8"document");
    source.placement = [](const luil::window_placement& value) { return luil::app_message { placement_seen { value } }; };
    REQUIRE(surface.adopt(source));
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);

    ShowWindow(window.handle(), SW_SHOWNOACTIVATE);
    surface.track_placement(true);
    const auto dispatch_signals = [&window] {
        MSG message {};
        constexpr UINT signal { luil::win32::placement_changed_message };
        while (PeekMessageW(&message, window.handle(), signal, signal, PM_REMOVE))
            DispatchMessageW(&message);
    };
    const auto wait_for = [&driver, &dispatch_signals](const int count) {
        dispatch_signals();
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (driver.reports.load() < count && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        REQUIRE(driver.reports.load() == count);
    };

    // 이동·크기 조절의 끝이다. 보이는 창의 실제 사각형이 그대로 실린다.
    SendMessageW(window.handle(), WM_EXITSIZEMOVE, 0, 0);
    wait_for(1);
    REQUIRE(driver.last.width == 400);
    REQUIRE(driver.last.height == 300);
    REQUIRE(driver.last.maximized == false);
    REQUIRE(driver.last.fullscreen == false);

    // 크기를 끄는 동안의 `SIZE_RESTORED`는 전환이 아니다.
    SendMessageW(window.handle(), WM_SIZE, SIZE_RESTORED, MAKELPARAM(400, 300));
    SendMessageW(window.handle(), WM_EXITSIZEMOVE, 0, 0);
    wait_for(2);

    // 최대화 전환은 끝을 기다리지 않고 알린다 (값은 그 순간 Win32가 기록한 배치다).
    SendMessageW(window.handle(), WM_SIZE, SIZE_MAXIMIZED, MAKELPARAM(400, 300));
    wait_for(3);

    // 알릴 곳을 떼면 아무것도 오지 않는다.
    source.placement = nullptr;
    static_cast<void>(surface.adopt(source));
    surface.post_placement();
    SendMessageW(window.handle(), WM_EXITSIZEMOVE, 0, 0);
    dispatch_signals();
    host.post_app_message(luil::app_message { placement_marker {} });
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (driver.markers.load() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(driver.markers.load() == 1);
    REQUIRE(driver.reports.load() == 3);
    host.shutdown();
}

namespace {
    // 보조 창 하나에 메뉴 tree를 싣는 logic이다.
    class menu_driver final : public luil::logic_driver
    {
    public:
        void handle(luil::app_message) override
        {
        }
        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            auto frame { std::make_shared<luil::ui_frame>() };
            frame->windows.push_back(luil::ui_window { .id = u8"tool", .tree = tree });
            return frame;
        }
        [[nodiscard]] luil::app_message make_close_message() override
        {
            closed.store(true);
            return luil::app_message { capture_close {} };
        }
        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }
        std::shared_ptr<const luil::ui_tree> tree {};
        std::atomic<bool> closed { false };
    };

    class menu_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::menu_kinds> menu() const override
        {
            return luil::menu_kinds { luil::ui_element_kind::menu, luil::ui_element_kind::menu_item };
        }
    };
}

TEST_CASE("A surface answers the highlighted menu item as its focus and other surfaces keep their own", "[win32][uia][menu]")
{
    luil::menu_config config {};
    config.items = { { .key = u8"new", .label = u8"New" }, { .key = u8"open", .label = u8"Open" } };
    menu_driver driver {};
    driver.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 160.0f, 80.0f }, 1.0f));
    menu_policy policy {};
    luil::app_host host { {}, driver, &policy };
    fake_surface_context context {};
    context.input_host = &host;
    luil::win32::secondary_surface surface { context, u8"tool" };
    REQUIRE(surface.set_tree(driver.tree));
    const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
    while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_frame() != nullptr);

    const luil::ui_element_id first { luil::ui_element_kind::menu_item, u8"new" };
    luil::key_pressed_event down { luil::key_code::arrow_down };
    down.surface = u8"tool";
    host.post_raw_input(down);
    while (host.acquire_interaction().menu_highlight != first && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    REQUIRE(host.acquire_interaction().menu_highlight == first);

    const luil::win32::uia_surface_host& highlighted { surface };
    REQUIRE(highlighted.accessibility_focus() == first);
    // 같은 tree를 든 다른 표면은 남의 강조를 자기 초점으로 답하지 않는다.
    luil::win32::secondary_surface elsewhere { context, u8"other" };
    REQUIRE(elsewhere.set_tree(driver.tree));
    const luil::win32::uia_surface_host& quiet { elsewhere };
    REQUIRE(quiet.accessibility_focus() == luil::ui_element_id {});
    host.shutdown();
}

TEST_CASE("A frame border is the divider laid over the window background", "[win32][window][frame-theme]")
{
    luil::ui_color_palette palette {};
    palette.window_background = luil::make_ui_color(200, 100, 0);
    palette.divider = luil::make_ui_color(0, 0, 0, 51);
    const auto light { luil::win32::window_frame_theme_of(palette) };
    REQUIRE(light.dark == false);
    REQUIRE(light.border == RGB(160, 80, 0));

    palette.window_background = luil::make_ui_color(20, 20, 20);
    palette.divider = luil::make_ui_color(70, 70, 70);
    const auto dark { luil::win32::window_frame_theme_of(palette) };
    REQUIRE(dark.dark);
    REQUIRE(dark.border == RGB(70, 70, 70));
}

TEST_CASE("A secondary window without a backdrop follows the theme like the main window", "[win32][window][frame-theme]")
{
    fake_surface_context context {};
    luil::win32::secondary_surface surface { context, u8"tool" };
    const test_window window { surface, true };
    REQUIRE(window.handle() != nullptr);
    std::u8string error {};
    REQUIRE(surface.create_renderer(luil::renderer_mode::cpu, {}, 200, 100, error));
    REQUIRE(surface.set_tree(tool_tree(u8"themed")));
    REQUIRE(surface.applied_frame_theme().has_value() == false);

    const auto expected = [](const luil::color_theme theme) {
        luil::frame_state state {};
        state.theme = theme;
        return luil::win32::window_frame_theme_of(luil::frame_palette(state));
    };
    REQUIRE(expected(luil::color_theme::dark) != expected(luil::color_theme::light));

    // 테마를 바꾸면 다음에 그리는 frame이 다시 건다.
    for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light, luil::color_theme::dark })
    {
        context.theme = theme;
        SendMessageW(window.handle(), WM_PAINT, 0, 0);
        REQUIRE(surface.applied_frame_theme() == expected(theme));
    }
    REQUIRE(surface.applied_frame_theme()->dark);

    // 고대비는 OS의 색이라 건 것을 거둔다.
    context.theme = luil::color_theme::high_contrast;
    SendMessageW(window.handle(), WM_PAINT, 0, 0);
    REQUIRE(surface.applied_frame_theme().has_value() == false);
    REQUIRE(context.render_failures.empty());
}
