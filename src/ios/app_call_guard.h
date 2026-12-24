#pragma once

#include <type_traits>

// UI thread에서 앱의 `app_delegate`를 부르는 자리의 예외 방벽이다. iOS host가 쓴다.
//  - 예외가 UIKit의 콜백 밖으로 나가면 앱이 끝난다. 난 자리에서 거두고 `report`가 진단만 남긴다.
//  - 던졌으면 빈 값(값 초기화한 결과)을 준다. 메시지 factory의 빈 메시지는 게시하지 않는 답과 같다.
namespace luil::ios {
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
