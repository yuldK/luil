# 그림 클립보드

앱이 그림을 클립보드에 넣고, 다른 앱이 넣은 그림을 읽는다. 글과 그림을 한 클립에 함께 넣을 수 있다. [파일 목록 클립보드](file-clipboard-design.md)와 같은 요청/응답 길을 탄다. 요청은 UI thread가 실행하고, 읽은 답은 `app_delegate` 훅이 앱 메시지로 짓는다. 공개 형식은 [ui_events.h](../include/luil/ui/ui_events.h)의 `clipboard_data_copy_request`·`clipboard_data_paste_request`·`clipboard_data`·`clipboard_image_format`과 `clipboard_change::has_image`, `include/luil/ui/ui_image.h`의 `ui_image`, `include/luil/ui/clipboard_image.h`의 `decode_clipboard_image`와 `max_clipboard_image_bytes`, `app_delegate::make_clipboard_data_message`, `ui_platform_capabilities::clipboard_image_copy`다.

한 클립에 여러 형식을 싣는 요청 모양과 Win32의 여러 형식 블록 쓰기 helper를 세운다. HTML은 [서식 글 교환](rich-edit-exchange-design.md)이 그 위에 얹는다.

## 문제

- 클립보드는 글과 파일 목록뿐이다. `clipboard_request`는 그 넷이다([ui_events.h](../include/luil/ui/ui_events.h) 660줄). Win32는 `CF_UNICODETEXT`와 `CF_HDROP`만 다룬다([win32_clipboard.h](../src/win32/win32_clipboard.h)). Android는 글만 다룬다([android_clipboard.h](../src/android/android_clipboard.h)).
- 앱이 직접 짤 자리가 없다. 클립보드는 UI thread 자원인데 주 창 프로시저는 공개 헤더에 없다. 앱이 `OpenClipboard`를 따로 부르면 `scoped_clipboard`의 재시도와 반쪽 형식 거두기(win32_clipboard.cpp 297~350줄)를 다시 짠다.
- 그림을 그대로 실을 수 없다. `ui_image`는 [image_element.h](../include/luil/ui/image_element.h) 44줄에 있고 그 헤더는 `ui_element.h`를 include한다. `ui_element.h`는 12줄에서 `ui_events.h`를 include하므로 `ui_events.h`의 구조체는 `ui_image`를 값으로 들 수 없다.
- 창 계층은 인코더·디코더를 부르지 않는다. 창이 있는 모든 앱에 링크되기 때문이다([window_surface.cpp](../src/win32/window_surface.cpp) 77~81줄, [이미지 인코딩](image-encode-design.md)). 픽셀 읽기는 된다. 작업 표시줄의 [icon_from_image.cpp](../src/win32/icon_from_image.cpp) 3줄이 core의 `ui/image_pixels.h`를 include해 `read_image_pixels`를 부른다.
- Android 글 붙여넣기는 그림 항목을 글로 붙인다. `read_text_from_clipboard`가 `ClipData.Item.coerceToText`를 부르고(android_clipboard.cpp 84줄), 그림 URI는 `content://…` 글이 되어 칸에 들어간다.

## 공개 형식

`ui_image`와 `make_rgba_image`는 `include/luil/ui/ui_image.h`에 있다. 그 클래스는 `image_backing` 전방 선언과 `shared_ptr`만 쓴다. `image_element.h`와 `ui_events.h`가 이 헤더를 include한다. 공개 헤더 둘(`ui_image.h`, `clipboard_image.h`)은 `include/luil/luil.h`에 있고, [verify_umbrella_header.cmake](../cmake/verify_umbrella_header.cmake)가 `luil_umbrella_header` 검사로 빠뜨림을 막는다.

