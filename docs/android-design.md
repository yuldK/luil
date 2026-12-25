# Android 플랫폼 구조

luil이 Android(arm64-v8a)에서 서는 층과 경계, 그 모양을 고른 까닭을 적는다. 기능마다의 계약은 그 기능의 문서가 맡는다.

## 층

| 자리 | 내용 |
| --- | --- |
| `include/luil/{ui,text,theme,messaging}`, `src/{ui,text,theme}` | 플랫폼을 모르는 층 |
| `include/luil/app/` | 플랫폼 중립 host API (`app_host`, `ui_frame`, `logic_driver`) |
| `src/host/` | 플랫폼이 함께 쓰는 host 구현. frame 그리기, 테마 해석, 렌더러 전환 정책, popup 조정, 글꼴 registry, 포인터 시퀀스 |
| `include/luil/android/`, `src/android/` | Android 진입점과 플랫폼 구현 |

`luil_core`는 플랫폼을 모르는 층과 `src/host/`를 담고, `luil`은 플랫폼 소스와 net을 담아 `luil_core`를 PUBLIC으로 링크한다. 소비자는 어느 플랫폼에서나 `luil::luil`을 쓴다. 대상은 [빌드 체계](concepts/build-system.md)에 있다.

**창과 표면은 하나의 가상 클래스로 추상하지 않는다.** Win32는 창 여러 개, 비클라이언트 caption, popup마다 HWND를 쓰고, 모바일은 표면 하나에 수명 주기 이벤트가 있다. 둘을 같은 interface에 넣으면 어느 쪽에도 맞지 않는다. 플랫폼은 진입점 하나와 UI thread를 갖고 공유 코드를 가져다 쓰며, core가 요구하는 서비스만 구현한다.

