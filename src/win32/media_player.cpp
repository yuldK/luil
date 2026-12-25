#include "luil/win32/media_player.h"

#include "text/library_text.h"
#include "win32/media_player_events.h"
#include "win32/utf8.h"
#include <windows.h>
#include <mfplay.h>
#include <mfapi.h>
#include <mferror.h>
#include <propvarutil.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <mutex>
#include <optional>
#include <utility>

namespace luil::win32 {
    namespace {
        [[nodiscard]] std::optional<ULONG_PTR> generation_of(IMFPMediaItem* const item) noexcept
        {
            ULONG_PTR generation {};
            if (item == nullptr || FAILED(item->GetUserData(&generation)))
                return std::nullopt;
            return generation;
        }
    }

    bool media_event_outdated(const MFP_EVENT_HEADER& header, const ULONG_PTR generation, const bool opening) noexcept
    {
        const auto differs = [generation](IMFPMediaItem* const item, const bool without_item) {
            const std::optional<ULONG_PTR> source { generation_of(item) };
            return source.has_value() ? *source != generation : without_item;
        };
        switch (header.eEventType)
        {
        case MFP_EVENT_TYPE_MEDIAITEM_CREATED:
            return reinterpret_cast<const MFP_MEDIAITEM_CREATED_EVENT&>(header).dwUserData != generation;
        case MFP_EVENT_TYPE_MEDIAITEM_SET:
            // 실패는 항목 없이도 알린다. 버리면 여는 중에 멈춘 채 남는다.
            return differs(reinterpret_cast<const MFP_MEDIAITEM_SET_EVENT&>(header).pMediaItem, SUCCEEDED(header.hrEvent));
        case MFP_EVENT_TYPE_PLAY:
            return differs(reinterpret_cast<const MFP_PLAY_EVENT&>(header).pMediaItem, opening);
        case MFP_EVENT_TYPE_PAUSE:
            return differs(reinterpret_cast<const MFP_PAUSE_EVENT&>(header).pMediaItem, opening);
        case MFP_EVENT_TYPE_STOP:
            return differs(reinterpret_cast<const MFP_STOP_EVENT&>(header).pMediaItem, opening);
        case MFP_EVENT_TYPE_PLAYBACK_ENDED:
            return differs(reinterpret_cast<const MFP_PLAYBACK_ENDED_EVENT&>(header).pMediaItem, opening);
        case MFP_EVENT_TYPE_MEDIAITEM_CLEARED:
            return true;
        default:
            return false;
        }
    }

    namespace {
        using Microsoft::WRL::ComPtr;
        using library_text::key;

        // OS 호출이 실패한 까닭이다. `message`는 `{code}` 자리가 있는 문구다.
        [[nodiscard]] std::u8string failure_text(const key message, const HRESULT value)
        {
            char code[16] {};
            (void)std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(value));
            const std::u8string hex { code, code + std::char_traits<char>::length(code) };
            return library_text::format(library_strings(), message, std::array { string_argument { u8"code", hex } });
        }

        bool result(const HRESULT value, const key message, std::u8string& error)
        {
            if (SUCCEEDED(value))
                return true;
            error = failure_text(message, value);
            return false;
        }

        // OS를 부르기 전에 거절한 까닭이다. 코드가 없다. 늘 거짓이다.
        bool refuse(const key message, std::u8string& error)
        {
            error = library_text::text(library_strings(), message);
            return false;
        }

        [[nodiscard]] HRESULT set_position(IMFPMediaPlayer& player, const std::chrono::milliseconds position)
        {
            PROPVARIANT value {};
            value.vt = VT_I8;
            value.hVal.QuadPart = position.count() * 10000;
            return player.SetPosition(MFP_POSITIONTYPE_100NS, &value);
        }

        struct media_callbacks
        {
            std::recursive_mutex gate {};
            std::function<void(media_event)> deliver {};
            // 마지막 `open`의 번호다. `gate`가 상태와 함께 지킨다.
            ULONG_PTR generation { 0 };
            media_state state { media_state::empty };
            // `failed`의 까닭이다. `gate`가 상태와 함께 지키고, 다음 `open`이 지운다.
            std::u8string error {};
            long native_error { 0 };
            bool stopped { false };
        };