```cpp
// include/luil/ui/ui_events.h, `clipboard_change` 다음
enum class clipboard_image_format
{
    none,    // 그림이 없다
    encoded, // 그림 파일 바이트다 (Win32 "PNG", Android의 image/* 내용). `decode_image_bytes`가 푼다
    dib,     // Windows DIB다 (`CF_DIBV5`·`CF_DIB`, 파일 머리 없음)
};

// 여러 형식을 한 클립에 넣는다. 빈 칸의 형식은 넣지 않고, 모두 비면 아무 일도 없다.
struct clipboard_data_copy_request
{
    std::u8string text {};
    // 그림이다. Win32는 `CF_DIBV5`로 넣는다. 비면 그림 형식이 없다.
    ui_image image {};
    // 앱이 미리 지은 PNG(`encode_png`)다. `image`가 있을 때만 Win32 "PNG" 형식으로 그대로 넣는다.
    std::vector<std::uint8_t> png {};

    // 그림은 같은 값(같은 backing)인가로 견준다. 정의는 헤더의 inline이라 견주는 앱이 디코더를 링크하지 않는다.
    [[nodiscard]] bool operator==(const clipboard_data_copy_request& other) const noexcept;
};

struct clipboard_data_paste_request
{
    std::uint32_t tag { 0 }; // 답에 그대로 실린다
    std::size_t max_units { default_max_paste_units }; // 글의 상한 (concepts/text-input.md)
    [[nodiscard]] bool operator==(const clipboard_data_paste_request&) const noexcept = default;
};

// `clipboard_data_paste_request`의 답이다. 그림은 풀지 않은 바이트로 온다.
struct clipboard_data
{
    std::u8string text {}; // 줄바꿈과 탭을 지킨다. 없으면 비었다
    clipboard_image_format image_format { clipboard_image_format::none };
    // 앱 메시지로 옮겨도 복사되지 않게 공유한다. `image_too_large`면 비었다.
    std::shared_ptr<const std::vector<std::uint8_t>> image {};
    bool image_too_large { false };
    std::uint32_t tag { 0 };
    std::uint32_t sequence { 0 }; // Win32 `GetClipboardSequenceNumber`. Android는 0이다
    std::u8string html {}; // HTML 조각 (rich-edit-exchange-design.md)
    bool text_too_large { false }; // 글이 `max_units`를 넘어 `text`와 `html`이 비었다
    std::size_t text_units { 0 }; // 그때 글의 길이
    [[nodiscard]] bool operator==(const clipboard_data&) const noexcept = default;
};

// `clipboard_change` 끝: 지금 클립보드에 그림이 있는가 (Win32 "PNG"·`CF_DIB`).
bool has_image { false };

using clipboard_request = std::variant<clipboard_copy_request, clipboard_paste_request, clipboard_files_copy_request, clipboard_files_paste_request,
    clipboard_data_copy_request, clipboard_data_paste_request>;
```

```cpp
// include/luil/ui/clipboard_image.h (core)
// 클립보드에서 그림 하나로 읽는 바이트의 상한이다. 디코더의 인코딩 바이트 상한과 같다 (결정 10).
inline constexpr std::size_t max_clipboard_image_bytes { 256u * 1024u * 1024u };

// 클립보드의 그림 바이트를 `ui_image`로 푼다. 상한·오류·thread 규칙은 `decode_image_bytes`와 같다. logic thread나 worker에서 부른다.
// 그림이 없으면(`none`이나 빈 바이트) `file_empty`, `image_too_large`면 `input_too_large`다.
[[nodiscard]] ui_image decode_clipboard_image(const clipboard_data& data, const image_decode_options& options, image_decode_error& error);
```

- `app_delegate`에 `[[nodiscard]] virtual app_message make_clipboard_data_message(const clipboard_data& data)`를 더한다. 기본은 빈 메시지다. 그림이 없어도 답은 온다.
- `ui_platform_capabilities` 끝에 `bool clipboard_image_copy { false }`를 더한다. 그림을 넣을 수 있는 플랫폼만 참이다(Win32·macOS·iOS).
- `input_action`에는 이 요청이 없다(결정 6). 요청은 logic thread가 `app_host::post_clipboard_request`로 넣는다.

