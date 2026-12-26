# 소비자 계약

앱은 자신의 상태와 메시지를 정의하고 세 경계로 luil에 연결한다. 최소 구성은 [`hello`](../../examples/hello/)를, 기능별 구성은 [`demo`](../../examples/demo/)를 참고한다.

| 구현 | 실행 위치 | 책임 |
| --- | --- | --- |
| `luil::logic_driver` | 주로 logic | 메시지 처리, 불변 `ui_frame` 생성, 종료와 시간에 따른 상태 변경 |
| `luil::interaction_policy` | 주로 input | 텍스트 대상 식별, 편집·조합 메시지 변환, 휠·키·초점 이동 라우팅 |
| `luil::window_delegate` | UI | 앱 UI 명령, 창 배치·크기 통지, 파일 드롭 |

`app_host`가 input·logic 스레드와 채널을 조립하고, `run_application_window()`의 호출자가 UI 스레드를 맡는다. driver와 policy는 사용 중에 살아 있어야 한다. driver의 `cancel()`, `make_close_message()`, `shutdown_completed()`, `stop_workers()`는 종료할 때 UI에서 logic 스레드가 도는 동안 호출되므로 스레드 안전해야 한다. 특히 `stop_workers()`가 worker를 멈추는 사이에도 `handle`·`tick`·`make_frame`이 돌 수 있다. policy의 TSF·클립보드 변환 경로와 게시된 tree의 액션도 UI에서 실행될 수 있다. 메시지 변환은 앱의 mutable 상태를 직접 수정하지 않도록 작성한다.