        // `callbacks.gate`를 쥐고 부른다.
        media_event read_snapshot(IMFPMediaPlayer* const player, const media_callbacks& callbacks)
        {
            media_event event { .state = callbacks.state };
            if (callbacks.state == media_state::failed)
            {
                event.error = callbacks.error;
                event.native_error = callbacks.native_error;
            }

            PROPVARIANT value {};
            if (SUCCEEDED(player->GetPosition(MFP_POSITIONTYPE_100NS, &value)))
            {
                if (value.vt == VT_I8)
                    event.position = std::chrono::milliseconds { value.hVal.QuadPart / 10000 };
                (void)PropVariantClear(&value);
            }
            if (SUCCEEDED(player->GetDuration(MFP_POSITIONTYPE_100NS, &value)))
            {
                // GetDuration은 VT_UI8로 답한다(GetPosition은 VT_I8). 한쪽만 읽으면 길이가 늘 0이다.
                if (value.vt == VT_UI8)
                    event.duration = std::chrono::milliseconds { static_cast<std::int64_t>(value.uhVal.QuadPart / 10000) };
                else if (value.vt == VT_I8)
                    event.duration = std::chrono::milliseconds { value.hVal.QuadPart / 10000 };
                (void)PropVariantClear(&value);
            }
            return event;
        }

        class media_callback final : public IMFPMediaPlayerCallback
        {
        public:
            explicit media_callback(std::shared_ptr<media_callbacks> state) : state_ { std::move(state) }
            {
            }
            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
            {
                if (object == nullptr)
                    return E_POINTER;
                *object = nullptr;
                if (iid != __uuidof(IUnknown) && iid != __uuidof(IMFPMediaPlayerCallback))
                    return E_NOINTERFACE;
                *object = static_cast<IMFPMediaPlayerCallback*>(this);
                AddRef();
                return S_OK;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
            ULONG STDMETHODCALLTYPE Release() override
            {
                const auto count { --references_ };
                if (count == 0)
                    delete this;
                return count;
            }
            void STDMETHODCALLTYPE OnMediaPlayerEvent(MFP_EVENT_HEADER* header) override
            {
                const std::scoped_lock lock { state_->gate };
                if (state_->stopped || header == nullptr)
                    return;
                if (media_event_outdated(*header, state_->generation, state_->state == media_state::opening))
                    return;
                HRESULT status { header->hrEvent };
                if (header->eEventType == MFP_EVENT_TYPE_MEDIAITEM_CREATED)
                {
                    const auto* created { reinterpret_cast<MFP_MEDIAITEM_CREATED_EVENT*>(header) };
                    if (SUCCEEDED(status))
                        status = header->pMediaPlayer->SetMediaItem(created->pMediaItem);
                    if (SUCCEEDED(status))
                        return;
                }
                if (FAILED(status))
                {
                    state_->state = media_state::failed;
                    state_->native_error = status;
                    state_->error.clear();
                }
                else
                    switch (header->eEventType)
                    {
                    case MFP_EVENT_TYPE_MEDIAITEM_SET: state_->state = media_state::ready; break;
                    case MFP_EVENT_TYPE_PLAY: state_->state = media_state::playing; break;
                    case MFP_EVENT_TYPE_PAUSE: state_->state = media_state::paused; break;
                    case MFP_EVENT_TYPE_STOP: state_->state = media_state::stopped; break;
                    case MFP_EVENT_TYPE_PLAYBACK_ENDED: state_->state = media_state::ended; break;
                    default: return;
                    }
                try
                {
                    if (FAILED(status))
                        state_->error = failure_text(key::video_error_read_media, status);
                    auto event { read_snapshot(header->pMediaPlayer, *state_) };
                    if (state_->deliver != nullptr)
                        state_->deliver(std::move(event));
                }
                catch (...)
                {
                }
            }

        private:
            std::atomic<ULONG> references_ { 1 };
            std::shared_ptr<media_callbacks> state_ {};
        };
    }