비공개 파일은 이렇다.

| 파일 | 몫 |
| --- | --- |
| `src/ui/clipboard_image.cpp` (core) | `decode_clipboard_image`. DIB 머리 읽기와 RGBA 옮기기는 순수 함수다. Windows 헤더 없이 바이트 자리로 읽는다(`luil_core_portability`) |
| `src/ui/image_source.h`·`image_decode.cpp` (core) | `image_input::check_source_pixels`. 코덱과 같은 픽셀 상한과 같은 오류 글을 DIB 옮기기도 쓴다 (결정 12) |
| `src/win32/win32_clipboard.h`·`.cpp` | 여러 형식 블록을 한 번 열어 모두 넣거나 모두 거두는 `put_clipboard_blocks`(`SetClipboardData` 자리를 test가 바꿔 끼운다), `unicode_text_block`. 그림 클립보드가 같은 열기를 쓰도록 `open_clipboard`·`scoped_clipboard`·`scoped_global_lock`을 헤더로 낸다 |
| `src/win32/win32_image_clipboard.h`·`.cpp` | `ui_image`→`CF_DIBV5` 블록(`dibv5_block`), 요청→블록 목록(`clipboard_data_blocks`), 넣기(`copy_data_to_clipboard`), 그림·글 읽기(`read_clipboard_data`), `has_image` 판정(`clipboard_has_image`) |
| `src/android/android_clipboard.h`·`.cpp` | `read_clipboard_data`, 글 읽기의 그림 항목 거르기 |

## 규칙

**넣기(Win32).** `clipboard_data_copy_request`의 칸마다 블록을 짓고 `put_clipboard_blocks`가 한 번 열어 `EmptyClipboard` 뒤 차례로 넣는다. 하나라도 `SetClipboardData`가 실패하면 넣은 것도 거둔다. 파일 목록의 "둘째 형식이 실패하면 첫째도 거둔다"를 블록 수만큼 넓힌 것이다. 넣는 순서는 "PNG", `CF_DIBV5`, `CF_UNICODETEXT`다. `EnumClipboardFormats`가 이 순서로 내므로 받는 앱이 그림을 먼저 본다. `png`는 앞 8바이트가 PNG 서명일 때만 넣고 아니면 버린다. `CF_DIB`·`CF_BITMAP`은 OS가 `CF_DIBV5`에서 지어 준다. 블록은 즉시 짓는다(결정 4).

**DIBV5 블록.** `read_image_pixels`로 픽셀을 얻는다. SVG 그림은 자기 크기로 한 번 편다. 머리는 `BITMAPV5HEADER`(124바이트), 32비트, `BI_BITFIELDS`, 마스크 R `0x00FF0000`·G `0x0000FF00`·B `0x000000FF`·A `0xFF000000`, `LCS_sRGB`다. 높이는 양수(아래에서 위로)다. 위에서 아래로 쌓은 DIB를 잘못 읽는 앱이 있어서다. 색은 알파를 곱하지 않은 값이다(결정 5).

**읽기(Win32).** 한 번 열어 글과 그림과 번호를 함께 읽는다. 번호는 연 채 읽어 내용과 짝이 맞는다. 글은 `CF_UNICODETEXT`만 보고, 요청의 `max_units`를 넘으면 잘라 넣지 않고 `text_too_large`로 답하며 `html`도 싣지 않는다. 텍스트 칸 붙여넣기와 달리 파일 경로로 대신하지 않는다. 그림은 "PNG", `CF_DIBV5`, `CF_DIB` 순으로 처음 있는 것 하나다. "PNG"는 `encoded`, 나머지는 `dib`다. 블록은 `GlobalSize` 안에서만 읽고 256 MiB를 넘으면 복사하지 않고 `image_too_large`다. 디코더의 바이트 상한과 같은 값이다(image_decode.h 185줄).

