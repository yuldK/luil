#pragma once

#include <windows.h>

#include <winhttp.h>

#include <cstddef>
#include <mutex>

namespace luil::net {
    // 여러 thread가 함께 쓰는 비동기 WinHTTP 손잡이 하나다.
    //
    // WinHTTP는 어떤 호출이 손잡이를 쓰는 동안 그것을 닫지 말고, 닫은 뒤에는 그 값을 어디에도 넘기지 말라고 정한다.
    // 닫힌 값은 다른 요청의 손잡이로 다시 쓰일 수 있다. 그래서 쓰는 쪽은 빌리고(`use`), 빌린 동안의 닫기는 마지막으로
    // 돌려주는 쪽으로 미룬다.
    //  - 닫기를 청한 뒤에는 새로 빌리지 못한다. 미룬 닫기는 진행 중인 호출이 돌아오는 만큼만 늦는다.
    //  - 비동기 손잡이에만 쓴다. 동기 호출은 끝날 때까지 돌아오지 않아 닫기가 그만큼 밀린다.
    //  - 잠금을 쥔 채로 `WinHttp*`를 부르지 않는다. `WinHttpCloseHandle`은 같은 thread에서 곧바로 `HANDLE_CLOSING`을
    //    부를 수 있고, 콜백은 다른 WinHTTP 호출 안에서도 온다.
    class winhttp_handle
    {
    public:
        class use
        {
        public:
            use() = default;
            use(use&& other) noexcept;
            use(const use&) = delete;
            use& operator=(const use&) = delete;
            use& operator=(use&&) = delete;
            // 닫기가 밀려 있고 이것이 마지막이면 여기서 닫는다. 그 안에서 `HANDLE_CLOSING`이 끝까지 돌 수 있다.
            ~use();

            // 빌리지 못했으면 nullptr다.
            [[nodiscard]] HINTERNET get() const noexcept;

        private:
            friend class winhttp_handle;
            use(winhttp_handle& owner, HINTERNET handle) noexcept;

            winhttp_handle* owner_ { nullptr };
            HINTERNET handle_ { nullptr };
        };

        winhttp_handle() = default;
        winhttp_handle(const winhttp_handle&) = delete;
        winhttp_handle(winhttp_handle&&) = delete;
        winhttp_handle& operator=(const winhttp_handle&) = delete;
        winhttp_handle& operator=(winhttp_handle&&) = delete;
        ~winhttp_handle() = default;

        // 갓 연 손잡이를 맡기고 그대로 빌린다. 한 번만 부른다. 닫기를 먼저 청했어도 빌려주며, 돌려줄 때 닫는다.
        [[nodiscard]] use attach(HINTERNET handle) noexcept;
        [[nodiscard]] use borrow() noexcept;
        // 쓰는 쪽이 없으면 여기서, 있으면 마지막 `use`가 돌아올 때 닫는다. 여러 번 불러도 된다.
        void close() noexcept;
        [[nodiscard]] bool close_requested() const noexcept;

    private:
        void give_back() noexcept;

        mutable std::mutex guard_ {};
        HINTERNET handle_ { nullptr };
        std::size_t users_ { 0 };
        bool close_requested_ { false };
    };
}