    struct media_player::engine
    {
        ComPtr<IMFPMediaPlayer> player {};
        std::shared_ptr<media_callbacks> callbacks { std::make_shared<media_callbacks>() };
        HWND window { nullptr };
        DWORD thread { GetCurrentThreadId() };
        static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
        {
            auto* self { reinterpret_cast<engine*>(GetWindowLongPtrW(window, GWLP_USERDATA)) };
            if (message == WM_NCCREATE)
            {
                self = static_cast<engine*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
                (void)SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            }
            if (message == WM_PAINT)
            {
                PAINTSTRUCT paint {};
                const HDC dc { BeginPaint(window, &paint) };
                (void)FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                (void)EndPaint(window, &paint);
                if (self != nullptr && self->player != nullptr)
                    (void)self->player->UpdateVideo();
                return 0;
            }
            if (message == WM_SIZE && self != nullptr && self->player != nullptr)
                (void)self->player->UpdateVideo();
            if (message == WM_ERASEBKGND)
                return 1;
            if (message == WM_NCDESTROY)
                (void)SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            return DefWindowProcW(window, message, wparam, lparam);
        }
    };

    media_player::media_player(std::unique_ptr<engine> engine) : engine_ { std::move(engine) }
    {
    }

    media_player::~media_player()
    {
        stop();
    }

    std::unique_ptr<media_player> media_player::create(media_player_config config, std::u8string& error)
    {
        auto engine { std::make_unique<media_player::engine>() };
        engine->callbacks->deliver = std::move(config.deliver);
        if (config.parent_window != nullptr)
        {
            constexpr auto class_name { L"Luil.Media.Surface" };
            WNDCLASSW window_class {};
            window_class.lpfnWndProc = media_player::engine::window_proc;
            window_class.hInstance = GetModuleHandleW(nullptr);
            window_class.lpszClassName = class_name;
            if (RegisterClassW(&window_class) == 0)
            {
                if (const DWORD code { GetLastError() }; code != ERROR_CLASS_ALREADY_EXISTS)
                {
                    error = failure_text(key::video_error_window_surface, HRESULT_FROM_WIN32(code));
                    return nullptr;
                }
            }
            engine->window = CreateWindowExW(0, class_name, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, static_cast<HWND>(config.parent_window), nullptr, GetModuleHandleW(nullptr), engine.get());
            if (engine->window == nullptr)
            {
                const DWORD code { GetLastError() };
                error = failure_text(key::video_error_window_surface, HRESULT_FROM_WIN32(code));
                return nullptr;
            }
        }
        ComPtr<IMFPMediaPlayerCallback> callback {};
        callback.Attach(new media_callback { engine->callbacks });
        if (result(MFPCreateMediaPlayer(nullptr, FALSE, MFP_OPTION_FREE_THREADED_CALLBACK, callback.Get(), engine->window, &engine->player), key::video_error_create_player, error) == false)
        {
            if (engine->window != nullptr)
                (void)DestroyWindow(engine->window);
            return nullptr;
        }
        return std::unique_ptr<media_player> { new media_player { std::move(engine) } };
    }