**풀기.** `decode_clipboard_image`는 `encoded`를 `decode_image_bytes`에 넘긴다. `dib`는 머리(`BITMAPINFOHEADER`·V4·V5, 12바이트 `BITMAPCOREHEADER`는 `unsupported_format`)를 읽어 24·32비트 `BI_RGB`와 `BI_BITFIELDS`를 직접 RGBA로 옮겨 `make_rgba_image`를 부른다. 코덱이 없다. 머리 안의 색 마스크는 머리가 담은 만큼만 읽는다. 52~55바이트 머리에는 알파 자리가 없어 `BI_ALPHABITFIELDS`여도 알파 없이 읽는다. 넷째를 읽으면 블록 밖이나 픽셀이 알파 마스크가 된다. 팔레트·RLE·16비트 같은 나머지는 14바이트 BMP 파일 머리를 앞에 붙여 `decode_image_bytes`(Skia BMP)에 넘긴다. 머리가 말하는 크기가 블록보다 크면 거절한다. 픽셀 상한(`max_source_pixels`)은 메모리를 잡기 전에 본다. `max_width`·`max_height`는 다 편 뒤 `downscale_image`로 맞춘다.

**알파(읽기).** 알파 마스크가 있으면 곱하지 않은 값으로 읽는다. 32비트 `BI_RGB`는 넷째 바이트를 알파로 보되, 모든 픽셀이 0이면 불투명으로 본다. 그 바이트를 비워 두는 앱이 흔해 그대로 읽으면 그림이 사라진다. 알파 마스크가 있는 `BI_BITFIELDS`도 모든 알파가 0이면 같은 규칙을 따른다(결정 11). 곱한 값을 넣는 앱을 가려내는 규칙은 두지 않는다.

**thread와 비용.** 넣기와 읽기는 UI thread에서 돈다. 넣기는 픽셀 복사와 BGRA 옮기기라 큰 그림(수천만 화소)은 수십 ms다. 읽기는 블록 복사뿐이고 풀기는 앱이 logic thread에서 한다. PNG 인코딩도 앱이 logic thread에서 한다(결정 2).

**변화 알림.** Win32 `post_clipboard_change`(application_window_requests.cpp)가 `has_image`를 채운다. 등록 형식 "PNG"나 `CF_DIB`가 있으면 참이다. `CF_BITMAP`만 넣은 앱도 OS가 `CF_DIB`를 지어 주므로 잡힌다. Android는 지금처럼 알림이 없다. `OnPrimaryClipChangedListener`는 인터페이스라 Java 구현이 든다.

**Android 읽기.** `getPrimaryClip`의 항목을 차례로 본다. 첫 `getText()`가 글이다. 글을 네이티브로 옮기기 전에 `CharSequence.length()`를 물어, 요청의 `max_units`를 넘으면 옮기지 않고 `text_too_large`로 답하며 `html`도 읽지 않는다. 그림은 그대로 읽는다. `getUri()`가 있고 `ContentResolver.getType`이 `image/`로 시작하는 첫 항목을 `openInputStream`으로 연다. 64 KiB `byte[]` 하나로 `read`를 되풀이해 `GetByteArrayRegion`으로 옮기고 256 MiB에서 멈춘다. 형식은 `encoded`다. 다른 앱이 넣은 URI의 읽기 권한은 `getPrimaryClip`이 내준다고 알려져 있다. 읽기는 `android_main` thread에서 하고, 다른 프로세스의 provider가 느리면 그만큼 멈춘다.

**Android 넣기.** 글 칸만 `newPlainText`로 넣고 그림은 버린다. `clipboard_image_copy`가 거짓이라 앱이 "그림 복사"를 감출 수 있다(결정 7).

**접근성·배율·테마·고대비·움직임 줄이기.** 그리는 요소가 없어 해당하지 않는다. 라이브러리가 넣는 기본 문구도 없다. 기본 문구 정책의 대상이 아니다.

## 결정

