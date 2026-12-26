#pragma once

#include <utility>

// 한 번에 하나만 도는 일의 문이다. AppKit을 모르는 층이라 core test로 돈다.
//  - macOS host가 창을 frame에 맞추는 동안 쓴다. 창을 앞으로 내거나 옮기거나 내리면 AppKit이 그 호출 안에서 키 창·크기·자리의
//    알림을 보내고, 그 알림이 같은 일을 다시 부른다. 그 사이 새 frame이 와 있으면 안쪽이 새 frame에 다 맞춘 뒤 바깥이 옛
//    frame으로 되돌리고, 바깥이 쥔 표면을 안쪽이 거둘 수도 있다.
//  - UI thread에서만 쓴다.
namespace luil::macos {
    class reentry_gate
    {
    public:
        // `work`를 돌린다. 이미 도는 중이면 돌리지 않고 놓친 것으로 적은 뒤 거짓이다. 예외가 나가도 문은 다시 열린다.
        template<typename work_type>
        [[nodiscard]] bool run(work_type&& work)
        {
            if (running_)
            {
                missed_ = true;
                return false;
            }
            const scope running { running_ };
            std::forward<work_type>(work)();
            return true;
        }

        // 도는 동안 돌리지 않은 부름이 있었는가다. 읽으면 지워진다. 참이면 부른 쪽이 한 번 더 돌린다.
        [[nodiscard]] bool take_missed() noexcept
        {
            return std::exchange(missed_, false);
        }

    private:
        class scope
        {
        public:
            explicit scope(bool& flag) noexcept
                : flag_ { flag }
            {
                flag_ = true;
            }

            scope(const scope&) = delete;
            scope& operator=(const scope&) = delete;

            ~scope()
            {
                flag_ = false;
            }

        private:
            bool& flag_;
        };

        bool running_ { false };
        bool missed_ { false };
    };
}
