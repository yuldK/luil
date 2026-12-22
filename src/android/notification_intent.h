#pragma once

#include "host/notification_queue.h"

#include <jni.h>

#include <vector>

namespace luil::android {
    // 알림의 `Notification.extras`에 요청 번호를 적는 이름이다. 프로세스가 다시 떠도 알림 목록에서 읽는다.
    inline constexpr const char* notification_request_extra { "luil.notification.request" };

    // `getLaunchIntentForPackage`의 intent를 살아 있는 Activity를 다시 쓰게 고친다. 실패하면 예외를 거두고 false다.
    //  - 홈 아이콘이 내는 intent와 `filterEquals`가 같아야 한다. 다르면 시스템이 같은 task에 Activity를 하나 더 세운다.
    //    그래서 id를 data·identifier처럼 비교에 드는 칸에 넣지 않고, 패키지도 비운다 (Android 13까지는 패키지 차이도 다른 intent다).
    //  - task가 다른 intent로 시작됐어도 맨 위의 Activity를 다시 쓰도록 `FLAG_ACTIVITY_SINGLE_TOP`을 더한다.
    [[nodiscard]] bool reuse_running_activity(JNIEnv& env, jobject intent);

    // 떠 있거나 올라가는 중인 이 앱의 알림마다 id(tag)와 요청 번호를 읽는다. 번호가 적히지 않은 알림은 id의 해시로 본다.
    //  - 읽지 못한 알림은 빼고 돌려준다. 예외는 남기지 않는다.
    [[nodiscard]] std::vector<notification_request> read_notification_requests(JNIEnv& env, jobject manager);
}