**1. 공개 모양.** 한 클립에 여러 형식을 싣는 요청이다(`clipboard_data_copy_request`). 하나씩 넣으면 뒤의 것이 앞의 것을 지우므로, 글과 그림을 한 번에 넣으려면 한 요청에 실어야 한다. 새 형식은 구조체 끝에 칸으로 더한다. 플랫폼마다 넣는 칸이 달라 `clipboard_image_copy` 같은 능력 값이 따른다.

**2. 복사가 나르는 그림 값.** `ui_image`와, 앱이 고르는 PNG 바이트다. 창 계층은 픽셀만 읽어 `CF_DIBV5`를 짓고 인코더도 디코더도 링크하지 않는다. PNG를 원하는 앱만 `encode_png`를 logic thread에서 부른다. PNG만 받으면 창 계층이 디코더를 링크해야 하고, "PNG"만 넣으면 DIB만 읽는 앱에 붙지 않는다. `ui_events.h`가 `ui_image`를 값으로 들 수 있게 `ui_image.h`가 따로 있다.

**3. 붙여넣기 풀기 자리.** 플랫폼은 바이트와 꼴만 넘기고 앱이 `decode_clipboard_image`로 푼다. 창 계층에 디코더가 없고 UI thread가 큰 그림에 멈추지 않는다. DIB는 코덱 없이 옮긴다.

**4. Win32 넣는 형식.** "PNG"(앱이 줬을 때)와 `CF_DIBV5`를 즉시 짓는다. 알파를 담고, `CF_DIB`·`CF_BITMAP`은 OS가 지어 준다. 지연 렌더링(`WM_RENDERFORMAT`)은 임자 창이 살아 있어야 하고 그림을 그때까지 쥐어야 해 아끼는 것이 적다. 큰 그림은 메모리를 두 벌 쥔다.

**5. 알파 규칙.** 곱하지 않은 값으로 적고, 읽기는 모두 0인 알파만 불투명으로 고친다. 아이콘 변환과 같은 규칙이다(`icon_from_image.cpp`). 곱한 값을 넣는 앱의 반투명 가장자리는 조금 밝게 읽힌다.

**6. 요청이 다니는 길.** `clipboard_request`에만 있고 logic thread가 `post_clipboard_request`로 넣는다. 그림은 앱 상태라 logic thread가 쥐고 있어, element 액션(`input_action`)과 controller를 거칠 까닭이 없다. 단추는 앱 메시지를 내고 logic thread가 요청을 넣는다.

**7. Android 넣기.** 그림은 읽기만 하고 넣지 않는다. 그림을 넣으려면 `content://` URI를 내주는 provider가 필요하다. 직접 두면 `ContentProvider` 하위 클래스라 Java가 들고, androidx `FileProvider`는 앱 매니페스트와 경로 파일이 들며 설정 실수가 곧 파일 노출이다. `MediaStore`에 넣으면 갤러리에 흔적이 남는다.

**8. Android 글 붙여넣기의 그림 항목.** `getText()`가 없고 URI 형식이 `text/`가 아니면 글이 없다고 본다. 텍스트 칸에 그림 URI가 `content://…` 글로 붙지 않게 한다. 그림만 든 클립보드에서 아무것도 붙이지 않는 Win32와 같다. 주소만 든 URI 항목도 붙지 않으므로, 필요한 앱은 `clipboard_data_paste_request`를 쓴다.

**9. 읽기 상한과 변화 알림.** 고정 256 MiB 바이트 상한과 `has_image`다. 디코더 상한과 같아 넘긴 바이트는 디코더도 받고, 상한을 올려도 디코더가 거절해 얻는 것이 없다. `has_image`는 "그림 붙여넣기" 단추를 켜고 끄는 근거다.

**10. 읽기 상한의 자리.** 공개 헤더 `clipboard_image.h`의 `max_clipboard_image_bytes`다. 모든 플랫폼이 같은 값을 쓰고, 앱이 `image_too_large`를 사람에게 설명할 때 그 수를 읽는다. 바꾸는 손잡이가 아니다(결정 9).

