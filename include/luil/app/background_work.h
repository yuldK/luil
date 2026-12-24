#pragma once

// 플랫폼이 쥐여 주는 배경 작업 시간의 계약이다. `luil/app/app_host.h`가 들인다.

#include <memory>

namespace luil {
    // 플랫폼이 쥐여 준 배경 작업 시간 하나다 (iOS `beginBackgroundTaskWithName:expirationHandler:`). 쥐고 있는 동안은 앱이 뒤로
    // 가도 OS가 프로세스를 멈추지 않는다. 놓으면(`release`·소멸·다른 값의 대입) 그 시간을 OS에 돌려준다.
    //  - `app_host::hold_background_work`로 얻는다. 시간을 주는 플랫폼은 지금 iOS뿐이다. 나머지(Android·macOS·Windows)는
    //    빈 값을 돌려주고 놓기도 아무 일이 없다 — 앱은 플랫폼을 가리지 않고 같은 코드를 쓴다.
    //  - 옮기기만 된다. 아무 thread에서 놓아도 된다. 한 값을 여러 thread가 함께 만지지는 않는다.
    //  - 시간에는 OS가 정한 끝이 있다 (iOS는 흔히 30초 안팎). 그 끝에 OS가 만료를 알리면 host가 곧바로 시간을 돌려주고
    //    (iOS는 만료 처리기 안에서 돌려주지 않으면 앱을 죽인다) `expired`가 참이 된다. 그 직후 앱은 멈춘다 — 저장은 늘 끝까지
    //    쓰고 바꿔 다는 식(임시 파일 + 이름 바꾸기)으로 해서 반쯤 쓴 파일이 남지 않게 한다.
    class background_work
    {
    public:
        // 플랫폼이 구현하는 짝이다. 앱은 쓰지 않는다.
        class grant
        {
        public:
            grant() = default;
            grant(const grant&) = delete;
            grant& operator=(const grant&) = delete;
            virtual ~grant() = default;
            // 시간을 OS에 돌려준다. 여러 번 불려도, 만료와 엇갈려도 한 번만 돌려준다. 아무 thread에서 불린다.
            virtual void release() noexcept = 0;
            // OS가 시간이 다 됐다고 알려 와 이미 돌려주었는가다. 아무 thread에서 불린다.
            [[nodiscard]] virtual bool expired() const noexcept = 0;
        };

        background_work() noexcept = default;
        explicit background_work(std::unique_ptr<grant> granted) noexcept;
        background_work(const background_work&) = delete;
        background_work& operator=(const background_work&) = delete;
        background_work(background_work&& other) noexcept = default;
        // 쥐고 있던 시간을 먼저 놓고 `other`의 것을 받는다.
        background_work& operator=(background_work&& other) noexcept;
        ~background_work();

        // 시간을 돌려준다. 빈 값이나 이미 놓은 값이면 아무 일도 없다.
        void release() noexcept;
        // 시간을 쥐고 있는가다. 플랫폼이 시간을 주지 않는다(빈 값), OS가 거절했다, 놓았다, 만료됐다면 거짓이다.
        [[nodiscard]] bool held() const noexcept;
        // OS가 만료를 알려 host가 이 시간을 거두어 갔는가다. 오래 걸리는 저장이 이것을 보고 남은 일을 멈춘다.
        [[nodiscard]] bool expired() const noexcept;

    private:
        std::unique_ptr<grant> grant_ {};
    };
}
