# luil

luil은 Windows용 C++20 애플리케이션 프레임워크다. Skia로 UI를 그리고,
불변 element tree와 메시지 전달로 앱 상태·입력·렌더링을 연결한다.
CPU·Direct3D 렌더링, 여러 창과 팝업, 텍스트 입력, 접근성, 이미지,
비동기 HTTP와 WebView2 웹 콘텐츠를 제공한다.

## 라이선스

luil 자체 소스와 문서는 [MIT 라이선스](LICENSE)를 따른다.
third_party 의존성과 Codicons 자산에는 각 원본의 라이선스와 고지가 적용된다.
실행 파일 고지 생성기는 luil의 MIT 원문과 포함된 의존성의 고지를 함께 수집한다.

## 빌드 환경

- Windows 11 x64
- Visual Studio 2022 또는 2026, MSVC 19.40 이상
- Windows SDK 10.0.22621.0 이상
- CMake 4.2 이상
- PowerShell 7(`pwsh`). `scripts/`의 스크립트는 Windows에 기본으로 든 Windows PowerShell 5.1에서는 돌지 않는다

[CMakePresets.json](CMakePresets.json)에 라이브러리·예제·테스트 구성이 있다.
아래 명령은 저장소 루트에서 실행한다. Visual Studio 2022를 사용하면
`vs2026` 대신 대응하는 `vs2022` preset을 선택한다.

```powershell
git submodule update --init third_party/nlohmann_json
pwsh -Command "& ./scripts/fetch_skia.ps1 -Configuration Debug,Release"
pwsh -File scripts/fetch_webview2.ps1
cmake --preset vs2026-release
cmake --build --preset vs2026-release
```

의존성의 버전과 체크섬은 저장소에 고정되어 있다. CMake configure는
의존성을 내려받지 않고, 받아 둔 설치본이 고정한 것과 다르면 멈춘다.
자세한 준비 방법은 [Skia 빌드 준비](docs/skia-build.md)를 본다.
WebView2 Evergreen Runtime은 웹 콘텐츠 실행에 필요한 별도 구성 요소다.
웹뷰를 쓰지 않는 앱은 `-DLUIL_ENABLE_WEBVIEW=OFF`로 SDK 준비를 생략할 수 있다.
GPU가 필요 없는 작은 앱은 `-DLUIL_ENABLE_DIRECT3D=OFF`로 CPU 렌더러만 넣는다.
이 구성은 D3D12 장치를 열지 않고 Skia의 GPU 코드를 링크하지 않으며, 웹뷰도
기본으로 꺼진다. 자세한 내용은 [렌더링](docs/concepts/rendering.md)을 본다.

