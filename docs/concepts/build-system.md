# 빌드 체계

luil의 [CMake 구성](../../CMakeLists.txt)은 준비된 의존성을 검사하며 configure 과정에서 다운로드하지 않는다. Skia와 WebView2 SDK는 각각 [`fetch_skia.ps1`](../../scripts/fetch_skia.ps1), [`fetch_webview2.ps1`](../../scripts/fetch_webview2.ps1)로 준비한다. 직접 빌드한 Skia도 필요한 헤더·라이브러리·GN 설정을 제공하면 사용할 수 있다. 받아 온 설치본(`VERSION.json`이 있는 폴더)이 `third_party`의 핀과 다르면 configure가 받기 명령을 알리고 멈춘다. `VERSION.json`을 읽지 못하면 그 사실과 함께 폴더를 먼저 지우고 받으라고 알린다. 받기 스크립트는 그 파일로 알아본 제 설치본만 갈아 끼우기 때문이다. 일부러 다른 판을 쓸 때만 `LUIL_CHECK_DEPENDENCY_PINS=OFF`로 끈다 ([Skia 빌드 준비](../skia-build.md#구성-검사)).

## 요구 환경과 의존성

| 항목 | Windows | Android | macOS | iOS |
| --- | --- | --- | --- | --- |
| CMake | 4.2.0 이상 | 4.2.0 이상 | 4.2.0 이상 | 4.2.0 이상 |
| 플랫폼 | Windows x64 | arm64-v8a, API 26 이상 | arm64(Apple Silicon), macOS 11.0 이상 | arm64 기기와 Apple Silicon 시뮬레이터, iOS 15.0 이상 |
| 생성기 | Visual Studio 17 2022 또는 Visual Studio 18 2026 | Ninja Multi-Config | preset은 Ninja Multi-Config | preset은 Ninja Multi-Config |
| 컴파일러 | MSVC 19.40 이상 | NDK r27d의 clang | Xcode의 clang | Xcode의 clang |
| SDK·런타임 | Windows SDK 10.0.22621.0 이상 | NDK libc++ 정적판(`c++_static`) | Xcode의 macOS SDK | Xcode의 iphoneos·iphonesimulator SDK |
| 언어 | C++20 | C++20 | C++20 | C++20 |
| PowerShell | 7 이상(`pwsh`) | 7 이상(`pwsh`) | 7 이상(`pwsh`) | 7 이상(`pwsh`) |

PowerShell은 의존성을 받는 `scripts/`의 스크립트, 소스 스타일 검사, 문서 검사가 쓴다. Windows에 기본으로 든 Windows PowerShell 5.1에서는 그 스크립트가 돌지 않는다.

[`dependencies.cmake`](../../cmake/dependencies.cmake)는 Skia와 nlohmann/json을 모든 라이브러리 구성에서 찾는다. HTTP를 호출하지 않는 앱에도 이 빌드 의존성은 필요하다. 공개 헤더 [`http_body.h`](../../include/luil/net/http_body.h)가 nlohmann의 전방 선언을 include하고 JSON 본문을 `nlohmann::json`으로 담는다. `luil_core`의 소스는 nlohmann을 쓰지 않아 링크하지도 않는다. include 경로는 `luil`이 PUBLIC으로 전하고(빌드 트리), 설치본은 헤더 사본을 `include/nlohmann`에 함께 둔다. 그래서 `http_body.h`를 들이는 공개 헤더(`http_body.h`, `http_message.h`, `http_client.h`, `websocket_client.h`와 `luil/luil.h`)는 `luil::luil`을 링크해야 컴파일된다. 스타일 JSON은 실행 중이 아니라 빌드 때 C++ 값으로 바뀐다. WebView2 SDK는 `LUIL_ENABLE_WEBVIEW`가 켜진 구성에서 찾는다. 끄면 SDK 준비·정적 로더 링크·고지 항목이 빠지고, 공개 API는 그대로이되 frame에 실은 웹뷰는 placeholder로만 남는다. 이 옵션의 기본값은 `LUIL_ENABLE_DIRECT3D`를 따른다. Catch2는 테스트를 켰을 때 필요하다.

libsmb2는 `LUIL_ENABLE_SMB`를 켠 Android·iOS 구성에서만 찾는다. iOS에서는 같은 target을 동적 프레임워크 `libsmb2.framework`(설치 이름 `@rpath/libsmb2.framework/libsmb2`, Info.plist 틀 [`ios/Framework-Info.plist.in`](../../cmake/ios/Framework-Info.plist.in), 안에 LGPL-2.1 전문)로 세우고, 앱이 `luil_ios_embed_smb`([`ios/embed_smb.cmake`](../../cmake/ios/embed_smb.cmake))로 번들의 `Frameworks/`에 복사해 서명한다. iOS 예제는 켠 구성에서 이것을 앱 서명 앞에 부른다. `LUIL_BUILD_TESTS`를 함께 켠 `ios-arm64-simulator` 구성은 SMB client test(`luil_smb_tests`)와 시험 서버를 명령 줄 실행 파일로 세우고, CTest가 `xcrun simctl spawn <LUIL_IOS_TEST_SIMULATOR>`(기본 `booted`)로 시뮬레이터 안에서 돌린다. `LUIL_BUILD_IOS_CORE_TESTS`(기본 끔, `LUIL_BUILD_TESTS`와 시뮬레이터 구성이 필요하다)를 켜면 `luil_core_tests`도 같은 길로 CTest에 오른다. SMB는 켜지 않아도 된다. iOS에서 CTest에 오르는 것은 이 둘뿐이다. **SMB의 기본은 끔이다.** submodule(`third_party/libsmb2`, `libsmb2-7.0.0`에 고정)이고, upstream의 CMakeLists 대신 [`dependencies/libsmb2.cmake`](../../cmake/dependencies/libsmb2.cmake)가 같은 소스 목록과 `config.h`로 공유 라이브러리 `libsmb2.so`(target `luil_smb2`)를 세운다. upstream의 CMakeLists는 디렉터리 전체에 정의를 걸고 `BUILD_SHARED_LIBS`를 캐시에 세워 luil의 target까지 번지기 때문이다. libsmb2는 C라 켠 구성에서만 C 언어를 켠다. Windows·macOS에서 켜면 configure가 멈춘다. LGPL-2.1이라 앱 라이브러리에 섞지 않고 따로 싸는 것은 [소비자 계약](consumer-contract.md#smb)이 정한다.

Skia 위치는 `LUIL_SKIA_ROOT`, Debug·Release 산출물 위치는 `LUIL_SKIA_BUILD_DEBUG`와 `LUIL_SKIA_BUILD_RELEASE`로 지정한다. 검사는 필요한 정적 라이브러리와 Direct3D·JPEG·WebP·Wuffs·Rust PNG 디코더의 GN 설정을 확인하고, 그 산출물이 luil과 같은 계약으로 컴파일된 것인지도 확인한다. 컴파일러(clang-cl)·ABI(`is_trivial_abi = false`)·CRT(Debug `/MTd`, 그 밖 `/MT`)이며, 근거는 패키지가 적어 둔 `args.gn`과 `toolchain.json`이다. configure는 컴파일러를 찾지도 부르지도 않으므로 소비자에게 clang 설치가 필요하지 않다 ([Skia 빌드 준비](../skia-build.md)). WebView2 SDK 위치는 `LUIL_WEBVIEW2_ROOT`로 지정한다.

## 타깃과 옵션 전파

공개 라이브러리는 `luil`이며 `luil::luil` alias를 제공한다. 소비자는 이것 하나만 링크한다.

라이브러리는 두 static library로 나뉜다. `luil_core`(`luil::luil_core`)는 플랫폼을 모르는 층(messaging·text·theme·ui)이고, `luil`은 그 위의 플랫폼 조립(win32·net)이며 `luil_core`를 PUBLIC으로 링크한다. 경계를 target으로 긋는 이유는 다른 플랫폼에서 core만 세워 검증하기 위해서다 ([Android 플랫폼 구조](../android-design.md)). core의 test는 `luil_core_tests`라는 별도 실행 파일이고 core만 링크한다. core 소스가 플랫폼 헤더나 상위 계층(win32·net)을 include하지 않았는지는 `luil_core_portability` test가 include 줄을 읽어 확인한다. Windows에서는 그런 include가 있어도 빌드되기 때문이다.

`luil_usage`는 소비자가 공개 헤더를 컴파일하는 데 필요한 C++20과 MSVC `/utf-8`을 전파한다. 경고 수준·`/WX`·분석·Windows 매크로 설정을 담은 `luil_options`는 라이브러리와 저장소의 테스트·예제가 PRIVATE로 사용한다. 소비자가 `luil::luil`을 링크한다고 이 내부 경고 정책을 받지는 않는다.

최상위 빌드는 Skia의 `/MT`·`/MTd`와 맞는 정적 CRT를 설정한다. `add_subdirectory`로 포함되면 소비자의 CRT 설정을 유지하므로 소비자가 Skia와 일치시켜야 한다.

## 구성 선택

기본 빌드는 라이브러리를 만든다. `LUIL_BUILD_TESTS`, `LUIL_BUILD_EXAMPLES`, `LUIL_BUILD_TOOLING`, `LUIL_ENABLE_MSVC_ANALYZE`는 기본적으로 꺼져 있다. 테스트를 켜면 smoke 실행 파일에 필요한 예제도 함께 만든다. 설치 규칙을 켜는 `LUIL_INSTALL`은 최상위 프로젝트에서만 기본값이 켜진다. `LUIL_ENABLE_DIRECT3D`와 `LUIL_WARNINGS_AS_ERRORS`는 기본적으로 켜져 있다. 후자는 luil 자신의 소스에 거는 `/WX`이며, 핀으로 고정한 luil을 새 toolset이 경고할 때 소비자가 끌 수 있다.

`LUIL_ENABLE_DIRECT3D`를 끄면 Direct3D 렌더러 대신 stub을 컴파일해 CPU 렌더러만 남는다. luil에서 Ganesh를 부르는 파일은 그 렌더러 하나이므로, 링커가 Skia의 GPU 코드를 실행 파일에서 걷어 낸다. Skia 패키지와 GN 설정 검사는 그대로다. 동작은 [렌더링](rendering.md)에 있다.

`LUIL_ENABLE_WEBVIEW`의 기본값은 `LUIL_ENABLE_DIRECT3D`와 같다. 웹뷰는 Direct3D 렌더러의 합성 아래에만 서므로 CPU 전용 구성에서는 켜도 placeholder뿐이다. 캐시에 이미 값이 있는 빌드 디렉터리에서 Direct3D만 끄면 웹뷰는 켜진 채 남는다. configure가 이 조합을 경고하므로 그때 웹뷰도 명시적으로 끈다.

[프리셋](../../CMakePresets.json)은 일반·테스트·분석 구성을 제공한다.

```powershell
cmake --preset vs2026-release
cmake --preset vs2026-tests-debug
cmake --preset vs2026-tests-release
cmake --preset vs2026-analysis
```

Windows의 일반·테스트·예제 프리셋은 구성마다 `build/<프리셋 이름>`을 따로 쓴다.
Visual Studio용 Catch2가 빌드 직후 기록한 실행 파일 경로를 다른 구성이 덮지 않게 한다.
설치에도 같은 폴더를 넘긴다. 예를 들어 `cmake --build --preset vs2026-release` 뒤에
`cmake --install build/vs2026-release --config Release --prefix build/package`를 쓴다.
기존 스크립트의 구성 이름과 경로를 함께 바꾸고 두 폴더의 캐시와 중간 산출물이 차지할 공간을 확보한다.

설치되는 `luil-config.cmake`는 Skia와 WebView2 SDK의 기본 위치로 설치한 기계의 경로를 싣는다. 같은 기계에서 쓸 때의 편의일 뿐이라, 다른 기계의 소비자는 `LUIL_SKIA_ROOT`와 `LUIL_WEBVIEW2_ROOT`로 지정한다. Skia 산출물 위치는 `LUIL_SKIA_ROOT`를 따라 그 아래의 기본 자리가 되고, 다른 곳에 있으면 `LUIL_SKIA_BUILD_DEBUG`·`LUIL_SKIA_BUILD_RELEASE`로 적는다 ([`luil-config.cmake.in`](../../cmake/luil-config.cmake.in)).

tooling을 켜면 소스 스타일 검사 타깃 `luil_style_check`가 생긴다. 검사는 돌 때마다 PATH에서 `pwsh`(PowerShell 7)를 찾으므로 구성 단계는 PowerShell이 없어도 계속된다. 없으면 검사가 그 까닭을 말하고 실패한다. clang-format은 검사하지 않는다. 손으로 고른 줄바꿈을 formatter가 다시 채우기 때문이다. `.clang-format`은 줄 길이 제한 없이 편집기에서 고른 범위에 쓰는 선택 도구다. 실행 파일의 리소스 통합은 [소비자 계약](consumer-contract.md)을 따른다.
Windows의 `luil_tests`는 사람의 화면에 창을 띄우는 test를 `desktop` 레이블로 갈라 등록한다 (`[desktop]` 태그, [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt)). test preset은 그 레이블을 빼서 일하는 중에도 돌릴 수 있다. CTest에는 build 폴더가 스스로 레이블을 빼는 길이 없어, preset 없이 `ctest --test-dir`로 돌리면 함께 돈다. 따로 돌릴 때는 `ctest --test-dir build/vs2026-tests-debug -C Debug -L desktop`이다. 거르지 않고 `luil_tests` 실행 파일을 직접 부르는 것도 창을 띄운다.

`desktop`으로 등록한 test는 작은 실행기 [`luil_inactive_launcher`](../../tests/inactive_launcher.cpp)가 비활성 시작 정보(`SW_SHOWNOACTIVATE`)로 띄운다. 라이브러리의 주 창은 처음 표시 명령을 프로세스의 시작 정보에서 읽으므로 앞 창의 초점을 가져가지 않는다. 시작 정보는 띄우는 쪽만 정할 수 있어 test 안에서 할 수 없다. 실행기는 명령줄·출력·끝 코드를 그대로 넘기고, ctest가 시간을 넘긴 test를 끝내면 띄운 프로세스도 함께 끝낸다. 남는 것이 둘 있다. 전체 화면 test는 모니터를 덮고, 앱이 뒤에 청한 최대화처럼 시작 정보를 보지 않는 표시는 창을 활성으로 만든다. 실행 파일을 직접 부르면 실행기를 거치지 않는다.

## 메모리 오류 검사

`LUIL_ENABLE_ASAN`은 라이브러리·테스트·예제를 모두 AddressSanitizer로 짓는다. 기본은 꺼져 있고 프리셋이 켠다. 경계를 넘은 접근과 해제한 메모리의 사용을 만나면 실행 파일이 호출 스택을 찍고 멈춘다.

```powershell
cmake --preset vs2026-asan
cmake --build --preset vs2026-asan
ctest --preset vs2026-asan
```

- Windows의 MSVC에서, luil이 최상위 프로젝트일 때만 선다. 계측한 라이브러리는 ASan 런타임이 있는 실행 파일에만 링크되므로 `LUIL_INSTALL`을 함께 끈다.
- Release만 받는다. Debug가 거는 `/RTC1`은 `/fsanitize=address`와 함께 설 수 없다.
- Skia 패키지는 계측하지 않은 것을 그대로 쓴다. Skia 안에서 난 오류는 heap 함수와 `memcpy` 같은 가로챈 함수를 지날 때만 잡힌다.
- 표준 라이브러리의 컨테이너 주석(`_DISABLE_STL_ANNOTATION`)은 끈다. 계측하지 않은 Skia와 링크되지 않기 때문이다. 그래서 `vector`의 size와 capacity 사이를 읽는 오류는 잡지 못한다.
- Skia의 일부 형은 ASan으로 컴파일하면 멤버가 하나 늘어 패키지와 크기가 어긋난다. [skia_asan_layout.h](../../cmake/compiler/skia_asan_layout.h)를 모든 소스의 맨 앞에 들여 배치를 맞춘다. ASan을 건 소비자 앱이 같은 것을 거는 길은 [소비자 계약](consumer-contract.md#addresssanitizer를-건-앱)에 있다.
- 이 구성은 메모리 오류만 본다. MSVC에는 UndefinedBehaviorSanitizer가 없어 그것은 clang으로 [따로 짓는다](#정의되지-않은-동작-검사).
- ThreadSanitizer는 MSVC에도 Windows의 clang에도 없다. thread 사이의 경쟁을 도구로 찾는 구성은 두지 않는다.

### 정의되지 않은 동작 검사

`LUIL_ENABLE_UBSAN`은 라이브러리와 테스트를 clang의 UndefinedBehaviorSanitizer로 짓는다. 기본은 꺼져 있고 프리셋이 켠다. 부호 있는 정수의 넘침, 범위를 벗어난 shift와 배열 색인, 맞지 않는 정렬의 접근 같은 것을 만나면 `runtime error:`로 시작하는 줄에 자리를 찍고 프로세스를 끝낸다. 이어 달리게 두면 테스트가 통과로 끝나 ctest가 그 줄을 감추기 때문이다.

```powershell
cmake --preset vs2026-ubsan
cmake --build --preset vs2026-ubsan
ctest --preset vs2026-ubsan
```

| 선택 | 컴파일러 | 계측하는 것 |
| --- | --- | --- |
| `LUIL_ENABLE_ASAN` | Windows의 MSVC, Release | 메모리 오류. 라이브러리·테스트·예제 전부 |
| `LUIL_ENABLE_UBSAN` | Windows의 clang-cl, Debug | 정의되지 않은 동작. 플랫폼을 모르는 층(`luil_core`)과 그 테스트 |
| `LUIL_ENABLE_UBSAN` | macOS의 Xcode clang, Android의 NDK clang | 정의되지 않은 동작. 켠 구성이 짓는 target 전부 |

- luil이 최상위 프로젝트일 때만 서고 `LUIL_INSTALL`을 함께 끈다. 컴파일러가 clang이 아니면 configure가 멈춘다. 두 선택은 컴파일러가 달라 한 빌드에 함께 켤 수 없고, 함께 켜도 configure가 멈춘다.
- Windows의 프리셋은 Visual Studio의 "C++ Clang Compiler for Windows" 구성 요소를 쓴다(`-T ClangCL`). 배포하는 라이브러리를 짓는 컴파일러는 여전히 MSVC이고, clang-cl은 이 검사에만 쓴다. 런타임 라이브러리의 자리는 configure가 컴파일러에게 물어 찾는다 ([`clang_sanitizers.cmake`](../../cmake/compiler/clang_sanitizers.cmake)).
- Windows에서는 core 테스트만 짓는다. clang-cl로 지은 코드는 미리 지은 Skia Debug와 표준 라이브러리 함수 일부의 호출 규약이 어긋나, 그 함수를 지나는 렌더러 테스트는 계측과 상관없이 죽을 수 있다.
- macOS와 Android에는 프리셋이 없다. 그 플랫폼의 프리셋에 `-DLUIL_ENABLE_UBSAN=ON`과 새 빌드 폴더(`-B`)를 준다. 이 구성에서 Android의 ctest는 core 테스트와 글 셰이핑 테스트만 돌린다. JVM 안에서 도는 `luil_net_tests`와 `libsmb2.so`를 여는 `luil_smb_tests`는 공유 라이브러리를 거쳐, 돌리려면 UBSan 런타임 라이브러리를 기기에 따로 올려야 한다. 그래서 짓기만 하고 ctest에 등록하지 않는다.
- Skia 패키지는 계측하지 않은 것을 그대로 쓴다. Skia 안에서 난 것은 잡지 못한다.
- `vptr`(잘못된 형으로 부른 가상 함수)와 `function`(다른 서명으로 부른 함수 포인터) 검사는 끈다. 부르는 쪽과 불리는 쪽이 모두 형 정보를 가져야 하는데 Skia 패키지에는 없다.

### 퍼징

`LUIL_BUILD_FUZZERS`는 바깥에서 온 바이트를 읽는 분석기마다 libFuzzer 진입점 하나를 짓는다 ([tests/fuzz](../../tests/fuzz/CMakeLists.txt)). DNS 응답, 서식 HTML, 마크다운, 클립보드 DIB, 그림 해독, 둘째 인스턴스가 보내는 글(Windows와 Unix 소켓)이다. 라이브러리까지 퍼징용으로 계측하므로 `LUIL_ENABLE_ASAN`이 있어야 하고 테스트·예제와 한 빌드에 두지 않는다.

```powershell
cmake --preset vs2026-fuzz
cmake --build --preset vs2026-fuzz
ctest --preset vs2026-fuzz
```

ctest는 씨앗을 짓고(`luil_fuzz_seeds`) 진입점마다 한 번씩만 돌린다. 새 입력을 찾는 실행은 시간을 정해 따로 한다. 새로 찾은 입력은 첫 폴더에 쌓이고, 오류를 낸 입력은 `artifact_prefix` 자리에 파일로 남는다. 그 파일 하나를 인자로 주면 같은 오류를 다시 낸다.

```powershell
New-Item -ItemType Directory build/fuzz-corpus/dns_message
build/vs2026-fuzz/tests/fuzz/Release/luil_fuzz_dns_message.exe `
  -max_total_time=600 -rss_limit_mb=2048 -artifact_prefix=build/fuzz-corpus/ `
  build/fuzz-corpus/dns_message build/vs2026-fuzz/tests/fuzz/seeds/dns_message
```

진입점은 죽지 않는지만이 아니라 분석기의 계약(왕복하면 같은 값, 상한, 구간의 차례)도 함께 본다. 씨앗은 테스트의 견본과 짓기 함수로 만들며 저장소에 바이너리로 두지 않는다. 그림 해독의 코덱은 계측하지 않은 Skia 패키지에 있어, 새 길을 찾는 신호가 luil의 코드에서만 온다.

## Android

Android에서는 플랫폼을 모르는 층(`luil_core`)과 그 test(`luil_core_tests`), GameActivity 위의 앱 host(`luil`), 예제를 세운다 ([Android 플랫폼 구조](../android-design.md)). 같은 CMake가 대상 플랫폼을 보고 갈린다. Windows에서는 RC 언어·Windows 검사·MSVC 옵션을, Android에서는 [`platform/android.cmake`](../../cmake/platform/android.cmake)의 검사와 [`compiler/clang.cmake`](../../cmake/compiler/clang.cmake)의 `-Wall -Wextra -Werror`를 쓴다. 설치·Direct3D·웹뷰는 Android 구성에서 꺼진다.

| 준비 | 값 |
| --- | --- |
| Android Studio | SDK와 JDK(JBR)를 준다. SDK Manager에서 platform `android-37`, Build-Tools 37, Command-line Tools, Platform-Tools를 받는다 |
| NDK | r27d (`27.3.13750724`). SDK 아래 `ndk/27.3.13750724`에 둔다. CMake preset은 `ANDROID_NDK_HOME`의 `build/cmake/android.toolchain.cmake`를 쓰고, Gradle은 `ndkVersion`으로 같은 것을 찾는다 |
| Ninja | PATH에 없으면 `CMAKE_MAKE_PROGRAM`으로 준다. Visual Studio에 딸린 것을 써도 된다 |
| Skia | `pwsh -File scripts/fetch_skia.ps1 -Target android-arm64`가 `third_party/skia-prep-android-arm64`에 푼다 |
| GameActivity | `pwsh -File scripts/fetch_game_activity.ps1`이 AAR의 헤더와 arm64-v8a 정적 라이브러리를 `third_party/game-activity-prep`에 푼다. Java 절반은 Gradle이 같은 판번을 받는다 |
| 기기 | adb로 연결한다. Android SDK(`ANDROID_HOME`, 없으면 `%LOCALAPPDATA%\Android\Sdk`)의 `platform-tools`를 PATH보다 먼저 찾는다. 여럿이면 `ANDROID_SERIAL`로 정한다 |

`android-arm64-core`와 `android-arm64` 모두 Skia와 GameActivity가 필요하다. 두 preset은 공통 코드와 Android 앱 호스트, 기기 시험을 구성한다. `android-arm64`는 예제와 16KB 페이지 정렬도 켠다. `LUIL_ENABLE_SMB`는 기본 OFF이며 예전 CMake 캐시에 저장된 값이 있으면 그 값을 사용한다.

```powershell
$env:ANDROID_NDK_HOME = "$env:LOCALAPPDATA\Android\Sdk\ndk\27.3.13750724"
cmake --preset android-arm64 -DCMAKE_MAKE_PROGRAM="<ninja.exe>"
cmake --build --preset android-arm64-debug
ctest --preset android-arm64-debug
```

NDK 경로와 Ninja 위치는 사람마다 다르므로 저장소의 preset에 넣지 않는다. 자주 쓰면 Git에서 빠지는 `CMakeUserPresets.json`에 `environment`와 `cacheVariables`로 적어 둔다.

### 예제 APK

CMake는 예제의 공유 라이브러리(`luil_<예제>`)를 `<빌드>/jniLibs/<smb 또는 plain>/<예제>/<구성>/arm64-v8a`에 둔다. CMake 구성 단계가 `<빌드>/luil-android.properties`에 `package=smb` 또는 `package=plain`을 기록하고, APK assets에 실을 [제3자 고지](consumer-contract.md#제3자-고지)를 `<빌드>/notices/<smb 또는 plain>/`에 만든다. 옵션을 바꾸면 같은 구성으로 네이티브 대상을 다시 빌드한 뒤 [`examples/android`](../../examples/android/)에서 Gradle을 실행한다. Gradle은 선택한 디렉터리만 읽고, 세 flavor(`hello`, `widgets`, `mobile_demo`)를 GameActivity의 Java 절반과 함께 APK로 싼다. 예제 쪽 Java는 라이브러리 고지 화면([`NoticesActivity`](../../examples/android/app/src/main/java/io/github/yuldk/luil/examples/NoticesActivity.java))과 그리로 가는 바로 가기를 다는 `ExampleActivity`뿐이고, 앱은 네이티브 라이브러리의 `android_main`이다. Android Studio의 JBR을 쓰며 `examples/android/local.properties`에 `sdk.dir`을 적는다.

```powershell
$env:JAVA_HOME = "C:\Program Files\Android\Android Studio\jbr"
examples\android\gradlew.bat -p examples\android :app:assembleHelloDebug :app:assembleWidgetsDebug
adb install -r examples\android\app\build\outputs\apk\hello\debug\app-hello-debug.apk
adb shell am start -n io.github.yuldk.luil.hello/io.github.yuldk.luil.examples.ExampleActivity
```

다른 빌드 디렉터리를 쓰면 `-Pluil.buildDirectory=<path>`로 준다. Vulkan 검증 레이어를 debug APK에 함께 싸려면 `-Pluil.vulkanLayerDirectory=<dir>`을 준다 ([렌더링](rendering.md#android의-vulkan)). 네이티브 라이브러리는 16KB 페이지로 정렬한다 (`ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES`).

### 기기 test

test는 기기에서 돈다. `luil_core_tests`의 `CROSSCOMPILING_EMULATOR`가 [`adb_run.cmake`](../../cmake/android/adb_run.cmake)이고, CTest와 Catch2의 test 발견이 실행 파일을 부를 때마다 이 script가 실행 파일을 `/data/local/tmp/luil/<구성>`에 올려(`adb push --sync`, 바뀌었을 때만) 기기 셸에서 실행한다. Catch2가 목록을 쓰라고 준 호스트 경로(`--out`)는 기기 쪽 파일로 바꿔 실행하고 끝나면 당겨 온다. test 발견은 test 시점으로 미루므로(`DISCOVERY_MODE PRE_TEST`) 빌드할 때 기기가 꽂혀 있지 않아도 된다.

HTTP test(`luil_net_tests`)는 JNI로 `java.net`을 부르므로 JVM 안에서 돈다. 공유 라이브러리로 세우고, 같은 script가 `JVM_DEX`를 받으면 라이브러리와 dex를 함께 올려 `app_process`로 띄운다. dex는 [`JvmTestMain.java`](../../tests/android/JvmTestMain.java)를 Android Studio의 JBR `javac`(`JAVA_HOME`, 없으면 Android Studio 자리)로 옮기고 SDK build-tools의 `d8`로 짓는다. 그래서 Android test 구성에는 JBR과 build-tools가 있어야 한다.

core test 실행 파일은 플랫폼 계층을 링크하지 않는다. core가 링크로 묶어 부르는 두 hook(`platform_font_source()`, `platform_fail_fast()`)은 [`core_platform_stub.cpp`](../../tests/core_platform_stub.cpp)가 test용으로 정의한다 (빈 글꼴 관리자, `abort`). 그래서 Windows와 Android가 같은 test를 같은 수만큼 돌린다.

## macOS

플랫폼을 모르는 층(`luil_core`)과 그 test, AppKit 위의 앱 host(`luil`), 예제(`luil_hello`, `luil_demo`, `luil_video`, `luil_tool_window`)를 세운다. 설치는 아직 없다.

| 항목 | 값 |
| --- | --- |
| 플랫폼 | `LUIL_MACOS_ARCHITECTURE`는 arm64 하나다 (패키지가 그것만 담는다). 최소 판 `LUIL_MINIMUM_MACOS_VERSION`은 패키지의 배포 하한과 같은 11.0이다 |
| 생성기 | 가리지 않는다. preset은 Ninja Multi-Config |
| 컴파일러 | Xcode의 clang. 앱 host는 Objective-C++(`OBJCXX`, ARC)다 |
| Skia | 대상 이름 `mac-arm64`, 자리 `third_party/skia-prep-mac-arm64` ([Skia 빌드 준비](../skia-build.md#macos-패키지와-링크-계약)) |

[`platform/macos.cmake`](../../cmake/platform/macos.cmake)가 아키텍처와 `CMAKE_OSX_DEPLOYMENT_TARGET`을 검사한다. [`compiler/clang.cmake`](../../cmake/compiler/clang.cmake)의 `-Wall -Wextra -Werror`는 컴파일러 ID `Clang`과 `AppleClang`, 언어 `CXX`와 `OBJCXX`에 모두 건다. Xcode의 clang은 ID가 `AppleClang`이라 하나만 적으면 경고 규율이 오류 없이 빠진다. Apple의 `AssertMacros.h`가 `check`·`verify`·`require`를 매크로로 덮지 않게 `__ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES=0`도 건다. 공개 헤더에 `check`라는 이름이 있어서다.

최소 판은 11이라 libc++의 부동소수점 `to_chars`(13.3부터)를 쓸 수 없다. chrono 값의 `operator<<`와 실수 `std::format`이 그것을 부르므로, test가 날짜·요일을 Catch2로 적을 때는 [`chrono_string_maker.h`](../../tests/chrono_string_maker.h)를 거친다.

preset은 둘이다. `macos-arm64-core`는 core·앱 host 라이브러리·core test를, `macos-arm64`는 예제와 그 smoke test까지 세운다.

```sh
pwsh -Command "& ./scripts/fetch_skia.ps1 -Target mac-arm64 -Configuration Debug,Release"
cmake --preset macos-arm64
cmake --build --preset macos-arm64-debug
ctest --preset macos-arm64-debug
open build/macos-arm64/Debug/luil_demo.app
```

예제는 앱 번들(`luil_hello.app`, `luil_demo.app`, `luil_video.app`, `luil_tool_window.app`)이다. OS 알림(UserNotifications)이 번들 식별자가 있고 서명된 앱에서만 서기 때문이다. [`examples/macos.cmake`](../../examples/macos.cmake)가 [`examples/macos/Info.plist.in`](../../examples/macos/Info.plist.in)을 대상마다 채우고(번들 식별자 `io.github.yuldk.luil.hello`·`io.github.yuldk.luil.demo`·`io.github.yuldk.luil.video`·`io.github.yuldk.luil.tool`, 최소 판 11.0, `NSHighResolutionCapable`), 빌드 뒤 `codesign --force --sign -`로 ad-hoc 서명한다. 배포용 서명(Developer ID·공증)은 아니다.

- `open`으로 띄우면 Launch Services가 번들로 세운다. 터미널에 로그를 보려면 안의 실행 파일을 바로 띄운다: `build/macos-arm64/Debug/luil_demo.app/Contents/MacOS/luil_demo`. smoke test(`$<TARGET_FILE:...>`)도 이 실행 파일을 부른다.
- demo의 견본 그림은 `Contents/Resources/assets`에, 동영상 데모의 견본은 `Contents/Resources/video`에 둔다. `Contents/MacOS`에 코드가 아닌 파일이 있으면 codesign이 번들 서명을 거절해서다. demo의 `executable_directory()`가 번들 안에서는 그 자원 폴더를 답한다 (Windows는 그대로 실행 파일 옆이다).

test는 빌드한 기계에서 그대로 돈다. Windows 프리셋은 Windows 호스트에서만, 이 프리셋은 macOS 호스트에서만 보인다 (`condition`). 키 변환(`src/macos/macos_input.cpp`)은 AppKit을 모르는 순수 층이라 core test에 들어가고, 예제의 `--smoke-test`가 창을 보이지 않은 채 첫 frame을 그려 host를 확인한다. 플랫폼 서비스는 `luil`을 링크한 `luil_macos_platform_tests`가 실제 OS로 본다 (Windows의 `luil_tests` 자리다). 창 정책(창 밖 popup 판, 테두리 없는 창, caption 끌기, 처음 자리)은 표지 `window`가 붙은 test가 예제 `luil_tool_window`를 실제 창으로 띄워 입력 대본(`tests/macos/*.script`)으로 본다 ([macOS 창 정책](../macos-window-design.md#검증)). 그 test는 입력 대본을 넣은 구성(`LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS`)에만 있다. 창이 잠깐 앞에 서고 활성을 Finder에 넘기는 test도 있어, 로그인한 화면이 있는 기계에서 돈다. 화면이 잠겨 있으면 앱이 활성을 얻을 수 없어 메뉴·상태 항목 test는 건너뛴다. 전부 보려면 잠금을 풀고 돌린다. 그래서 macOS test preset은 이 표지를 빼서 일하는 중에도 돌릴 수 있다. 따로 돌릴 때는 `ctest --test-dir build/macos-arm64 -C Debug -L window`다. preset 없이 `ctest --test-dir`로 돌리면 함께 돈다.

### 앱 host

진입점은 [`luil::macos::run_application`](../../include/luil/macos/macos_app.h)이다. 메인 thread가 luil의 UI thread이고, 앱 delegate는 `app_delegate`로 불리고, `window_delegate`([`window_delegate.h`](../../include/luil/app/window_delegate.h))도 구현했으면 macOS host가 그 훅(창 이동·배치·배경 효과 보고·파일 놓기·둘째 인스턴스 인자·네이티브 창)도 부른다 — Windows용 앱 delegate를 그대로 넘긴다.

| 경계 | macOS |
| --- | --- |
| 실행 루프와 깨우기 | `NSApplication`의 run loop. 다른 thread의 깨우기는 `CFRunLoopPerformBlock`(공통 모드)이라 창 크기를 끄는 동안에도 돈다 |
| 창과 표면 | 주 창과 보조 창(`ui_frame::windows`), 도킹 표면(`ui_frame::docked_surfaces`), popup 판(`ui_frame::popups`). 소유된 보조 창은 주 창 위에 뜨는 `NSPanel`, 독립 창은 보통 창, 도킹 표면은 테두리 없고 활성화되지 않는 판이다. 창마다 렌더러·입력 router·웹뷰를 따로 갖는다. 제목 막대는 시스템의 것이라 `ui_platform::window_caption`이 거짓이고 `caption_element`는 자리를 차지하지 않는다. 그 앱 단추는 제목 막대 부속 view에 선다. `application_config::borderless`면 제목 막대 없이 앱이 caption을 그리고 host가 Win32와 같은 규칙으로 끌기·창 단추를 판정한다 ([macOS 창 정책](../macos-window-design.md)) |
| 창 모양 | 투명 바탕(`presentation = layered`, `layered_click_through`), 둥근 모서리(`corner_radius`), 늘 위(`topmost`, 실행 중에는 `ui_frame::topmost`), 모든 공간(`all_spaces`), 활성화 정책(`activation`, 기본은 번들의 `LSUIElement`). 주 창과 독립 창은 테두리가 없어도 키 창이 된다 |
| 배치·전체 화면 | 처음 자리는 `initial_placement`(Windows와 같은 거르기) → `initial_position` → 가운데다. 주 창 배치를 `window_delegate::make_window_placement_message`로 알리고(확대·전체 화면이면 돌아갈 자리), 처음 자리는 창이 보인 뒤 한 번 알린다. 제목 막대가 없는 창의 확대는 host가 든다. caption 끌기는 끝에 한 번 알리고 걸음마다 `on_window_moving`으로 앱이 자리를 고친다. `window_placement_request`와 `ui_frame::fullscreen`을 따른다. 제목 막대가 있는 보조 창은 시스템의 전체 화면인 동안 배치(`ui_window::placement`)를 알리지 않는다. 보조 창의 배치는 `fullscreen`이 늘 거짓이라, 알리면 앱이 화면을 덮은 크기를 돌아갈 자리로 저장하기 때문이다. 모니터 목록은 `ui_frame::displays`로 알린다 |
| 배경 효과 | 창 내용 맨 아래의 `NSVisualEffectView`(창 뒤 섞기)다. mica는 창 바탕, mica_alt는 창 아래 바탕, acrylic은 HUD 재질이다. 투명도 줄이기·대비 늘리기면 세우지 않고 까닭을 알린다. popup 판은 acrylic만 선다 |
| 화면 좌표 | 주 화면 왼쪽 위 원점, 아래로 는다. 단위는 점 × 주 화면 배율이다 (`screen_point`, `window_placement`, `window_screen_anchor`) |
| 렌더러 | Metal(Ganesh)이 먼저다. view layer의 자식 `CAMetalLayer`에 그리고, 만들거나 그리다 실패하면 CPU(Skia raster → CGImage layer 내용)로 물러선다. 한 번 물러서면 다시 쓰지 않는다. `gpu`·`direct3d`는 Metal을 요구한다. 보이지 않는 창(최소화·완전히 가림)에는 그리지 않는다 |
| 배율 | 창이 놓인 화면의 `backingScaleFactor`(레티나 2) |
| 글꼴 | `SkFontMgr_New_CoreText`, 기본 UI 서체는 시스템 서체(`.AppleSystemUIFont`). codicon은 라이브러리에 싣는다 |
| 입력 | 마우스·트랙패드·키보드. Command가 주 단축키(`key_chord::control`의 자리, 단축키 글은 ⌥⇧⌘ 꼴 — `ui_platform::command_key_shortcuts`), Option이 낱말 이동이고 Command+화살표는 줄·글의 처음과 끝이다. Control+클릭은 오른쪽 클릭이다. 앱 정의 커서는 `application_config::resolve_cursor`가 `NSCursor`로 옮긴다. 포인터 이동·hover는 앱이 뒤에 있어도 보이는 창이면 온다(`inactive_hover`, `NSTrackingActiveAlways`) |
| 메뉴 막대 | host가 앱·편집·윈도우 메뉴를 세운다. 가리기(⌘H)·기타 가리기(⌥⌘H)·종료(⌘Q)·최소화(⌘M)는 창의 view보다 메뉴가 먼저 받아 앱에 키로 가지 않는다. 닫기(⌘W)는 앱이 먼저이고, 앱이 갖지 않은 때에만 키 창을 닫는다. 키보드가 웹뷰에 있어도 같고 페이지는 그 키를 받지 못한다. `application_config::standard_menu_items`를 끄면 종료와 편집 메뉴만 서고 그 키들은 앱에 간다. 글은 `set_text_languages`, 없으면 OS 언어를 따른다 ([macOS 창 정책](../macos-window-design.md#9-메뉴-막대)) |
| 텍스트 입력 | `NSTextInputClient`. 조합 글은 `post_composition`으로 보이고 확정은 insert 편집이다. 읽기 전용 칸과 암호 칸은 입력기를 거치지 않는다 ([macOS 입력기](text-input.md#macos-입력기)) |
| popup | popup마다 테두리 없는 비활성화 판(`NSPanel`)이다. 앵커 창의 자식 창으로 앵커 기준 자리에 그대로 서고 창 밖으로 나간다. 작업 영역 안으로만 민다. 앱을 활성화하거나 키 창을 빼앗지 않는다 ([macOS 창 정책](../macos-window-design.md#1-popup-판)) |
| 웹뷰 | WKWebView. 그 창(주 창·보조 창·도킹 표면) Skia view의 형제 NSView로 위층·아래층에 선다 ([웹뷰 합성](../webview-composition-design.md#macos-wkwebview)) |
| OS 알림 | UserNotifications(`UNUserNotificationCenter`). 앱 번들에서만 서고 맨 실행 파일은 `unsupported`다. 권한은 `app_permission::notifications`로 묻는다 ([OS 알림](../os-notification-design.md#macos)) |
| 클립보드 | 일반 붙여넣기 판의 글·HTML·그림(PNG와 TIFF)·파일 URL. 잘라내기의 뜻은 이 라이브러리의 형식으로 싣고, 번호는 `changeCount`다. 바뀜은 앞에 있는 동안 번호를 견줘 알린다 |
| 파일 대화 상자 | `NSOpenPanel`·`NSSavePanel`을 소유 창의 sheet로 연다. 거르개는 모든 거르개의 확장자를 합친다 |
| OS 끌어 놓기 | `accept_file_drop`이면 창 view가 파일·주소·글·HTML·그림 끌기를 받는다. 원시 데이터는 끌기의 `NSPasteboard*`이고 `drop_data.h` 도우미가 읽는다 |
| 화면 남기기 | `capture_request`·`record_request`를 그리기와 같은 상태로 raster에 다시 태워 무손실 WebP로 남긴다 |
| 작업 표시줄·트레이·전역 단축키 | 진행률·오버레이는 Dock 타일, 점프 목록은 Dock 메뉴(누르면 그 인자로 새로 띄운다), 트레이는 메뉴 막대 상태 항목, 전역 단축키는 Carbon `RegisterEventHotKey`(조합의 Ctrl이 Command)다 |
| 햅틱 | `NSHapticFeedbackManager`(Force Touch 트랙패드) |
| 접근성 | 창마다 VoiceOver 다리 하나가 tree와 popup의 접근 요소를 `NSAccessibilityElement`로 세운다. 누름·초점은 입력으로, 값·펼침은 액션으로 돌아온다 ([접근성](../accessibility-design.md)) |
| 시스템 외양 | 밝은·어두운 모양, 강조색, 대비·움직임·투명도 줄이기를 따른다 |
| HTTP·WebSocket | `http_client`는 NSURLSession 위에 서고 몸 풀기와 배달은 client의 thread가 한다 (다른 플랫폼과 같다). WebSocket은 NSURLSessionWebSocketTask다. gzip·deflate는 시스템이 늘 풀고, 상태 줄의 이유 글과 헤더의 차례는 오지 않으며, 로컬 닫기는 상대의 답을 기다리지 않는다 ([`macos_http_client.mm`](../../src/net/macos/macos_http_client.mm), [`websocket_transport.mm`](../../src/net/macos/websocket_transport.mm)) |
| 비밀 저장소 | 로그인 keychain의 일반 암호 항목이다. `service`가 서비스, `name`이 계정 이름이다. NUL을 품은 이름은 거절한다 ([비밀 저장소](../secret-store-design.md#macos)) |
| 파일 감시 | 감시마다 FSEvents stream 하나(파일 단위 이벤트)다. 쌓이는 표지는 지금 있는지·파일 번호·본 이름으로 가른다 ([파일 감시](../file-watch-design.md#macos)) |
| 단일 인스턴스 | 사용자 임시 폴더의 잠금 파일(`flock`)이 첫째를 가린다. 둘째는 그 옆의 Unix 소켓으로 인자와 작업 폴더를 보낸다. 첫째는 배경 thread가 받아 메인 thread의 받는 함수에 건넨다. host는 `application_environment::instance`가 첫째면 받은 인자를 `window_delegate::on_instance_arguments`로 넘긴다 ([인자 넘기기](../single-instance-args-design.md#macos)) |
| 동영상 | `win32::media_player`는 AVPlayer와 내용 view 맨 위의 AVPlayerLayer view(`parent_window`는 `NSWindow*`), `win32::video_frame_player`는 AVPlayerItemVideoOutput의 BGRA 장이다. AVFoundation·CoreMedia·CoreVideo를 링크한다 ([동영상 재생](../video-playback-design.md#macos)) |
| 플랫폼 도구 | 파일 관리자에서 보이기는 `NSWorkspace`의 `activateFileViewerSelectingURLs:`(Finder에서 고른 채로), 외부 프로그램 실행은 `posix_spawnp`다. 막힌 동기 I/O 취소는 `unsupported`다 ([플랫폼 도구](../platform-services-design.md)) |

개발용 환경 변수 둘이 있다. 화면 기록·손쉬운 사용 권한 없이 host를 확인하는 길이다. 둘 다 `LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS`를 켠 구성에만 있다. **기본은 끈다** — 그 구성은 해당 소스(`input_script.mm`, `frame_capture.mm`)를 넣지 않아, 배포한 앱이 환경 변수로 입력을 받거나 화면을 파일로 내놓지 않는다. `macos-arm64-core`와 그것을 잇는 `macos-arm64` preset이 켠다. iOS preset은 켜지 않고, iOS에서 켜면 frame 갈무리만 선다.

| 변수 | 뜻 |
| --- | --- |
| `LUIL_MACOS_FRAME_CAPTURE=<png>` | 그린 frame마다 그 파일을 덮어쓴다 |
| `LUIL_MACOS_INPUT_SCRIPT=<file>` | 창이 뜬 뒤 대본의 클릭·키·입력기 조합을 앱 자신의 이벤트 큐에 넣는다. `snapshot`은 웹뷰까지 합성한 창 내용을, 창 id를 주면 그 창을 PNG로 적고 `window <id>`는 다음 명령을 그 창에 보낸다. `drop`은 파일 끌어 놓기, `sheet`는 파일 패널, `capture`·`record`는 화면 남기기를 밟는다. `frame`·`popups`·`titlebar`·`tracking`·`menu`는 창과 메뉴의 상태를 적고, `deactivate`는 앱을 뒤로 보낸다 (명령은 [`input_script.h`](../../src/macos/input_script.h)) |

## iOS

iPhone·iPad다. 플랫폼을 모르는 층(`luil_core`), UIKit 위의 앱 host(`luil`), 예제 둘(`luil_hello`, `luil_mobile_demo`)을 세운다. test는 이 기계에서 돌지 않는다 — 순수 층(HID 키 변환 `src/ios/ios_input.cpp`)은 macOS core test가 돌린다.

| 항목 | 값 |
| --- | --- |
| 플랫폼 | `CMAKE_SYSTEM_NAME=iOS`. `LUIL_IOS_ARCHITECTURE`는 arm64 하나다 (기기와 Apple Silicon 시뮬레이터). x86_64 시뮬레이터는 패키지가 없다. 최소 판 `LUIL_MINIMUM_IOS_VERSION`은 패키지의 배포 하한과 같은 15.0이다. 앱이 `CMAKE_OSX_DEPLOYMENT_TARGET`을 16.0·17.0 이상으로 올려도 경고 없이(`-Werror`) 지어진다 — host가 그 판에서 deprecated된 옛 길(`UIMenuController`, `attemptRotationToDeviceOrientation`, `traitCollectionDidChange:`)을 최소 판이 낮을 때만 컴파일한다 |
| SDK | `CMAKE_OSX_SYSROOT`가 iphoneos(기기)나 iphonesimulator(시뮬레이터)다. 어느 쪽인지가 Skia 패키지를 고른다 (`LUIL_IOS_SIMULATOR`) |
| 생성기 | preset은 Ninja Multi-Config |
| 컴파일러 | Xcode의 clang. 앱 host는 Objective-C++(`OBJCXX`, ARC)다. 경고 규율·`AssertMacros.h` 정의는 macOS와 같다 |
| Skia | 대상 이름 `ios-arm64`·`ios-arm64-simulator`, 자리 `third_party/skia-prep-ios-arm64[-simulator]` ([Skia 빌드 준비](../skia-build.md#ios-패키지와-링크-계약)) |

[`platform/ios.cmake`](../../cmake/platform/ios.cmake)가 SDK·아키텍처·`CMAKE_OSX_DEPLOYMENT_TARGET`을 검사한다.

```sh
pwsh -Command "& ./scripts/fetch_skia.ps1 -Target ios-arm64-simulator -Configuration Debug,Release"
cmake --preset ios-arm64-simulator
cmake --build --preset ios-arm64-simulator-debug
xcrun simctl install booted build/ios-arm64-simulator/Debug/luil_mobile_demo.app
xcrun simctl launch --console booted io.github.yuldk.luil.mobile-demo
```

기기는 `ios-arm64` preset이다. 예제 번들은 [`examples/ios.cmake`](../../examples/ios.cmake)가 [`examples/ios/Info.plist.in`](../../examples/ios/Info.plist.in)을 대상마다 채워 세운다 (장면 목록, 빈 시작 화면, 간접 입력, iPhone·iPad). 번들 id는 `LUIL_IOS_BUNDLE_PREFIX`(기본 `io.github.yuldk.luil`) 뒤에 `hello`·`mobile-demo`다.

- 예제는 앱이 부르는 것과 같은 `luil_ios_sign_bundle`([`ios/sign.cmake`](../../cmake/ios/sign.cmake), 빌드 뒤 단계는 [`ios/sign_bundle.cmake`](../../cmake/ios/sign_bundle.cmake))로 서명한다 ([소비자 계약](consumer-contract.md#ios-앱-번들)).
- 시뮬레이터 번들은 ad-hoc 서명이다. 앱 id·Keychain 권한은 실행 파일의 `__TEXT,__entitlements` 구역에 싣는다(Xcode의 시뮬레이터 빌드와 같다). 없으면 비밀 저장소가 `errSecMissingEntitlement`(-34018)로 거절되고, 서명에 실으면 프로비저닝 없는 제한 권한이라 앱이 뜨지 않는다.
- 기기 번들은 `LUIL_IOS_CODE_SIGN_IDENTITY`(개발자 신원)와 `LUIL_IOS_PROVISIONING_PROFILE`(.mobileprovision)을 주면 profile을 넣고 그 권한으로 서명한다. 주지 않으면 서명하지 않아 기기에 설치되지 않는다. 번들 id가 profile의 앱 id(끝이 `*`인 와일드카드 포함)에 들지 않으면 서명 단계가 원인과 함께 멈춘다 — 서명은 되어도 기기가 설치를 거절하기 때문이다. 예제마다 번들 id가 달라 와일드카드 profile이 편하다. 무료 계정의 profile은 와일드카드가 없고 앱 id 하나에만 맞으므로, `LUIL_IOS_BUNDLE_IDENTIFIER_<대상>`(예: `-DLUIL_IOS_BUNDLE_IDENTIFIER_luil_mobile_demo=<앱 id>`)으로 예제 하나의 번들 id를 그 앱 id에 맞추고 그 대상만 빌드한다 (`--target luil_mobile_demo`).
- 렌더러 경로는 실행 인자로 재현한다: `--renderer=cpu`, `--simulate-gpu-failure`, `--simulate-gpu-loss-after-frames=N` (`apply_debug_arguments`).

### 앱 host

진입점은 [`luil::ios::run_application`](../../include/luil/ios/ios_app.h)이다. `UIApplicationMain`을 불러 돌아오지 않으므로 driver·delegate는 프로세스와 함께 사는 객체여야 한다. 메인 thread가 luil의 UI thread이고, 앱 delegate는 플랫폼 중립 부분(`app_delegate`)만 불린다.

| 경계 | iOS |
| --- | --- |
| 실행 루프와 깨우기 | 메인 run loop. 다른 thread의 깨우기는 `CFRunLoopPerformBlock`(공통 모드)이다 (macOS와 같다) |
| 장면과 표면 | 장면(UIWindowScene) 하나, 창 하나다. 보조 창·도킹 표면은 무시한다. 창 caption이 없고 폼 팩터는 mobile이다 |
| 안전 영역 | 상태 표시줄·노치·홈 표시줄·소프트 키보드를 뺀 자리를 `make_metrics_message`로 알리고 그 원점에서 그린다. 밖의 거리는 `window_metrics::outside`다 (Android와 같다). 떠 있는 iPad 키보드는 내용을 밀지 않는다 |
| 수명 주기 | 장면이 앞에 서고 뒤로 갈 때 `make_lifecycle_message`다. 뒤로 갈 때는 배경 작업 시간(`beginBackgroundTask`)을 쥐고 logic이 그 메시지를 처리하면 놓는다. 앱도 `hold_background_work`로 더 쥘 수 있고, 만료되면 host가 곧바로 돌려주고 `make_background_expired_message`로 알린다 ([뒤로 갈 때의 저장](consumer-contract.md#뒤로-갈-때의-저장)). 뒤에 있는 동안은 그리지 않는다. 앱은 스스로 끝나지 않는다 — 끝내기·창 닫기 명령은 무시하고, 시스템이 끝낼 때(`applicationWillTerminate:`) 종료 신호를 돌린다 |
| 렌더러 | Metal(Ganesh) 다음 CPU다. 렌더러 파일은 macOS 것을 그대로 쓴다 (view layer의 자식 `CAMetalLayer`, CPU는 CGImage layer 내용). 그림판은 안전 영역 밖까지 표면 전체다 — 짧으면 layer가 늘리거나, iOS의 뒤집힌 좌표에서 아래에 붙는다. 장면이 뒤로 갈 때와 앞에서 메모리 경고를 받을 때 Metal의 GPU 캐시를 돌려주고 다음 frame이 다시 짓는다 — 뒤에 있는 앱이 쥔 메모리가 많으면 시스템이 먼저 끝낸다 |
| 배율·글자 크기 | `traitCollection.displayScale`(2·3). 글자 크기 설정(Dynamic Type)은 본문 글꼴의 확대 표로 옮긴다 (`set_system_font_sizes`) |
| 입력 | 손가락·Apple Pencil(압력·기울기, 한 frame 사이 표본까지)·트랙패드와 마우스(누름·hover·두 손가락 스크롤)·하드웨어 키보드. 키 이름과 단축키는 macOS 변환이다 (HID 자리 → Carbon 가상 키). 앱이 받은 키의 자동 반복은 host가 한다 |
| 텍스트 입력 | view가 `UITextInput`이다. 문서와 IME의 연결은 Android의 그림자 문서(`ime_session`)를 그대로 쓴다 (UTF-16 index). 글을 입력하는 중의 글자 키·Backspace·Return은 글 입력 체계(한글 등 조합)에, 나머지는 앱의 키다. 텍스트 칸에 초점이 없으면 빈 입력 view로 소프트 키보드를 띄우지 않는다. 사용자가 내린 키보드(iPad의 내리기 단추)는 같은 칸을 다시 누를 때까지 뜨지 않는다. 시스템이 점에서 가장 가까운 글 자리를 물으면(Space 막대를 길게 눌러 caret 끌기) 초점이 선 칸의 배치에서 답한다 |
| popup·편집 메뉴 | popup은 표면 위에 겹쳐 그린다. 텍스트 칸을 길게 누르면 시스템 편집 메뉴(`UIEditMenuInteraction`, iOS 15는 `UIMenuController` — 최소 판이 16 이상인 구성에는 들지 않는다)다. 시스템 메뉴의 붙여넣기만 다른 앱이 넣은 글을 묻지 않고 읽는다 — 앱이 그린 메뉴에서 읽으면 iOS가 거절한다(`PBErrorDomain` 13). 링크 안이면 링크 열기·주소 복사가 붙는다 |
| 화면 남기기 | macOS와 같이 무손실 WebP로 남긴다. popup은 따로 선 표면이 아니라 주 화면 위에 겹쳐 그린 층이라 popup만 남기지 않는다 — `capture_request`에 popup id를 주면 그 popup이 서 있는지만 확인하고 주 화면과 떠 있는 popup을 모두 담는다. `record_request`는 표면 id를 보지 않고 같은 그림을 모으며 녹화는 한 번에 하나다. popup만 잘라 남기지 않는 것은 화면에 보이는 그대로(겹침과 가림)를 남기는 쪽이 같은 그리기 길 하나로 되기 때문이다 |
| 웹뷰 | WKWebView. Skia view의 형제 UIView로 위층·아래층에 선다. 활성을 잃으면 논리 초점을 거두고, 돌아왔을 때 페이지가 아직 첫 응답자면 그 자리표에 되돌린다 |
| 클립보드 | UIPasteboard의 글·HTML·그림. 파일 목록 클립보드는 없다. 바뀜 알림은 내용을 읽지 않는 질문으로 짓는다 (붙여넣음 알림이 뜨지 않게) |
| 파일 대화 상자 | 문서 선택기. 열기는 임시 복사본이고 폴더와 저장은 결과의 `access`가 원본 폴더의 접근 권한을 보관한다. 저장은 기본 이름에 빠진 확장자를 보완하고 [앱에서 교체 동의를 받는다](../file-dialog-design.md#ios) |
| 기기 요청 | 화면 방향(view controller의 방향 묶음), 몰입 모드(상태 표시줄·홈 표시줄 숨김), 노치 밑 그리기를 옮긴다. 볼륨 키는 받을 길이 없다 |
| 햅틱 | `UIFeedbackGenerator`. `ui_platform_capabilities::haptics`는 기기에 진동 장치가 있을 때만 참이다 (Core Haptics `CHHapticEngine.capabilitiesForHardware.supportsHaptics`). iPhone은 참, iPad와 시뮬레이터는 거짓이다 |
| 접근성 | VoiceOver 다리가 tree와 popup의 요소를 `UIAccessibilityElement`로 세운다. 역할 표·값·알림 대조는 macOS와 같은 `accessibility_mapping` 층이다 |
| 시스템 외양 | 밝은·어두운 모양, 대비·움직임·투명도 줄이기. 사용자가 고르는 강조색은 없다 |
| OS 알림·HTTP·비밀 저장소·동영상 장 복사 | macOS와 같은 파일이다 (UserNotifications, NSURLSession, Keychain, AVPlayerItemVideoOutput) |
| 파일 감시 | FSEvents가 없어 kqueue(`EVFILT_VNODE`)다. 폴더마다 이름 → 파일 번호 표를 두고 견줘 바뀜·이름 바꿈을 가른다 ([`file_watcher_ios.cpp`](../../src/ios/file_watcher_ios.cpp)) |
| 단일 인스턴스 | 늘 첫째다 (Android와 같다) |
| 플랫폼 도구 | 파일 관리자에서 보이기·외부 프로그램 실행·막힌 동기 I/O 취소는 `unsupported`다 ([플랫폼 도구](../platform-services-design.md)) |