host API(`app_host`, `logic_driver`, `ui_frame`, `ui_popup`, `ui_window`, `window_placement`, 웹뷰 값)는 플랫폼을 가리지 않으므로 [`luil/app/`](../../include/luil/app/)에 있고 네임스페이스는 `luil`이다. 옛 경로 `luil/win32/app_host.h`·`webview.h`·`renderer_policy.h`는 새 헤더를 들이고, 옛 이름 `luil::win32::logic_driver` 등은 별칭으로 남는다. 옛 경로의 세 헤더와 별칭은 0.2.0에서 지운다 ([옛 이름](#옛-이름)). 새 코드는 새 경로와 이름을 쓴다.

`luil/app/app_host.h` 하나를 include하면 host API가 모두 들어온다. 그 헤더에는 `logic_driver`와 `app_host`가 있고, frame에 싣는 값과 그 계약은 갈래마다의 헤더로 나뉘어 있다. 한 갈래의 선언과 설명을 한 파일에서 읽고 고치게 하려는 것이다. 각 헤더는 혼자서도 서므로 그 값만 쓰는 곳은 그것만 include해도 된다.

| 헤더 | 담는 것 |
| --- | --- |
| [`ui_frame.h`](../../include/luil/app/ui_frame.h) | `ui_frame`, 초점 요청 |
| [`ui_window.h`](../../include/luil/app/ui_window.h) | 보조 창 `ui_window`, 화면 닻 |
| [`ui_popup.h`](../../include/luil/app/ui_popup.h) | `ui_popup`, 닫힘 계기, 시스템 항목 앵커, 크기 통지 |
| [`docked_surface.h`](../../include/luil/app/docked_surface.h) | 도킹 표면, 화면 사각형, 모니터 |
| [`window_values.h`](../../include/luil/app/window_values.h) | 창 배치, 배경 효과 |
| [`device_request.h`](../../include/luil/app/device_request.h) | 기기 요청, 권한 값 |
| [`background_work.h`](../../include/luil/app/background_work.h) | 배경 작업 시간 |

데스크톱 창의 값·보고·훅(`window_delegate`, `window_position`, `window_presentation`, 배경 효과·작업 표시줄·점프 목록·알림 영역 아이콘·전역 단축키의 상태와 보고)은 Windows와 macOS host가 함께 쓰므로 [`luil/app/window_delegate.h`](../../include/luil/app/window_delegate.h)에 있고 네임스페이스는 `luil`이다. 옛 이름 `luil::win32::window_delegate` 등도 같은 별칭으로 남는다. 창 자리 도우미 `parse_window_position`·`placement_in_screen_range`도 이 헤더의 것이고 Windows·macOS·iOS에 구현이 있다.

`luil::win32`에 남은 것 가운데 일부는 이름과 달리 Windows 밖에서도 선다. 끌기 데이터 도우미([`drop_data.h`](../../include/luil/win32/drop_data.h))는 Windows와 macOS에 구현이 있다. [`media_player`](../../include/luil/win32/media_player.h)는 Windows와 macOS, [`video_frame_player`](../../include/luil/win32/video_frame_player.h)는 Windows·macOS·iOS에 구현이 있다. 구현이 없는 플랫폼에서는 선언은 컴파일되고 부르면 링크가 실패한다.

앱별 element kind는 `application_element_kind(index)`로 정의한다. 액션은 `make_message_action(intent)` 또는 `make_app_action(intent)`로 앱 메시지를 반환한다. input controller가 클릭을 확정하면 `logic_driver::handle(app_message)`가 상태를 바꾸고 `make_frame()`이 새 frame을 만든다. logic이 게시한 frame을 UI가 받아 다시 그린다.

### 옛 이름

`luil::win32`의 옛 이름은 새 타입 자체를 가리키는 별칭이고 **0.2.0에서 지운다**. 옛 이름과 새 이름의 코드는 섞여도 맞는다. 옛 이름을 쓰면 컴파일러가 지우는 판과 새 이름을 `deprecated` 경고로 알린다.

- **대상.** `luil/win32/app_host.h`의 `app_host`, `logic_driver`, `popup_dismiss_reason`, `ui_frame`, `ui_popup`, `ui_window`, `window_placement`, `luil/win32/webview.h`의 웹뷰 값 여섯, `luil/win32/win32_window.h`의 `window_delegate`, `window_position`, `window_presentation`과 상태·보고 타입 열, 함수 `parse_window_position`·`placement_in_screen_range`다. 두 함수의 옛 이름은 표시를 달 수 없어 경고 없이 남았다가 함께 없어진다. `window_config`, `run_application_window`처럼 `luil::win32`에 남은 이름은 그대로다.
- **경고를 오류로 보는 앱**(`/WX`, `/sdl`, `-Werror`)은 옛 이름을 쓴 자리에서 빌드가 멈춘다. `/sdl`은 `/WX` 없이도 이 경고를 오류로 올린다.
- **푸는 법.** `luil::win32::`를 `luil::`로 바꾼다. 곧바로 바꿀 수 없으면 앱의 target에 `LUIL_KEEP_OLD_NAMES`를 정의해 경고를 끈다. 이 정의도 옛 이름과 함께 0.2.0에서 없어진다. `luil/win32/app_host.h`, `luil/win32/webview.h`, `luil/win32/renderer_policy.h`의 include도 `luil/app/`의 같은 이름으로 바꾼다. 이 세 헤더도 0.2.0에서 없어지고, include에는 경고가 나지 않는다.
- **딸려 들어오던 include.** [`luil/macos/macos_app.h`](../../include/luil/macos/macos_app.h)는 `luil/win32/win32_window.h`도 함께 들인다. 이 include도 옛 이름과 함께 0.2.0에서 없어진다. 그 헤더의 이름을 쓰는 앱은 스스로 들인다.
- **고쳐야 빌드되는 꼴.** `namespace luil::win32 { class logic_driver; }` 같은 전방 선언은 별칭을 다시 선언할 수 없어 깨진다. 앱이 `luil::win32`에 둔 함수를 옮겨 간 타입의 인자만으로 한정 없이 부르면 찾지 못하고(인자의 네임스페이스가 `luil`로 바뀌었다), `using namespace luil;`을 쓰는 소스에 같은 이름의 앱 타입이 있으면 모호해진다. 새 헤더를 include하고 이름을 한정한다.
- **clang에서만 깨지는 꼴.** `friend class luil::win32::X;`, `class luil::win32::X*`처럼 `class`·`struct`·`enum`을 붙인 옛 이름은 경고가 아니라 오류다. `LUIL_KEEP_OLD_NAMES`를 정의하면 빌드된다. `using enum luil::win32::X;`는 어디서나 된다.
- **경고가 나지 않는 자리.** MSVC는 상속 목록(`: public luil::win32::window_delegate`)과 `이름::값` 꼴(`luil::win32::tray_status::shown`), 값을 만드는 꼴(`luil::win32::window_position { … }`)에서 알리지 않는다. 경고가 없다고 옛 이름이 없는 것은 아니므로 `luil::win32::`를 찾아 함께 바꾼다.
- `using namespace luil::win32;`를 둔 소스와 `namespace luil::win32` 안의 코드는 한정 없이 쓴 이름에도 경고가 난다. 앞의 소스가 `using namespace luil;`도 함께 두었으면 MSVC는 알리지 않는다.

luil의 라이브러리와 시험은 이 정의를 걸고 짓고, 예제와 설치본에는 싣지 않는다.

## 빌드와 실행 파일 리소스

소스 트리를 포함하는 소비자는 `luil::luil`을 링크한다. 실행 파일에는 Codicons와 luil의 MIT 라이선스·제3자 고지를 담은 `.rc` 조각도 필요하다. [`examples/CMakeLists.txt`](../../examples/CMakeLists.txt)와 같은 순서로 생성한다.

```cmake
add_subdirectory(third_party/luil)
set(app_notices "${CMAKE_CURRENT_BINARY_DIR}/third_party_notices.txt")
set(app_resources "${CMAKE_CURRENT_BINARY_DIR}/luil_resources.rc")
luil_generate_third_party_notices("${app_notices}")
luil_configure_resource_script("${app_resources}" "${app_notices}")
target_sources(my_app PRIVATE "${app_resources}")
target_link_libraries(my_app PRIVATE luil::luil)
```

이 코드는 `my_app` 실행 파일이 이미 정의된 위치에서 사용한다. 리소스 생성 함수가 읽는 luil의 디렉터리(`LUIL_SOURCE_DIRECTORY`, `LUIL_ASSET_DIRECTORY`, `LUIL_NLOHMANN_JSON_ROOT`)는 luil이 캐시에 두므로 소비자가 정하지 않는다. `LUIL_SKIA_ROOT`와 `LUIL_WEBVIEW2_ROOT`는 라이브러리 구성에서 선택한 캐시 값을 사용한다. 앱의 아이콘·manifest·버전 리소스는 별도로 더한다. 부모 프로젝트는 RC 언어를 사용할 수 있어야 하며 Skia와 같은 정적 CRT(`/MT`, Debug는 `/MTd`)를 설정해야 한다. 라이브러리를 하위 프로젝트로 포함할 때 luil은 소비자의 CRT 설정을 바꾸지 않는다.

모든 라이브러리 구성에 Skia와 nlohmann/json이 필요하다. Skia는 clang-cl로 컴파일된 것이어야 하며 configure가 패키지의 `toolchain.json`으로 확인한다. 소비자 자신의 컴파일러는 MSVC 그대로이고 clang 설치는 필요하지 않다 ([Skia 빌드 준비](../skia-build.md)). WebView2 SDK는 `LUIL_ENABLE_WEBVIEW`를 켠 구성에 필요하며, 끈 구성은 SDK 없이 빌드되고 웹뷰는 placeholder로 남는다. `LUIL_ENABLE_DIRECT3D=OFF`(CPU 전용) 구성은 웹뷰도 기본으로 끈다. 설치본의 `luil-config.cmake`는 두 값을 `LUIL_ENABLE_DIRECT3D`, `LUIL_ENABLE_WEBVIEW`로 알린다.

Skia 패키지의 기능별 아카이브를 쓰는 기능은 넷이고 모두 기본은 끈다: `LUIL_ENABLE_SVG`, `LUIL_ENABLE_TEXT_SHAPING`, `LUIL_ENABLE_AVIF`, `LUIL_ENABLE_LOTTIE` ([Skia 빌드 준비](../skia-build.md#기능별-아카이브)). 끈 기능은 아카이브를 링크하지 않고 고지에도 싣지 않으며, 공개 API는 그대로 남아 `unsupported_format`으로 답한다. 켠 기능은 기능별 아카이브가 든 패키지를 요구한다. 설치본의 `luil-config.cmake`는 네 값을 같은 이름으로, 켠 Skia 기능의 목록을 `LUIL_SKIA_FEATURES`로 알린다. 텍스트 모양 잡기는 실행 시점에 플랫폼 ICU(Windows 10 1903, Android 12)를 열고, 없으면 모양 잡기 없이 그린다 ([SVG와 Lottie](../vector-image-design.md)).

### 의존성 설치본의 대조

configure는 Skia·WebView2 설치본 가운데 받기 스크립트가 만든 것(`VERSION.json`이 있는 폴더)을 핀과 대조하고, 다르면 멈춘다 ([구성 검사](../skia-build.md#구성-검사)). 설치 패키지는 luil을 빌드할 때의 핀을 config 옆에 싣고 `LUIL_SKIA_ROOT`·`LUIL_WEBVIEW2_ROOT`의 설치본을 그것과 대조한다. luil 라이브러리를 컴파일한 것과 다른 Skia로 앱을 링크하지 않게 하기 위해서다. 다른 판을 일부러 쓰는 소비자는 `find_package(luil)` 전에 `LUIL_CHECK_DEPENDENCY_PINS`를 `OFF`로 둔다. 그 값으로 빌드한 luil의 설치본은 기본이 `OFF`다. 손으로 빌드한 트리에는 `VERSION.json`이 없어 켠 채로도 지나간다.

### 판 호환

1.0 전의 minor 판은 API를 깨뜨릴 수 있다. 그래서 설치 패키지는 **같은 minor만** 호환이라고 답한다. `find_package(luil 0.1)`은 설치된 0.1의 뒤 patch를 받아들이고 0.2는 configure에서 거절한다. 소비자는 minor를 올릴 때 요청하는 판번을 함께 올린다. 1.0부터는 같은 major를 호환으로 본다 ([`install.cmake`](../../cmake/install.cmake)). `add_subdirectory`로 들인 소비자는 판번 검사를 거치지 않으므로 핀을 올릴 때 직접 확인한다.

## AddressSanitizer를 건 앱

앱에 `/fsanitize=address`를 걸면 **ASan을 건 target마다 `luil_match_skia_asan_layout(<target>)`를 부른다.** `find_package(luil)`이나 `add_subdirectory` 뒤에서 쓸 수 있다.

```cmake
target_compile_options(my_app PRIVATE /fsanitize=address /Zi)
target_link_libraries(my_app PRIVATE luil::luil)
luil_match_skia_asan_layout(my_app)
```

Skia 패키지와 설치한 luil 라이브러리는 ASan 없이 지은 것이다. 그대로 두면 두 가지가 어긋난다.

- Skia의 `SkTArray`는 ASan으로 컴파일하면 멤버가 하나 늘어, 그것을 품은 형의 크기와 멤버 자리가 라이브러리와 달라진다. 링크는 되고 실행 중에 남의 자리를 읽는다. 함수는 [skia_asan_layout.h](../../cmake/compiler/skia_asan_layout.h)를 그 target의 모든 소스 맨 앞에 들여 배치를 맞춘다.
- 표준 라이브러리의 컨테이너 주석이 켜진 개체는 꺼진 라이브러리와 링크되지 않는다 (LNK2038). 함수는 `_DISABLE_STL_ANNOTATION`을 정의한다. 그래서 `vector`의 size와 capacity 사이를 읽는 오류는 잡지 못한다.

컴파일 옵션은 소비자가 건다. 패키지 구성은 그 옵션을 알 수 없어 자동으로 붙이지 않는다. 함수가 받는 target은 luil이나 Skia를 링크해 Skia의 include 경로를 가진 것이다. luil을 링크하지 않고 Skia만 링크한 target에는 `/utf-8`도 건다. 들이는 헤더가 UTF-8이고 `/utf-8`은 luil의 target이 전하므로, 없으면 시스템 코드 페이지에 따라 C4819 경고가 난다. luil을 링크하지 않는 ASan target이 같은 실행 파일에 들면 거기에는 `_DISABLE_STL_ANNOTATION`만 정의한다. `add_subdirectory`로 들이며 luil까지 계측하면 `luil_match_skia_asan_layout(luil::skia)`도 불러 luil의 소스에 같은 것을 건다. Debug의 `/RTC1`은 `/fsanitize=address`와 함께 설 수 없으므로 최적화한 구성에서 건다.

## 제3자 고지

luil을 링크한 앱에는 다른 사람이 만든 코드와 자산이 함께 들어간다. 그 라이선스 원문을 앱과 함께 배포하는 것은 플랫폼에 상관없이 앱의 몫이다. luil 자체 소스와 문서는 [MIT 라이선스](../../LICENSE)를 따르고, Codicons와 의존성에는 각 원본의 라이선스가 적용된다.

`luil_generate_third_party_notices(<출력 파일>)`은 모든 플랫폼에서 원문을 모아 글 파일 하나를 만든다. `add_subdirectory`로 들인 소비자도 디렉터리 변수를 정하지 않고 부른다. 함수는 출력 파일 옆에 중간 파일(`skia_notices.md`)도 쓰므로 번들이나 APK에 통째로 싣는 폴더를 출력 자리로 잡지 않는다.

| 대상 | 생성 파일에 담기는 것 | 앱이 싣는 자리 |
| --- | --- | --- |
| 모든 플랫폼 | Skia와 그에 묶인 구성 요소(core와 켠 기능), luil, Unicode 데이터, MD4C, nlohmann/json, Codicons | 아래 |
| Windows | 웹뷰를 켠 구성의 WebView2 SDK | 실행 파일 resource (`luil_configure_resource_script`의 `.rc` 조각) |
| Android | GameActivity와 AppCompat (Apache License 2.0) | APK assets |
| macOS·iOS | 위의 공통 항목 | 번들 자원 |

Windows 밖에서는 파일을 싣는 것에 더해 사용자가 읽을 수 있는 화면도 앱이 만든다. luil의 예제는 이렇게 싣는다.

- **Android.** CMake가 만든 글을 assets에 싣고 [`NoticesActivity`](../../examples/android/app/src/main/java/io/github/yuldk/luil/examples/NoticesActivity.java)가 보여 준다.
- **iOS.** 번들 뿌리에 `third_party_notices.txt`를 싣고, 설정 앱의 **Third-party notices** 하위 화면이 같은 글을 보인다. 그 화면의 `ThirdPartyNotices.plist`는 `luil_ios_write_settings_notices`([`cmake/ios/settings_notices.cmake`](../../cmake/ios/settings_notices.cmake))가 문단 경계에서 묶음을 나눠 짓는다. `FooterText` 하나에 전문을 넣으면 설정 앱이 긴 글 전체를 view 하나로 그려야 해서다.
- **macOS.** `Contents/Resources/third_party_notices.txt`에 싣는다. 앱이 `macos::application_config::notices_menu_title`에 이름을 주면 host가 앱 메뉴에 그 이름의 항목을 세워 파일을 기본 편집기로 연다. 이름을 주지 않으면 항목이 서지 않으므로, 앱이 정보 창 같은 화면을 따로 만든다.

생성 파일에 **없는** 것은 앱이 더한다.

- Rust 표준 라이브러리의 고지는 HTML이라 글 파일에 들어가지 않는다. Skia 패키지의 `licenses/rust/COPYRIGHT-library.html`을 함께 싣는다.
- libsmb2는 [SMB](#smb)의 조건대로 따로 싣는다.
- Android의 AppCompat은 다른 AndroidX·Kotlin 라이브러리를 끌어오고, 앱이 더한 Gradle 의존성도 APK에 실린다. 앱의 의존성 목록과 대조한다.

목록에 FreeType이 있으면 그 라이선스(FTL)가 제품 문서에 FreeType을 밝히라고 요구한다. 권하는 문구는 생성 파일의 Skia 머리말에 있다.

원문은 luil과 각 의존성의 소스 트리나 패키지에서 읽는다. 설치 패키지에서는 luil의 원문이 share/luil/LICENSE.luil에 있다. Skia는 패키지의 `NOTICE.md`를 우선 쓰고, `NOTICE.json`이 있으면 core와 켠 기능의 고지만 골라 싣는다. 직접 빌드한 Skia 소스 트리에는 Bazel 캐시의 Rust PNG crate 고지와 Windows 밖 구성 요소(FreeType 등)의 고지가 빠지므로 생성기가 불완전하다고 경고한다. 배포용 고지는 이를 모두 담은 패키지에서 만든다.

## SMB

`LUIL_ENABLE_SMB`(Android·iOS 전용, 기본 끔)를 켠 앱은 libsmb2(LGPL-2.1)를 함께 배포한다. 그 조건은 앱이 지킨다.

- `libsmb2.so`를 앱의 네이티브 라이브러리와 **따로** APK의 `jniLibs`에 싼다. luil의 Android 예제는 CMake가 `<빌드>/jniLibs/smb/<예제>/<구성>/<abi>`에 함께 놓는다. 앱 라이브러리에 정적으로 섞지 않는 것이 LGPL-2.1의 "사용자가 라이브러리를 바꿔 끼울 수 있다"를 지키는 길이다.
- iOS에서는 luil이 libsmb2를 앱 실행 파일에 섞지 않고 동적 프레임워크 `libsmb2.framework`(target `luil_smb2`, 설치 이름 `@rpath/libsmb2.framework/libsmb2`, Info.plist에 판 `7.0.0`·`MinimumOSVersion`·`CFBundleSupportedPlatforms`)로 링크한다. 켠 구성에서는 luil을 링크한 모든 앱 대상이 이 프레임워크를 번들에 실어야 한다 — 없으면 앱이 뜨자마자 dyld가 멈춘다.
  - **CMake 함수.** `add_subdirectory`로 들인 앱은 앱 대상마다 `luil_ios_embed_smb(<대상> [CODE_SIGN_IDENTITY <신원>])`를 부른다 ([`cmake/ios/embed_smb.cmake`](../../cmake/ios/embed_smb.cmake)). 실행 파일의 rpath를 `@executable_path/Frameworks`로 두고(빌드 폴더의 절대 경로를 싣지 않는다), 빌드 뒤에 `<앱>.app/Frameworks/libsmb2.framework`로 복사해 그 자리에서 서명한다. 신원을 주지 않으면 ad-hoc(시뮬레이터용)이다. SMB를 끈 구성에서는 아무것도 하지 않는다. **앱을 서명하는 빌드 뒤 단계보다 먼저 부른다** — 같은 대상의 빌드 뒤 단계는 건 순서대로 돈다. luil의 iOS 예제가 이렇게 쓴다 ([`examples/ios.cmake`](../../examples/ios.cmake)).
  - **손으로 할 때.** 자리는 `<앱>.app/Frameworks/libsmb2.framework`, rpath는 `@executable_path/Frameworks`, 서명은 안쪽부터다 — 프레임워크를 앱과 같은 신원으로 먼저 서명(`codesign --force --sign <신원> <앱>.app/Frameworks/libsmb2.framework`, 권한 파일 없이)하고 그다음 앱을 서명한다. Xcode generator를 쓰면 `XCODE_EMBED_FRAMEWORKS`(`CodeSignOnCopy`)로 같은 일을 맡겨도 된다. 보관·배포 때 Xcode가 프레임워크를 다시 서명하는 것은 상관없다.
  - **바꿔 끼우기.** 사용자는 같은 설치 이름으로 지은 `libsmb2.framework`로 `Frameworks/`의 것을 갈고 번들을 다시 서명하면 된다. App Store로 배포할 때 이 조건을 어떻게 지킬지(예: 앱의 목적 파일을 요청자에게 내주기)는 앱이 따로 판단한다.
  - **Info.plist.** `NSBonjourServices`에 `_smb._tcp`, `NSLocalNetworkUsageDescription`에 로컬 네트워크 권한 창의 글을 싣는다. 찾기와 `.local` 풀기는 시스템 DNS-SD라 멀티캐스트 권한(`com.apple.developer.networking.multicast`)은 필요 없다 ([SMB client의 iOS](../smb-client-design.md#ios)).
- 앱의 고지(설정의 오픈 소스 라이선스 화면 등)에 LGPL-2.1 전문(`third_party/libsmb2/LICENCE-LGPL-2.1.txt`)과 쓴 판(`libsmb2-7.0.0`)·소스 위치(https://github.com/sahlberg/libsmb2)를 싣는다. libsmb2에 든 "RSA Data Security, Inc. MD4 Message-Digest Algorithm"(`lib/md4c.c`, NTLM이 쓴다)은 허락 글이 LGPL과 따로라 그 저작권·허락 글도 싣는다. SHA와 HMAC 구현(`lib/sha*.c`, `lib/usha.c`, `lib/hmac.c`)은 RFC 4634의 예제 코드이고, 그 문서는 이 코드를 말하는 글에서 문서를 밝히라고 하므로 출처로 RFC 4634를 적는다. [버전 안내](../../examples/libsmb2-notice.txt)에 이 글까지 들어 있다. [제3자 고지](#제3자-고지)의 생성 파일에는 libsmb2가 없으므로 앱이 따로 싣는다. iOS 프레임워크 안에도 전문(`LICENCE-LGPL-2.1.txt`)을 함께 넣어 바꿔 끼울 파일과 그 조건이 한 묶음으로 다니게 했지만, 사용자가 보는 고지 화면은 앱의 몫이다.
- 예제에서는 Android 앱을 한 번 연 뒤 런처에서 아이콘을 길게 눌러 **Open source libraries**를 고른다. iOS는 기기의 설정에서 해당 앱을 연다. SMB를 켠 배포 후보는 화면의 버전·소스 주소와 전문을 [버전 안내](../../examples/libsmb2-notice.txt) 및 submodule의 원문과 대조한다. Android APK의 `lib/arm64-v8a/libsmb2.so`와 `assets/LICENCE-LGPL-2.1.txt`, iOS의 `Frameworks/libsmb2.framework`와 `Settings.bundle/Root.plist` 내용도 확인한다. 끈 구성에서는 공유 라이브러리와 전문이 빠지고 화면에 제외 사실이 표시되어야 한다.
- luil은 libsmb2를 고치지 않고 쓴다. 고쳐 쓰려면 고친 소스도 LGPL로 공개해야 한다.
- 같은 저장소의 DCE/RPC 라이브러리(`libdcerpc/`, 2-Clause BSD)는 짓지도 싣지도 않으므로 그 고지는 필요 없다. 공유 목록은 LGPL인 libsmb2 본체가 읽는다.

## iOS 앱 번들

`add_subdirectory`로 luil을 들인 iOS 앱은 앱 대상(`MACOSX_BUNDLE` 실행 파일)마다 [`cmake/ios/`](../../cmake/ios/)의 두 함수를 부른다. luil의 iOS 예제가 같은 함수를 같은 순서로 쓴다 ([`examples/ios.cmake`](../../examples/ios.cmake)).

```cmake
add_executable(my_app MACOSX_BUNDLE ...)
set_target_properties(my_app PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist")
target_link_libraries(my_app PRIVATE luil::luil)
# 1. 번들 안을 채우는 빌드 뒤 단계 (앱의 자원 복사, 다른 프레임워크 싣기)를 먼저 건다.
luil_ios_embed_smb(my_app CODE_SIGN_IDENTITY "${MY_SIGNING_IDENTITY}")   # SMB를 끈 구성에서는 아무 일도 없다
# 2. 서명은 마지막이다.
luil_ios_sign_bundle(my_app
    BUNDLE_IDENTIFIER "com.example.my-app"
    CODE_SIGN_IDENTITY "${MY_SIGNING_IDENTITY}"
    PROVISIONING_PROFILE "${MY_PROVISIONING_PROFILE}")
```

- **`luil_ios_sign_bundle(<대상> [BUNDLE_IDENTIFIER <id>] [CODE_SIGN_IDENTITY <신원>] [PROVISIONING_PROFILE <경로>])`** ([`cmake/ios/sign.cmake`](../../cmake/ios/sign.cmake)). SDK에 따라 하는 일이 다르므로 두 구성에 같은 호출을 둔다.
  - 시뮬레이터(iphonesimulator): 실행 파일의 `__TEXT,__entitlements` 구역에 앱 id와 Keychain 묶음(`LUILSIMULATOR.<번들 id>`)을 싣고 빌드 뒤에 ad-hoc 서명한다. 이 권한이 없으면 비밀 저장소가 `errSecMissingEntitlement`(-34018)로 거절된다. 서명에 실으면 시뮬레이터가 앱을 띄우지 않으므로 구역에 싣는다. 번들 id는 `BUNDLE_IDENTIFIER`, 없으면 대상의 `MACOSX_BUNDLE_GUI_IDENTIFIER`이고 Info.plist의 `CFBundleIdentifier`와 같아야 한다. 신원·profile은 쓰지 않는다.
  - 기기(iphoneos): 신원과 provisioning profile을 주면 빌드 뒤에 profile을 `embedded.mobileprovision`으로 넣고 그 권한으로 서명한다. 번들 id가 profile의 앱 id(와일드카드 포함)에 들지 않으면 그 빌드 단계가 원인과 함께 멈춘다. 신원이 없으면 서명하지 않고 configure에서 알리기만 한다 (기기에 설치되지 않는다). 없는 profile 경로는 configure에서 멈춘다.
  - 한 대상에 한 번만 부른다 (두 번째는 configure에서 멈춘다).
- **순서.** 같은 대상의 빌드 뒤 단계는 건 순서대로 돌고, 서명은 그때까지 번들에 들어온 파일을 봉인한다. 그래서 `luil_ios_embed_smb`와 앱 자신의 번들 복사 단계를 **먼저** 걸고 `luil_ios_sign_bundle`을 **마지막에** 부른다. 서명 뒤에 바뀐 파일이 있으면 기기가 설치를 거절한다. 시뮬레이터의 권한 구역은 링크 옵션이라 순서와 상관없다. 보관·배포 때 Xcode 등 다른 도구가 번들을 다시 서명하는 것은 상관없다.
- 앱이 자기 권한(App Groups, iCloud 등)을 더 실어야 하면 이 함수 대신 자기 서명 단계를 둔다. 그때도 시뮬레이터에는 앱 id·Keychain 묶음 구역이 있어야 비밀 저장소가 돈다.

### API 사용 신고

iOS·iPadOS 앱은 Apple이 까닭을 요구하는 API의 쓰임을 번들 뿌리의 `PrivacyInfo.xcprivacy`에 적는다. App Store Connect는 신고가 빠진 앱을 받지 않는다. luil은 앱 실행 파일에 정적으로 묶이고 정적 라이브러리는 자원을 싣지 못하므로, luil이 쓰는 것도 **앱이 자기 파일에** 적는다. iOS 예제가 [`examples/ios/PrivacyInfo.xcprivacy`](../../examples/ios/PrivacyInfo.xcprivacy)를 싣는다. 서명보다 먼저 복사한다.

| 갈래 (`NSPrivacyAccessedAPIType`) | luil의 쓰임 | 까닭 (`NSPrivacyAccessedAPITypeReasons`) |
| --- | --- | --- |
| `NSPrivacyAccessedAPICategorySystemBootTime` | 터치가 난 시각을 옮기는 `systemUptime` | `8FFB.1` (앱 안에서 난 사건의 절대 시각을 계산한다) |
| `NSPrivacyAccessedAPICategoryFileTimestamp` | 파일 감시와 원자적 교체의 `stat`·`fstat`·`lstat`·`fstatat` | `C617.1` (앱·앱 묶음·CloudKit 컨테이너 안의 파일). 문서 선택기로 받은 파일이나 폴더에도 쓰면 `3B52.1`을 더한다 |

- luil의 iOS 코드는 저장 공간, 사용자 기본값, 켜진 키보드의 API를 쓰지 않는다. 앱이나 앱이 묶은 다른 라이브러리가 쓰는 것은 앱이 더한다.
- 신고한 까닭 밖으로 쓰지 않는다. 가동 시간에서 얻은 켠 시각은 기기 밖으로 보낼 수 없다.
- 까닭의 뜻과 대상 API의 목록은 Apple의 [`NSPrivacyAccessedAPIType`](https://developer.apple.com/documentation/bundleresources/app-privacy-configuration/nsprivacyaccessedapitypes/nsprivacyaccessedapitype)과 [`NSPrivacyAccessedAPITypeReasons`](https://developer.apple.com/documentation/bundleresources/app-privacy-configuration/nsprivacyaccessedapitypes/nsprivacyaccessedapitypereasons)가 정한다.

## 뒤로 갈 때의 저장

모바일 OS는 앱이 뒤로 간 뒤 종료 알림 없이 프로세스를 멈추거나 거둔다. 앱은 `app_lifecycle::background` 메시지(`app_delegate::make_lifecycle_message`)를 받을 때 저장한다.

- **iOS는 host가 배경 작업 시간을 쥔다.** 장면이 뒤로 갈 때(`sceneDidEnterBackground:`) host가 `beginBackgroundTaskWithName:expirationHandler:`로 시간을 쥐고 lifecycle 메시지를 게시한 뒤, logic이 그 메시지를 처리(`logic_driver::handle`이 돌아옴)하면 놓는다. 그 사이 logic thread가 몇 초 걸려 저장해도 iOS가 앱을 멈추지 않는다. 앱이 빈 메시지를 돌려주면 곧바로 놓는다.
- **처리 뒤에도 이어지는 저장**(worker에 맡긴 쓰기, 업로드)은 앱이 `app_host::hold_background_work()`로 시간을 따로 쥐었다가 끝날 때 놓는다 (`background_work`, 소멸해도 놓는다). 아무 thread에서 쥐고 놓는다. 같은 원리로 앱이 쓰는 `app_host::post_app_message_holding(message, work)`도 있다.
- **만료.** 시간에는 iOS가 정한 끝이 있다. 만료 처리기가 불리면 host가 그 시간을 곧바로 돌려주고(돌려주지 않으면 iOS가 앱을 죽인다), 그 시간의 `background_work::expired()`가 참이 되며, `app_delegate::make_background_expired_message()`가 뒤에 머문 한 번에 한 번 불려 그 메시지를 앱 inbox에 넣는다. 그 직후 앱은 멈춘다 — 저장이 끝나지 않은 채 멈출 수 있으므로 저장은 임시 파일에 다 쓴 뒤 이름을 바꿔 다는 식으로 해서 반쯤 쓴 파일이 남지 않게 한다. logic thread에서 오래 저장하며 만료를 지켜보려면 처리 첫머리에 시간을 하나 쥐고 `expired()`를 보며 남은 일을 멈춘다 (만료 메시지는 그 처리가 끝난 뒤에야 처리된다). 만료 뒤 앱은 죽지 않고 몇 초 안에 멈추며, 앞으로 돌아오면 이어서 돈다.
- **다른 플랫폼은 아무 일도 없다.** Android·macOS·Windows는 시간을 주지 않는다 — `hold_background_work()`는 빈 값(`held()` 거짓), `post_app_message_holding`은 그냥 게시, 만료 메시지는 불리지 않는다. 앱은 플랫폼을 가리지 않고 같은 코드를 둔다.

## OS 알림

[OS 알림](../os-notification-design.md)(`show_notification`)을 쓰는 앱이 지는 것이다.

- Windows는 `window_config::identity`에 앱 식별(AUMID)을 준다. 라이브러리가 시작할 때 `HKCU\Software\Classes\AppUserModelId\<id>`와 활성화기의 `HKCU\Software\Classes\CLSID\{clsid}`를 쓰고 스스로 지우지 않는다. 앱의 제거 길에서 `close_all_notifications` 뒤 `win32::unregister_app_identity`를 부른다. 아이콘은 실행 파일 리소스가 아니라 PNG·ICO 파일의 절대 경로로 준다. 꺼진 앱의 알림을 누르면 COM이 `"<실행 파일>" -luil-notification`으로 앱을 띄우므로 앱은 `notification_launch`로 그 실행을 알아보고 인자를 파일로 읽지 않는다.
- Android는 매니페스트에 `<uses-permission android:name="android.permission.POST_NOTIFICATIONS" />`를 싣고, targetSdk 33 이상이면 `app_host::request_permission(app_permission::notifications)`으로 묻는다.

## HTTP와 웹뷰

`luil::net::http_client`의 사용 여부는 앱이 정하지만 별도 선택 빌드 기능은 아니다. 응답은 앱 메시지로 옮겨 `app_host::post_app_message_holding(message, {})`에 전달한다. 어느 스레드에서든 호출할 수 있고, 앱 inbox가 가득 차면 순서를 지켜 다시 넣는다. `post_app_message()`는 가득 찬 inbox에서 메시지를 버리며 `app_inbox_statistics()`로만 드러나므로 완료 답에는 쓰지 않는다. 다시 넣으려고 들고 있는 메시지에는 상한이 없고, 종료 중에는 버린다. SMB·WebSocket·동영상 재생기의 `deliver`도 같다. 앱이 소유한 클라이언트는 host가 사라지기 전에 `stop()`으로 중지한다.

웹뷰는 `ui_frame::webviews`에 `ui_webview`를 넣고 tree에 같은 id를 owner로 갖는 `webview_element`를 배치한다. 비어 있지 않은 `user_data_folder`가 필수이며 신뢰 경계가 다른 페이지에는 프로필을 분리한다. 주소는 `navigate_revision`, 페이지로 보낼 JSON은 `post_revision`을 변경해 요청한다. JSON을 보낼 때는 받을 출처 `post_origin`을 함께 적는다. 비어 있거나 주 문서의 출처와 다르거나 글이 JSON이 아니면 보내지 않고 `post_message_dropped`로 알린다([받는 출처](../webview-composition-design.md#받는-출처)). `anchor`를 바꾸면 웹뷰가 재생성되어 페이지 상태가 사라진다.

WebView2 SDK와 별개로 소비자는 Evergreen Runtime의 설치·배포를 준비한다. DirectComposition을 제공하지 않는 CPU backend, 필요한 런타임 인터페이스의 부재, 생성 실패에서는 placeholder가 남는다. 키보드와 IME는 WebView2가 처리하며 포인터와 휠은 luil이 중계한다.

[`webview_policy`](../../include/luil/app/webview.h)의 기본 허용 스킴은 HTTPS다. 검사 대상은 앱의 주소 요청·주 문서의 탐색·새 창 요청이며 iframe 내부 탐색까지 제한하는 정책은 아니다. `open_new_windows_here`를 켜면 주 문서의 사용자 동작으로 발생한 허용 주소를 같은 웹뷰에서 연다. 권한 요청과 다운로드는 항상 거절하고 호스트 객체를 제공하지 않는다. 이를 여는 policy 스위치는 없다.

페이지 이벤트는 사후 통지다. `web_message_received`를 처리할 때 앱은 보낸 문서의 `url`을 확인해야 한다. 메시지 크기와 이벤트 빈도에는 상한이 있으며 버림은 `events_dropped`로 통지한다. 세부 설정과 프로세스 실패 동작은 [`webview.h`](../../include/luil/app/webview.h)를 따른다.