**11. 모두 0인 알파의 범위.** 알파 자리가 있는 32비트 꼴 모두(`BI_RGB`와 알파 마스크가 있는 `BI_BITFIELDS`)에 건다. V5 머리에 알파 마스크만 적고 바이트는 비워 둔 앱의 그림도 사라지지 않는다. 정말로 다 투명한 그림은 불투명하게 읽힌다.

**12. DIB 옮기기의 픽셀 상한.** `image_decode.cpp`가 `image_input::check_source_pixels`를 내고, 코덱 길(`check_native_size`)과 DIB 길이 함께 부른다. 기본 64 M 상한과 오류 글이 한 벌이다. 상한은 메모리를 잡기 전, 머리가 말하는 크기가 블록보다 큰지 보기 전에 본다. 머리만 거대한 블록은 "모자람"이 아니라 "너무 큼"으로 답한다.

**13. 모바일 데모의 요청 길.** 단추가 앱 UI 명령을 내고, delegate(`execute_app_ui_command`)가 host에 `clipboard_data_paste_request`를 넣는다. 모바일 데모의 logic(`mobile_driver`)은 host를 들지 않는다. 붙여넣기는 앱 상태를 싣지 않아 이 길로 충분하고, 앱 상태를 싣는 요청에는 맞지 않는다. 데스크톱 데모는 결정 6대로 logic thread가 넣는다.

## 플랫폼

### Win32

- [application_window_requests.cpp](../src/win32/application_window_requests.cpp)의 `execute_clipboard_request`가 두 요청을 실행하고, `post_clipboard_change`가 `has_image`를, `publish_platform`이 `clipboard_image_copy = true`를 채운다. 읽은 답은 파일 클립보드처럼 훅을 `try`로 감싸 부르고 `post_app_message`로 넣는다.
- 레이어드 표시와 Direct3D 합성 창은 같다. 창을 그리지 않는다.
- `CF_ENHMETAFILE`(벡터 메타파일)과 "image/png" 같은 다른 등록 이름은 읽지 않는다.

### Android

- 모두 기존 framework 클래스(`ClipboardManager`, `ClipData`, `ContentResolver`, `InputStream`)를 JNI로 부르므로 Java 소스는 0줄이다([Android 플랫폼 구조](android-design.md)의 Java 소스 방침). 지역 참조는 [java_vm.h](../src/android/java_vm.h)의 `jni_local_frame`, 예외는 `jni_failed`다.
- [android_app.cpp](../src/android/android_app.cpp)의 `execute_clipboard`가 두 요청을 실행한다. 넣기 요청은 그림 칸을 버리고, 읽기는 `read_clipboard_data`의 답을 훅으로 넘긴다.
- Android 10부터 초점을 가진 앱만 읽고, 12부터 읽을 때 시스템 알림이 뜬다. 글 읽기와 같다.
- 그림 넣기와 변화 알림은 unsupported다(결정 7, 규칙).

## 다른 기능과의 관계

- **서식 글 교환.** `clipboard_data_copy_request`와 `clipboard_data` 끝의 `html` 칸은 [서식 글 교환](rich-edit-exchange-design.md)의 것이다. Win32는 `put_clipboard_blocks`에 "HTML Format" 블록을 `CF_DIBV5`와 `CF_UNICODETEXT` 사이에 더하고, 읽기는 같은 한 번 열기 안에서 읽는다. Android는 `ClipData.newHtmlText`로 글 칸과 함께 넣는다.
- **잉크.** 잉크 그림 복사는 `render_ink_image`가 낸 `ui_image`를 이 요청에 싣는다([ink-design.md](ink-design.md)).

## 확인

