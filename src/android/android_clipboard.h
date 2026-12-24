#pragma once

#include "luil/ui/ui_events.h"

#include <jni.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace luil::android {
    // 시스템 클립보드(`ClipboardManager`)를 JNI로 다룬다.
    //  - UI thread(`android_main`)에서 부른다. 그 thread는 앱 host가 시작할 때 JVM에 붙인다.
    //  - Android 10부터는 입력 초점을 가진 앱만 읽을 수 있다. 12부터는 다른 앱이 넣은 글을
    //    읽으면 시스템이 알림을 띄운다.
    //  - Java 예외는 거두고 실패로 돌려준다.
    [[nodiscard]] bool copy_text_to_clipboard(JNIEnv& env, jobject context, std::u8string_view text);
    // 글과 HTML 조각을 한 항목에 넣는다 (`ClipData.newHtmlText`, docs/rich-edit-exchange-design.md). HTML이 비면 글만 넣는다.
    //  - `clipboard_data_copy_request`의 글·HTML 칸이다. 그림 칸은 넣지 못한다 (image-clipboard-design.md 결정 7).
    [[nodiscard]] bool copy_rich_text_to_clipboard(JNIEnv& env, jobject context, std::u8string_view text, std::u8string_view html);
    // 글이 없거나 읽지 못하면 nullopt다.
    //  - 첫 항목에 글(`getText`)이 없고 URI의 형식이 `text/`가 아니면(그림 URI 같은) 글이 없다고 본다. `coerceToText`가
    //    그 URI를 `content://…` 글로 바꿔 칸에 붙이는 것을 막는다 (image-clipboard-design.md 결정 8).
    //  - `multiline`이 거짓이면 첫 줄만 읽는다 (`single_line_paste_text`와 같은 자리에서 끊는다). 첫 글자부터 끊는 글자면 빈 글이다.
    //  - 넣을 글의 길이(UTF-16 코드 단위 수. 한 줄 칸은 첫 줄의 길이)가 `max_units`를 넘으면 글을 옮기지 않고 nullopt이며
    //    `rejected_units`에 그 길이를 적는다. 그 밖에는 0을 적는다. 길이는 Java 쪽 글에서 재므로 넘는 글은 네이티브로 복사되지 않는다.
    [[nodiscard]] std::optional<std::u8string> read_text_from_clipboard(
        JNIEnv& env, jobject context, bool multiline, std::size_t max_units, std::size_t* rejected_units = nullptr);

    // 클립보드의 글과 그림을 함께 읽는다 (`clipboard_data_paste_request`, image-clipboard-design.md).
    //  - 항목을 차례로 보아 첫 `getText()`가 글(그 항목의 `getHtmlText()`가 HTML)이고, `getUri()`의 형식(`ContentResolver.getType`)이 `image/`로 시작하는 첫
    //    항목을 `openInputStream`으로 읽어 `encoded` 바이트로 싣는다.
    //  - 글의 길이(UTF-16 코드 단위 수)가 `max_text_units`를 넘으면 `text_too_large`와 `text_units`로 답하고 글과 HTML은 비운다.
    //    그림은 그대로 읽는다.
    //  - `max_clipboard_image_bytes`(256 MiB)에서 멈추고 `image_too_large`다. 번호(`sequence`)는 0이다.
    //  - 다른 프로세스의 provider가 느리면 그만큼 이 thread가 멈춘다. 읽지 못하면 빈 답이다.
    [[nodiscard]] clipboard_data read_clipboard_data(JNIEnv& env, jobject context, std::size_t max_text_units);
}