옛 헤더 `luil/win32/app_host.h`는 새 헤더의 타입을 0.2.0에서 지울 별칭으로 내보낸다. 이 헤더도 0.2.0에서 없어진다. 옛 이름을 쓰는 자리에는 경고가 나고, 별칭으로 빌드되지 않는 꼴과 경고를 끄는 정의는 [옛 이름](concepts/consumer-contract.md#옛-이름)에 있다.

## 플랫폼 경계

| 경계 | 모양 |
| --- | --- |
| 실행 루프와 깨우기 | `android_main` thread가 UI thread다. 깨우기는 `ALooper`에 건 fd로 온다 |
| 창과 표면 | 플랫폼 내부다. 공유 코드는 `frame_state`를 받아 그린다 |
| 렌더러 | core의 `skia_renderer`와 `renderer_host`에 플랫폼이 생성 함수(`renderer_factories`)를 넘긴다. Vulkan이 먼저이고 실패하면 CPU로 물러선다 ([렌더링](concepts/rendering.md)) |
| 글꼴 | core의 registry가 cache·자물쇠·대체 규칙을 갖고, 플랫폼은 `font_source` 하나(`platform_font_source()`)를 정의한다 |
| 자산 | interface를 두지 않는다. codicon 글꼴은 빌드가 바이트 배열로 만들어 라이브러리에 싣는다. 앱이 APK assets에 넣는 단계가 없다 |
| 시스템 외양 | 해석은 core가 하고 플랫폼은 OS 값을 읽어 넣기만 한다 |
| 배율 | `density / 160`이라 논리 픽셀 1이 1dp다 |
| 터치 설정 | 길게 누름 시간과 이동 허용 거리를 `ViewConfiguration`에서 읽어 앱이 준 설정 위에 덮는다. 앱이 끈 몸짓은 구성 변경 뒤에도 꺼져 있다 ([터치·펜 입력](touch-pen-input-design.md#런타임-설정)) |
| 안전 영역 | host가 시스템 막대와 컷아웃을 비켜 tree를 놓고, 배경은 표면 전체에 칠한다 |
| 텍스트 입력 | `text_input_host`가 초점 대상, 확정 문서, 표면 좌표의 범위 사각형, 조합·편집 게시를 맡는다. TSF와 GameTextInput이 같은 창구를 쓴다 ([텍스트 입력](concepts/text-input.md)) |
| popup | 주 표면 안의 layer로 그린다 ([Popup overlay 표면](popup-overlay-design.md)) |
| 네트워크 | `HttpURLConnection`을 JNI로 부른다 ([HTTP client](http-client-design.md)) |
| 플랫폼 성질 | `current_ui_platform()`으로 앱이 데스크톱 caption과 모바일 앱 바를 가른다 ([모바일 앱 바](app-bar-design.md)) |

GPU API가 플랫폼마다 달라도 앱이 같은 값을 쓰도록 `renderer_mode::gpu`가 "이 플랫폼의 GPU 경로"를 뜻한다. `direct3d`는 Windows에서 `gpu`와 같다.

입력기 연동은 칸의 글 전체를 65,536바이트 버퍼로 주고받는다. modified UTF-8로 65,520바이트를 넘는 칸은 화면 키보드로 고치지 못하고 앱에 알린다 ([텍스트 입력](concepts/text-input.md#android-ime)).

### 실행 중 실패

worker 정지, 그리기 실패, 화면 남기기 요청은 모두 `app_delegate::on_runtime_failure`로 앱에 간다. 부르는 규칙은 [스레드 모델](concepts/threading-model.md#실행-중-실패)에 있고, 차례를 지키는 것은 [`runtime_failure_queue`](../src/android/runtime_failure_queue.h)다. 난 자리에서는 쌓기만 하고 이벤트 루프의 한 차례가 끝난 자리에서 하나씩 낸다.

- **표면이 하나라 그리기 실패는 모두 `fatal`이다.** 실행 중에 선 창의 렌더러를 만들지 못한 것도 같다. `automatic`은 CPU로 물러선 뒤에도 그리지 못했을 때다. 실패한 뒤로는 그리지 않고, 훅이 돌아오면 Activity를 끝낸다.
- 크기 변경의 실패는 바로 알리지 않는다. 이어지는 그리기가 새 크기로 다시 맞춰 보고, 그것도 실패하면 알린다.
- 시스템이 표면을 거두는 중에 난 그리기 실패는 알리지 않는다. 홈으로 나가거나 화면을 돌릴 때 그릴 표면이 먼저 사라질 수 있고, 새 창이 서면 다시 그린다.
- **화면 남기기와 녹화는 지원하지 않는다.** 요청마다 `capture_failed`로 답해, 앱이 저장된 줄로 알고 기다리지 않는다.
- **앱이 받지 않은 `fatal` 실패는 시스템 Toast로 알리고 Activity를 끝낸다.** 다른 host의 알림 상자처럼 실패의 글을 그대로 보인다. 상자 대신 Toast인 것은 답을 기다릴 화면이 없어서다. Toast는 Activity가 끝나도 시스템이 보인다. 앱이 자기 말로 알리려면 훅에서 참을 돌려준다. `fatal`이 아닌 실패는 logcat에만 남는다.
- `fatal` 실패를 냈으면 `run_application`이 1을 돌려준다. 앱이 받았는지와 관계없다.

### 키 코드

영문자·숫자는 이름 있는 `key_code`라 플랫폼 사이에서 같다. 그 밖의 키는 `first_platform_key + 네이티브 코드`이고 **플랫폼마다 뜻이 다른 불투명 값**이다. 바이너리 하나는 플랫폼 하나에서만 돌아 값이 겹쳐도 문제가 없다.

- Android는 `AKEYCODE_*`를 이름 있는 키로 먼저 옮기고 나머지를 `first_platform_key + AKEYCODE`로 보낸다.
- 공개 헤더의 `alphanumeric_key_code(vk)`와 `platform_key_code(vk)`는 VK가 ASCII라는 가정을 담은 Win32 호환 함수다. Android 입력은 쓰지 않는다.
- Backspace는 Win32와 같게 `character_typed_event{0x08}`로 보낸다.

### 없는 기능

앱은 [`ui_platform::capabilities`](../include/luil/ui/ui_platform.h)로 묻고 단추를 감춘다. Android host는 `webviews`, `screen_capture`, `topmost`, `fullscreen`, `webview_profile_isolation`이 거짓이다. 그래도 앱이 낸 요청은 조용히 버리지 않는다.

- **웹뷰**는 실은 것마다 `creation_failed`(`not_built`)를 한 번 알린다. 웹뷰를 뺀 구성의 Windows와 같은 규칙과 같은 함수([`report_unhosted_webviews`](../src/host/popup_reconcile.h))라, 앱이 그 사건에 건 대신할 길(바깥 브라우저로 열기 등)이 그대로 돈다. 새 갈래를 만들지 않은 것은 앱이 할 일이 같아서다.
- **`ui_frame::fullscreen`·`topmost`**가 참인 frame과 **`ui_command::window_toggle_fullscreen`** 명령은 각각 logcat에 한 번 남기고 무시한다. 시스템 막대를 숨기는 것은 `ui_frame::device`다 ([기기 요청](device-request-design.md)).

## 앱 host와 패키징

앱 host는 AGDK의 GameActivity 위에 선다. 한글 조합을 받으려면 `View.onCreateInputConnection`을 재정의해야 하는데, 클래스를 재정의하는 일은 JNI로 할 수 없다. GameActivity와 GameTextInput이 그 부분을 컴파일된 AAR로 준다. NativeActivity에는 그 길이 없다.

- luil 라이브러리는 Gradle 없이 CMake만으로 선다. GameActivity의 정적 라이브러리도 prefab을 거치지 않고 CMake가 직접 링크한다. Gradle은 세워진 네이티브 라이브러리와 AAR을 APK로 싸기만 한다.
- GameActivity의 두 절반은 핀(`third_party/game-activity-prep.json`) 하나의 판이어야 한다. Java 절반은 Gradle이 핀의 판번으로 받고, 네이티브 절반은 configure가 설치본의 `VERSION.json`(판번과 아카이브 SHA-256)을 핀과 대조해 다르면 멈춘다. 파일이 있는지만 보면 핀을 올리고 다시 받지 않은 빌드가 성공하고 실행 중에야 JNI 서명이 어긋난다.
- Skia 패키지가 정한 ABI(arm64-v8a), API 하한, 정적 libc++와 어긋나면 링크는 되어도 기기에서 깨진다. configure가 먼저 검사한다.
- 창은 홈, 화면 끄기, 다른 앱으로 갈 때마다 사라졌다 다시 생긴다. 창이 사라지면 표면만 버리고 logic과 GPU 장치는 남긴다.
- 회전·크기·밀도·어두운 모드 변경은 매니페스트의 `configChanges`로 받아 Activity를 다시 만들지 않는다. 다시 만들면 네이티브 상태가 처음부터 다시 선다.
- 시스템은 `onDestroy` 없이 프로세스를 끝낼 수 있다. 앱은 종료가 아니라 수명 주기 메시지에서 저장한다.
- **프로세스에 Activity는 하나다.** 메인 thread 다리, IME 깨우기, popup·뒤로 가기·볼륨 키 상태가 프로세스에 하나라, 앱의 Activity에는 `android:launchMode="singleTask"`가 있어야 한다. `launchMode` 없이 파일 열기·공유를 받는 intent-filter를 더하면 다른 앱의 task에 둘째 Activity가 선다. 상태를 Activity마다 나누는 것보다 하나로 요구하는 쪽이 작고 섞일 일이 없다. 대신 같은 앱을 여러 창으로 띄울 수 없고, 홈 아이콘으로 다시 열면 그 task에서 Activity 위에 올렸던 화면(예제의 라이브러리 고지 화면)은 닫힌다.
  - 둘째가 서면 [`main_thread.cpp`](../src/android/main_thread.cpp)가 다리를 놓지 않고 적어 두며, 둘째의 `run_application`이 아무것도 세우지 않고 끝낸다. glue의 생성은 거르지 않으므로 앱의 `android_main`은 `run_application` 앞까지 돈다.
  - 앞 Activity가 끝나는 중(`isFinishing`)이면 둘째로 보지 않고 새 Activity가 다리를 넘겨받는다.
- 끝낸 Activity의 `android_main`은 `onDestroy`를 받을 때까지 살아 있어, 곧바로 다시 띄우면 새 Activity와 겹친다. 프로세스에 하나뿐인 값(IME 깨우기 fd, 키 차지, 대체 글꼴, 강조색)은 뒤에 선 application이 주인이고, 주인이 아닌 application은 그 값을 쓰지도 거두지도 않는다.

### Java 소스 방침

프레임워크 기능은 C++에서 JNI로 프레임워크 클래스를 바로 부른다. 클립보드, HTTP, 소프트 키보드, inset이 그렇다. **Java 클래스를 새로 써야 하는 기능은 넣지 않는다.** 소비자의 APK에 Java 소스와 빌드 단계를 더하지 않으려고 그렇게 한다.

예외는 WebSocket 전송부(`src/android/java`) 하나다. 쓰는 앱만 그 폴더를 Gradle source에 더한다 ([WebSocket 연결](selected-nodes.md#websocket-연결)).

창의 장식처럼 Java 메인 thread에서만 바꿀 수 있는 것은 [`main_thread.h`](../src/android/main_thread.h)의 다리로 넘긴다. 링크의 `--wrap=GameActivity_onCreate`로 생성 함수를 먼저 받아 메인 looper에 깨우기 fd를 건다. `luil::luil`을 링크하면 따라오고 소비자가 할 일은 없다.

## 기기에서 도는 test

`CROSSCOMPILING_EMULATOR`에 [`adb_run.cmake`](../cmake/android/adb_run.cmake)를 걸어 CTest와 Catch2의 test 발견이 기기의 실행 파일을 그대로 부른다. test 목록이 데스크톱과 같다. JNI가 필요한 test는 공유 라이브러리로 세워 `app_process`가 띄운 JVM 안에서 돌린다. 셸 권한으로 돌므로 앱의 권한과 평문 통신 정책은 이 test가 보지 않는다.