- [clipboard_image_tests.cpp](../tests/clipboard_image_tests.cpp)(core): DIB 꼴마다 같은 RGBA가 되는지, 모든 알파 0의 불투명, 짧은 블록과 0·음수 크기의 거절, 픽셀 상한이 메모리 전에 걸리는지, 팔레트 블록의 BMP 길, `encoded`가 `decode_image_bytes`와 같은지.
- [win32_image_clipboard_tests.cpp](../tests/win32_image_clipboard_tests.cpp): `CF_DIBV5` 블록의 머리와 픽셀, 블록 순서와 PNG 서명. `[system]` 태그 test는 실제 클립보드에 쓰므로 [파일 클립보드 테스트](file-clipboard-design.md#win32-클립보드-테스트)와 같이 격리된 데스크톱에서 `LUIL_CLIPBOARD_TESTS=1`로 허용할 때만 실행한다. 되읽은 픽셀, 읽는 순서, `CF_BITMAP`만 넣은 `has_image`, 실패하는 블록을 주입했을 때 앞 블록도 거두는지를 본다.
- [app_host_tests.cpp](../tests/app_host_tests.cpp): 두 요청이 `post_clipboard_request`로 들어가 `take_clipboard_requests`로 나온다.
- [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp)(core): 붙여넣기 결과의 상태별 이름.
- Android 10부터 초점을 가진 앱만 클립보드를 읽으므로, 초점이 없는 기기 시험 실행기에서는 JNI 읽기가 막힐 수 있다.

## 범위 밖

- Android 그림 넣기와 클립보드 변화 알림(결정 7, Java 필요).
- RTF 형식([서식 글 교환](rich-edit-exchange-design.md) 결정 8). 벡터 메타파일과 SVG 형식. 그림 파일 경로(`CF_HDROP`)를 그림으로 읽는 일은 파일 클립보드가 맡는다.
- 지연 렌더링과 넣기 결과를 앱에 돌려주는 답. 글·파일 복사처럼 결과가 없다.
- 움직이는 그림. 첫 장만 다룬다.

## macOS

넣기는 한 항목에 PNG(앱이 지어 준 것, 없으면 픽셀을 ImageIO로 지은 것)와 TIFF, HTML, 글을 함께 싣는다. 읽기는 PNG를, 없으면 TIFF를 PNG로 옮겨 `encoded`로 준다 (Skia 코덱에는 TIFF가 없다). 옮길 때 원본의 방향 태그를 픽셀에 적용해 편다. 글이 요청의 `max_units`를 넘으면 UTF-8로 옮기지 않고 `text_too_large`와 길이로 답하며 `html`도 싣지 않는다. 그림은 그대로 싣는다. iOS도 같다. `clipboard_image_copy`가 참이다 ([`macos_clipboard.mm`](../src/macos/macos_clipboard.mm)).

iOS의 읽기는 PNG가 없으면 실린 그림 형식(JPEG·HEIC·TIFF 등) 가운데 첫 것을 PNG로 옮긴다. 옮긴 PNG에는 방향 정보를 싣지 않으므로 원본의 방향 태그를 픽셀에 적용해 편다. 같은 사진을 파일로 열 때(디코더가 방향을 지킨다)와 결과가 같아야 한다 ([`ios_clipboard.mm`](../src/ios/ios_clipboard.mm)).

PNG로 옮기는 일은 그림을 통째로 펴고, 창 thread의 붙여넣기 길에서 돈다. 압축 바이트 상한은 편 크기를 묶지 못한다 — 단색 그림은 몇 MB로 수억 픽셀이 된다. 그래서 옮기기 전에 헤더의 가로·세로만 읽어(`CGImageSourceCopyPropertiesAtIndex`) 64 M 픽셀을 넘으면 풀지 않고 `image_too_large`로 답한다. 헤더를 읽지 못한 그림은 옮기지 않는다. 상한은 디코더의 기본 원본 상한과 같은 값이고, 앱이 `max_source_pixels`를 올려도 이 길에는 닿지 않는다 (창 계층은 그 값을 모른다). PNG로 실린 그림은 펴지 않고 그대로 넘기므로 디코더가 앱의 상한을 건다. 규칙은 [`clipboard_picture.h`](../src/macos/clipboard_picture.h)다.