    bool media_player::open(const std::u8string_view source, std::u8string& error)
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player == nullptr)
            return refuse(key::video_error_player_stopped, error);
        if (source.empty() || source.find(char8_t {}) != std::u8string_view::npos)
            return refuse(key::video_error_source, error);
        const auto wide { utf8_to_utf16(source) };
        if (wide.value.has_value() == false)
            return refuse(key::video_error_source, error);
        ULONG_PTR generation {};
        {
            const std::scoped_lock lock { engine_->callbacks->gate };
            generation = ++engine_->callbacks->generation;
            engine_->callbacks->state = media_state::opening;
            engine_->callbacks->error.clear();
            engine_->callbacks->native_error = 0;
        }
        // 앞 원본을 떼지 않으면 새 원본을 열지 못했을 때 그대로 재생되고, 그 사건은 번호가 달라 버려져 앱이 모른다.
        //  - 멈추기만 하면 실패한 뒤의 `play`가 앞 원본을 다시 튼다.
        //  - 번호를 매긴 뒤에 뗀다. 먼저 떼면 앞 `open`의 늦은 callback이 그 사이에 매체를 다시 건다.
        (void)engine_->player->ClearMediaItem();
        const HRESULT requested { engine_->player->CreateMediaItemFromURL(wide.value->c_str(), FALSE, generation, nullptr) };
        if (result(requested, key::video_error_open, error))
            return true;
        // 청하지 못하면 사건이 오지 않는다. 앞 원본은 이미 뗐으므로 여는 중으로 남기지 않는다.
        const std::scoped_lock lock { engine_->callbacks->gate };
        engine_->callbacks->state = media_state::failed;
        engine_->callbacks->error = error;
        engine_->callbacks->native_error = requested;
        return false;
    }

    bool media_player::play(std::u8string& error)
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player == nullptr)
            return refuse(key::video_error_player_stopped, error);
        return result(engine_->player->Play(), key::video_error_play, error);
    }

    bool media_player::pause(std::u8string& error)
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player == nullptr)
            return refuse(key::video_error_player_stopped, error);
        return result(engine_->player->Pause(), key::video_error_pause, error);
    }

    bool media_player::rewind(std::u8string& error)
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player == nullptr)
            return refuse(key::video_error_player_stopped, error);
        return result(engine_->player->Stop(), key::video_error_rewind, error)
            && result(set_position(*engine_->player.Get(), std::chrono::milliseconds { 0 }), key::video_error_rewind, error)
        ;
    }

    bool media_player::seek(const std::chrono::milliseconds position, std::u8string& error)
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player == nullptr)
            return refuse(key::video_error_player_stopped, error);
        if (position.count() < 0 || position.count() > std::numeric_limits<LONGLONG>::max() / 10000)
            return refuse(key::video_error_value, error);
        return result(set_position(*engine_->player.Get(), position), key::video_error_seek, error);
    }

    bool media_player::volume(const float value, const bool muted, std::u8string& error)
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player == nullptr)
            return refuse(key::video_error_player_stopped, error);
        if (std::isfinite(value) == false || value < 0.0f || value > 1.0f)
            return refuse(key::video_error_value, error);
        return result(engine_->player->SetVolume(value), key::video_error_volume, error)
            && result(engine_->player->SetMute(muted), key::video_error_volume, error)
        ;
    }

    void media_player::set_video_bounds(const rect_f bounds, const bool visible) noexcept
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->window == nullptr)
            return;
        if (std::isfinite(bounds.x) == false || std::isfinite(bounds.y) == false || std::isfinite(bounds.width) == false || std::isfinite(bounds.height) == false)
            return;
        const auto pixel = [](const float value) { return static_cast<int>(std::clamp(value, -1000000.0f, 1000000.0f)); };
        (void)SetWindowPos(engine_->window, HWND_TOP, pixel(bounds.x), pixel(bounds.y), pixel(std::max(0.0f, bounds.width)), pixel(std::max(0.0f, bounds.height)), SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        repaint();
    }

    void media_player::repaint() noexcept
    {
        assert(GetCurrentThreadId() == engine_->thread);
        if (engine_->player != nullptr)
            (void)engine_->player->UpdateVideo();
    }

    media_event media_player::snapshot() const
    {
        assert(GetCurrentThreadId() == engine_->thread);
        const std::scoped_lock lock { engine_->callbacks->gate };
        return engine_->player != nullptr ? read_snapshot(engine_->player.Get(), *engine_->callbacks) : media_event {};
    }

    void media_player::stop() noexcept
    {
        assert(GetCurrentThreadId() == engine_->thread);
        {
            const std::scoped_lock lock { engine_->callbacks->gate };
            engine_->callbacks->stopped = true;
            engine_->callbacks->deliver = {};
        }
        if (engine_->player != nullptr)
        {
            (void)engine_->player->Shutdown();
            engine_->player.Reset();
        }
        if (engine_->window != nullptr)
        {
            (void)DestroyWindow(engine_->window);
            engine_->window = nullptr;
        }
    }
}