SVG·Lottie·AVIF·텍스트 모양 잡기(HarfBuzz)는 `LUIL_ENABLE_SVG`·`LUIL_ENABLE_LOTTIE`·
`LUIL_ENABLE_AVIF`·`LUIL_ENABLE_TEXT_SHAPING`으로 켠다. ICU가 없는 환경에서도 모양을
잡으려면 `LUIL_ENABLE_TEXT_SHAPING_FALLBACK`을 함께 켠다. 모두 기본은 끄고, 끈 기능은
링크하지도 고지에 싣지도 않는다 ([Skia 빌드 준비](docs/skia-build.md#기능별-아카이브)).

## 예제 실행

```powershell
cmake --preset vs2026-examples-debug
cmake --build --preset vs2026-examples-debug
build\vs2026-examples-debug\examples\Debug\luil_hello.exe
```

| 예제 | 실행 파일 | 플랫폼 | 내용 |
| --- | --- | --- | --- |
| [hello](examples/hello) | `luil_hello` | Windows, macOS, Android, iOS | 창과 버튼으로 구성한 최소 앱 |
| [widgets](examples/widgets) | `luil_widgets` | Windows, Android | 컨트롤과 입력 요소 사용법 |
| [demo](examples/demo) ([사용 안내](docs/demo-guide.md)) | `luil_demo` | Windows, macOS | UI·창·이미지·HTTP·웹뷰 통합 예제 |
| [mobile_demo](examples/mobile_demo) | `luil_mobile_demo` | Windows, Android, iOS | 휴대폰·태블릿 꼴의 데모. Windows에서는 창 폭을 바꿔 두 꼴을 본다 |
| [video](examples/video) | `luil_video` | Windows, macOS | OS 동영상 재생기의 화면을 luil 트리에서 자막·단추와 함께 그리는 예제 |
| [tool_window](examples/tool_window) | `luil_tool_window` | macOS | 테두리 없는 작은 도구 창을 주 창으로 쓰는 앱 |
| [selected_nodes](examples/selected_nodes) ([연결 방법](docs/selected-nodes.md)) | `luil_selected_nodes` | Windows | 앱이 상태를 쥐는 부품 여섯(동영상·소리 등)을 함께 조립한 예제 |

첫 앱의 구성은 [시작 가이드](docs/how-to-start.md)에 설명되어 있다.

## 프로젝트에 연결

소스 트리를 포함할 때와 설치 패키지를 사용할 때 모두 `luil::luil`을 링크한다.

```cmake
add_subdirectory(third_party/luil)
target_link_libraries(my_app PRIVATE luil::luil)
```

설치 패키지에서는 다음과 같이 연결한다.

```cmake
find_package(luil 0.1 REQUIRED)
target_link_libraries(my_app PRIVATE luil::luil)
```

공개 헤더는 `luil/` 아래에 있다. 필요한 헤더를 선택하거나
`#include <luil/luil.h>`로 공개 API 전체를 포함한다.
C++20과 UTF-8 컴파일 요건은 타깃을 통해 전파된다.
앱과 Skia의 CRT 설정은 일치해야 하며, 실행 파일에는 폰트와 고지를 담은
리소스 스크립트가 필요하다. [소비자 통합 계약](docs/concepts/consumer-contract.md)에
설치·리소스·플랫폼 의존성 설정을 설명한다.

## 테스트

```powershell
git submodule update --init third_party/catch2
cmake --preset vs2026-tests-debug
cmake --build --preset vs2026-tests-debug
ctest --preset vs2026-tests-debug
cmake --preset vs2026-tests-release
cmake --build --preset vs2026-tests-release
ctest --preset vs2026-tests-release
```

Windows에서는 구성·빌드·테스트에 같은 이름을 쓴다. Debug와 Release의 Catch2
실행 파일 목록이 섞이지 않도록 각각 `build/vs2026-tests-debug`와
`build/vs2026-tests-release`에 구성한다. 이전 `build/vs2026-tests` 캐시의
옵션은 새 폴더에서 다시 지정한다. Release에는 messaging의 AddressSanitizer 검증이 포함된다.
`smoke` 레이블은 보이지 않는 창에서 CPU·Direct3D·fallback 경로를 확인하며,
`package` 레이블은 설치 위치를 옮긴 뒤 외부 소비자 프로젝트를 빌드한다.

화면에 창을 띄우는 시험에는 `desktop` 레이블이 붙고 위의 test preset은 그것을 뺀다.
ctest는 이 시험을 비활성으로 띄워 쓰던 창의 초점을 두지만, 창은 화면에 뜨고 전체 화면 시험은 모니터를 덮으며
최대화를 청하는 시험은 활성이 될 수 있다. 창·렌더러·실행 중 실패를 고쳤으면 손을 뗄 수 있을 때 따로 돌린다.
레이블을 거르지 않는 `ctest --test-dir`는 `desktop`까지 돈다.

```powershell
ctest --test-dir build/vs2026-tests-debug -C Debug -L desktop
```

소스 형식은 `pwsh -File scripts/check_source_style.ps1`로 검사한다. 줄 배치는 formatter가 아니라
손으로 맞춘다 ([코드 컨벤션](docs/code-style.md)). 문서는
`pwsh -File scripts/check_doc_links.ps1`로 검사한다. 저장소 상대 링크, 역따옴표로 적은 파일 이름과
식별자가 저장소에 있는지, 소스의 줄 번호를 적지 않았는지, 요소가 [컴포넌트 안내](docs/components.md)에
모두 있는지를 본다. 저장소 밖의 이름은 그 스크립트의 허용 목록에 까닭과 함께 더한다. 두 검사는
`ctest`의 `luil_source_style`과 `luil_doc_links`로도 돈다.

터치·펜의 실제 Win32 입력 경로는 선택적으로 빌드하는 `luil_pointer_integration`으로
검증한다. 일반 `ctest`에는 포함하지 않으며, 전용 대화형 Windows 환경에서 명시적으로
실행한다. 빌드·실행 방법과 검증 범위는 [터치·펜 입력 설계](docs/touch-pen-input-design.md#uia와-네이티브-입력-자동화의-역할)를 참조한다.

Android와 iOS의 SMB client는 기본적으로 꺼져 있다. 필요한 구성에서 `-DLUIL_ENABLE_SMB=ON`을
주고 [모바일 패키지와 고지](docs/concepts/consumer-contract.md#smb)를 함께 확인한다. 켜기 전에
libsmb2 서브모듈을 받는다.

```powershell
git submodule update --init third_party/libsmb2
```

Android arm64에서도 세운다. core test는 adb로 연결한 기기에서 돌고, 예제는 Gradle이
APK로 싼다. Android Studio(SDK·JBR), NDK r27d, Ninja가 필요하다
([빌드 체계](docs/concepts/build-system.md#android)).

```powershell
git submodule update --init third_party/nlohmann_json third_party/catch2
pwsh -Command "& ./scripts/fetch_skia.ps1 -Target android-arm64 -Configuration Debug,Release"
pwsh -File scripts/fetch_game_activity.ps1
$env:ANDROID_NDK_HOME = "$env:LOCALAPPDATA\Android\Sdk\ndk\27.3.13750724"
cmake --preset android-arm64 -DCMAKE_MAKE_PROGRAM="<ninja.exe 경로>"
cmake --build --preset android-arm64-release
ctest --preset android-arm64-release
```

macOS arm64(Apple Silicon, macOS 11 이상)에서도 세운다. AppKit host 위에서 hello·도구 창·데스크톱 demo·video 예제가
뜬다. Xcode와 Ninja가 필요하다 ([빌드 체계](docs/concepts/build-system.md#macos)).

```sh
git submodule update --init third_party/nlohmann_json third_party/catch2
pwsh -Command "& ./scripts/fetch_skia.ps1 -Target mac-arm64 -Configuration Debug,Release"
cmake --preset macos-arm64
cmake --build --preset macos-arm64-debug
ctest --preset macos-arm64-debug
```

iPhone·iPad(iOS 15 이상, 기기와 Apple Silicon 시뮬레이터)도 세운다. UIKit host 위에서 hello와 모바일 demo가
뜬다 ([빌드 체계](docs/concepts/build-system.md#ios)).

```sh
git submodule update --init third_party/nlohmann_json
pwsh -Command "& ./scripts/fetch_skia.ps1 -Target ios-arm64-simulator -Configuration Debug,Release"
cmake --preset ios-arm64-simulator
cmake --build --preset ios-arm64-simulator-debug
```

## 문서

- [문서 안내](docs/README.md): 기능별 사용법과 설계 문서
- [컴포넌트 안내](docs/components.md): 필요한 UI 요소와 관련 예제
- [스레드 모델](docs/concepts/threading-model.md): 상태 소유권과 메시지 흐름
- [불변 tree](docs/concepts/immutable-tree.md): 게시·배치·조회 규칙
