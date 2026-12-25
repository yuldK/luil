#pragma once

#include "luil/ui/ui_element.h"

// 이름은 `win32`지만 구현이 있는 플랫폼은 Windows(Media Foundation)와 macOS(AVPlayer)다. iOS와 Android에는 몸이 없어,
// 그 빌드에서 `media_player`를 만들거나 멤버를 부르면 링크가 실패한다. include만 하는 것은 된다.
namespace luil::win32 {
    enum class media_state { empty, opening, ready, playing, paused, stopped, ended, failed };

    struct media_event
    {
        media_state state { media_state::empty };
        std::chrono::milliseconds position { 0 };
        std::chrono::milliseconds duration { 0 };
        std::u8string error {};
        long native_error { 0 };
    };

    struct media_player_config
    {
        // Windows는 HWND, macOS는 `NSWindow*`다 (둘 다 `window_delegate::on_native_window_created`가 건네는 값).
        // null이면 오디오 전용이다. 영상이면 이 창 안에 네이티브 자식 표면을 만든다 (macOS는 내용 view 맨 위의 AVPlayerLayer view).
        // create/배치/stop/소멸은 이 부모 창의 UI thread(macOS는 메인 thread)에서 부른다. 부모보다 먼저 stop한다.
        void* parent_window { nullptr };
        // MF worker(macOS는 재생기의 직렬 dispatch queue)에서 부른다. `app_host::post_app_message_holding(message, {})`으로
        // 넘기고 여기서 stop하거나 소멸하지 않는다. `post_app_message`는 app inbox가 가득 차면 사건을 알림 없이 버린다.
        std::function<void(media_event)> deliver {};
    };

    // Windows Media Foundation(MFPlay)이다. 모든 공개 메서드와 소멸은 COM을 초기화한 같은 UI thread에서 부른다
    // (Debug 빌드는 assert한다).
    // macOS는 AVPlayer이고 같은 메서드를 메인 thread에서 부른다. 사건의 차례와 뜻은 두 플랫폼이 같다
    // (여는 데 실패한 뒤의 조작만 예외다. 아래 '실패 뒤의 조작').
    // 파일 경로·URL을 열고 OS 코덱으로 재생한다. DRM·자막·녹화는 이 API의 범위 밖이다.
    //
    // `video_frame_player`와 thread·생성·오류 방식이 다르다. 이쪽은 창에 네이티브 표면을 두므로 창의 UI thread에 묶이고,
    // 저쪽은 논리 스레드가 tick에서 장을 복사해 tree에 싣는다.
    //  - thread: Windows의 UI thread는 STA다. `run_application_window`가 세우며 재생기는 COM을 스스로 초기화하지 않는다.
    //    Windows의 `video_frame_player`는 MTA thread의 것이라 이 thread에서 열지 못한다.
    //  - 생성: 표면과 OS 재생기를 만드는 일이 실패할 수 있어 `create`가 null을 돌려주고 까닭을 `error`에 담는다.
    //  - 원본: UTF-8의 파일 경로나 URL이다.
    //  - 오류: 부른 자리에서 거절하면 `false`와 `error`다. `open`의 `true`는 요청을 받았다는 뜻이며, 그 뒤의 실패는
    //    `deliver`의 `failed` 사건(`error`·`native_error`)으로 온다. 상태가 `failed`인 동안 `snapshot()`도 같은 까닭을 담는다.
    //    다시 `open`하면 지워진다. 글은 `set_text_languages`로 고른 언어의 라이브러리 문구이고, OS가 낸 실패면 그 코드가 든다.
    //  - 실패 뒤의 조작: 여는 데 실패한 뒤의 `play`·`pause`·`rewind`·`seek`는 앞 원본을 되살리지 않고 상태는 `failed`로 끝난다.
    //    그때 어떤 사건이 오는지는 플랫폼의 재생기에 달려 있어 정해 두지 않는다 (Windows는 `failed`가 다시 오고, `rewind`는 그
    //    앞에 `stopped`가 한 번 올 수 있다). 앱은 실패 뒤의 조작에 기대지 말고 다시 `open`한다.
    //  - 닫기: `stop()`이나 소멸이다. UI thread에서 한다.
    class media_player final
    {
    public:
        media_player(const media_player&) = delete;
        media_player& operator=(const media_player&) = delete;
        ~media_player();
        [[nodiscard]] static std::unique_ptr<media_player> create(media_player_config config, std::u8string& error);
        // 앞 원본의 재생을 멈추고 떼어 낸 뒤 새 원본을 연다. 여는 데 실패해도 앞 원본으로 돌아가지 않는다.
        // 원본 글이 잘못돼(빈 글, NUL, UTF-8이 아닌 글) 거절하면 앞 원본을 건드리지 않는다.
        [[nodiscard]] bool open(std::u8string_view source, std::u8string& error);
        [[nodiscard]] bool play(std::u8string& error);
        [[nodiscard]] bool pause(std::u8string& error);
        [[nodiscard]] bool rewind(std::u8string& error);
        [[nodiscard]] bool seek(std::chrono::milliseconds position, std::u8string& error);
        [[nodiscard]] bool volume(float value, bool muted, std::u8string& error);
        // tree의 물리 bounds다. video_element와 같은 slot으로 맞추고 가려지면 visible=false로 감춘다.
        // macOS는 창 배율로 나눈 점으로 놓고, 표면은 눌림을 받지 않는다 (아래의 Skia view가 받는다).
        void set_video_bounds(rect_f bounds, bool visible = true) noexcept;
        // 부모의 WM_PAINT/WM_SIZE 뒤에 부른다. native 표면의 다시 그리기다. macOS는 layer가 스스로 그려 할 일이 없다.
        void repaint() noexcept;
        [[nodiscard]] media_event snapshot() const;
        // 재생기를 닫는다. 이후의 `open`·`play` 같은 조작은 `false`다. 처음으로 되감아 다시 쓰려면 `rewind`를 부른다
        // (`video_frame_player::stop`에 맞는 조작이다).
        // 진행 중인 배달(Windows는 MF callback, macOS는 재생기의 직렬 queue)이 끝나기를 기다린다. 돌아온 뒤에는 deliver가 없다. 멱등이다.
        void stop() noexcept;

    private:
        struct engine;
        explicit media_player(std::unique_ptr<engine> engine);
        std::unique_ptr<engine> engine_ {};
    };
}
