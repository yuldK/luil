#pragma once

#include <type_traits>

// host가 UI thread에서 앱의 함수를 부르는 자리의 예외 방벽이다 (delegate의 훅, 편집 policy, frame이 실은 함수, 요소가 실은 콜백).
//  - 난 자리에서 거두고 `report`가 진단만 남긴다. 예외가 바깥으로 나가면 같은 메시지에서 이어질 일(대화상자의 차례, 함께 꺼낸
//    명령, OS 알림의 뒤처리)이 빠지고, 거둘 곳이 없는 플랫폼에서는 앱이 끝난다.
//  - 던졌으면 빈 값(값 초기화한 결과)을 준다. 메시지 factory의 빈 메시지는 게시하지 않는 답과 같다.
//  - 던진 것과 빈 답을 갈라야 하는 자리는 `report`에서 표시한다.
namespace luil {
    template<typename call_type, typename report_type>
    auto guard_app_call(call_type&& call, report_type&& report) noexcept
    {
        using result_type = std::invoke_result_t<call_type&>;
        try
        {
            return call();
        }
        catch (...)
        {
            report();
            return result_type();
        }
    }
}
