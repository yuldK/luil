#pragma once

#include "luil/ui/ui_image.h"
#include "luil/win32/media_player.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

// 이름은 `win32`지만 구현이 있는 플랫폼은 Windows(Media Engine)와 macOS·iOS(AVPlayer)다. Android에는 몸이 없어,
// 그 빌드에서 `video_frame_player`를 만들거나 멤버를 부르면 링크가 실패한다. include만 하는 것은 된다.
namespace luil::win32 {
    struct video_frame_statistics
    {
        std::optional<std::uint32_t> dropped {};
        std::optional<std::uint32_t> rendered {};
    };

    // 논리 스레드가 만들고 닫는다. UI 트리는 마지막으로 복사된 불변 프레임만 가진다.
    // Windows는 Media Engine, macOS·iOS는 AVPlayer와 AVPlayerItemVideoOutput이다. 모두 소리를 함께 낸다.
    //
    // `media_player`와 thread·생성·오류 방식이 다르다. 저쪽은 창에 네이티브 표면을 두므로 창의 UI thread에 묶이고,
    // 이쪽은 논리 스레드가 tick에서 장을 복사해 tree에 싣는다.
    //  - thread: Windows는 MTA인 논리 스레드다. `open`이 그 thread의 COM을 MTA로 초기화하므로 앱이 먼저 초기화하지 않아도
    //    된다. STA로 초기화한 thread(창의 UI thread)에서 열면 `failed`가 된다. 논리 스레드는 창 메시지를 돌리지 않아 STA를
    //    두지 않는다. macOS·iOS는 아무 thread 하나다. 어느 쪽이든 `open`한 thread에서 조작하고 없앤다.
    //  - 생성: 생성자는 OS 자원을 만들지 않고 `open`이 만든다. 그래서 `media_player::create` 같은 factory가 없다.
    //  - 원본: 로컬 파일 경로만 받는다. UTF-8 글은 `std::u8string`으로 `path`를 만든다 (Windows는 `std::string`을 ANSI 코드
    //    페이지로 읽는다).
    //  - 오류: 조작은 값을 돌려주지 않는다. 실패는 `state()`의 `failed`와 `error()`로 조회한다. 부른 자리에서 난 실패는
    //    돌아올 때 이미 `failed`이고, 여는 중·재생 중에 난 실패는 `update`가 알아낸다. 다시 `open`하면 지워진다.
    //  - 닫기: `close()`나 소멸이다. Windows에서는 둘 다 `open`이 한 COM 초기화를 그 thread에서 되돌려야 하므로 열린
    //    재생기를 다른 thread에서 닫거나 없애지 않는다 (Debug 빌드는 assert한다). `logic_driver`의 멤버로 둔 재생기는
    //    driver의 소멸에 맡기지 말고 닫는 메시지를 처리할 때 `close()`한다. 닫은 재생기는 어느 thread에서 없애도 된다.
    class video_frame_player final
    {
    public:
        video_frame_player();
        ~video_frame_player();
        // 같은 MTA 논리 스레드(macOS·iOS는 아무 thread 하나)에서 호출한다. 다시 열면 이전 재생기를 닫는다.
        void open(const std::filesystem::path& path);
        void play();
        // 처음 장으로 되감는다. 이후 play()로 다시 재생할 수 있다. 닫기인 `media_player::stop`이 아니라
        // `media_player::rewind`에 맞는 조작이다.
        void stop();
        // 원본과 OS 자원을 놓고 `open` 전으로 돌아간다. `state()`는 `empty`이고 장과 오류 글도 비운다. `open`한 thread에서
        // 부른다. `failed`인 재생기도 자원을 쥐고 있을 수 있어 같은 규칙이다. 멱등이고, 다시 `open`할 수 있다.
        void close() noexcept;
        // needs_tick() 동안 주기적으로 부른다. 새 이미지가 있을 때만 트리를 게시한다.
        void update();
        [[nodiscard]] bool needs_tick() const;
        [[nodiscard]] std::chrono::milliseconds position() const;
        [[nodiscard]] const luil::ui_image& image() const;
        [[nodiscard]] media_state state() const;
        // image()가 가진 장의 원본 표시 시각이다. 단위는 100 ns다.
        [[nodiscard]] std::int64_t frame_timestamp_100ns() const;
        // 엔진에서 제공하는 누적 계수다. 조회할 수 없는 계수는 빈 값이다.
        // macOS·iOS는 접근 기록의 버린 장 수만 있고(로컬 파일은 대개 빈 값), 그린 장 수는 늘 빈 값이다.
        [[nodiscard]] video_frame_statistics statistics() const;
        [[nodiscard]] const std::u8string& error() const;

    private:
        struct engine;
        std::unique_ptr<engine> engine_;
    };
}
