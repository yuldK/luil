# 렌더링

UI 스레드는 logic이 게시한 `ui_frame`과 input의 `interaction_snapshot`을 표면의 크기·DPI·창 상태와 결합한다. 내부 [`frame_state`](../../src/host/frame_state.h)는 물리 픽셀 크기, `dpi_scale`, backend 정보, 테마·accent·고대비 색, 앱이 실은 스타일 포인터, maximized 상태, interaction, tree와 글꼴 포인터, 웹뷰 영역인 `holes`를 담는다. tree·스타일·글꼴 포인터는 렌더 호출 동안 유효해야 한다.

`frame_palette()`가 스타일·테마·accent에서 팔레트 하나를 만든다. [`draw_frame()`](../../src/host/frame_state.cpp)이 그것과 스타일의 치수로 `draw_context`를 구성하고, 창은 같은 팔레트로 DWM 테두리와 웹뷰의 바닥색을 정한다. tree가 없으면 배경만 그린다. tree가 있으면 element와 초점 테·tooltip·drag 표시를 그린 뒤 `holes`의 물리 픽셀 사각형을 알파 0으로 비운다.

## 테두리는 상자 안에 든다

모든 그리기는 안티에일리어싱이 켜져 있어(`solid_paint`), 상자 가장자리에 **가운데로** 그린 1 논리 픽셀 획은 경계의 양쪽 픽셀에 반씩 번진다. 배율 1·1.25·1.5에서 흐린 두 줄이 되고 반은 이웃 요소의 자리에 떨어진다. 테두리는 `draw_inset_border(canvas, box, radius, width, color)`로 그린다 — 획의 중심을 반 획 안으로 들여 획 전체가 상자 안의 물리 픽셀을 덮고, 바깥 반지름에서 반 획을 뺀 반지름으로 모서리를 맞춘다. 한 줄 입력·여러 줄 입력·dropdown·날짜·색 칸·toast·group·글 tooltip이 이것을 쓰고, panel·info bar·rich tooltip은 같은 규칙을 직접 그린다. `tests/inset_border_tests.cpp`가 배율 1·1.25·1.5·2에서 가장자리 바깥 픽셀이 바탕 그대로인지 본다.

## Backend와 실패 처리

내부 [`skia_renderer`](../../src/host/skia_renderer.h)의 가상 함수는 `backend()`, `resize()`, `render()`다. 제시는 각 backend의 `render()` 안에서 처리한다. 이 interface와 실패 물러섬 정책인 `renderer_host`는 플랫폼을 모른다. 플랫폼은 GPU·CPU 렌더러를 만드는 함수와 오류 글에 쓸 GPU 이름을 `renderer_factories`로 넘긴다. Win32에서 CPU backend는 Skia raster 결과를 GDI로 제시하고, Direct3D backend는 D3D12와 Skia Ganesh로 그린 swap chain을 DirectComposition에 붙인다. 웹뷰가 놓이는 합성 자리(`underlay()`)는 Win32 확장인 [`composition_renderer`](../../src/win32/skia_renderer.h)가 낸다. Android에서 CPU backend는 네이티브 창의 버퍼를 잠가 그 메모리에 그리고, Vulkan backend는 Skia Ganesh로 그린 스왑체인 이미지를 표시한다 ([아래](#android의-vulkan)).

`renderer_host`의 정책은 [`renderer_mode`](../../include/luil/app/renderer_policy.h)로 정한다.

| 모드 | 동작 |
| --- | --- |
| `cpu` | CPU renderer만 생성한다. |
| `direct3d` | Direct3D 생성·resize·render 실패를 호출자에게 반환한다. 창을 띄운 뒤의 실패는 앱에 알린 뒤 창을 닫는다 ([실행 중 실패](threading-model.md#실행-중-실패)). |
| `gpu` | 이 플랫폼의 GPU 경로다. Windows에서는 `direct3d`와 같고 Android에서는 Vulkan이다. 앱이 플랫폼마다 다른 값을 쓰지 않도록 둔다. |
| `automatic` | GPU(Windows는 Direct3D, Android는 Vulkan)를 우선하며 생성·resize·render 실패 시 CPU로 전환한다. |

**제출하지 못한 frame은 render 실패다.** 표시 호출의 결과만으로는 모자란다. Skia는 GPU에 일을 내지 못하면 장치가 멀쩡해도 자기 컨텍스트를 스스로 버리고, 그 뒤의 호출은 조용히 지나간다. 이때 `Present`는 성공하고 창은 빈 채로 남는다. 그래서 렌더러는 표시하기 **전에** 셋을 함께 본다.

- flush 결과가 실패다 (`FlushResult::fSuccess`).
- `submit()`이 `false`를 돌려준다.
- 제출한 뒤 컨텍스트가 버려져 있다 (`GrDirectContext::abandoned()`).

하나라도 해당하면 그 frame을 표시하지 않고 `render()`가 `false`를 돌려준다. 이후는 위 표의 정책 그대로다. `automatic`은 같은 호출 안에서 CPU로 그 frame을 다시 그리고, GPU를 요구한 모드는 오류를 호출자에게 돌려준다. Direct3D는 크기 변경과 글자 픽셀 배치 변경 앞의 제출도 같은 기준으로 본다. 오류 글은 제출 실패라고 적고, Direct3D 장치를 실제로 잃었을 때만 `GetDeviceRemovedReason()`의 HRESULT를 붙인다.

**크기를 바꾸다 실패한 Direct3D 표면은 다음 그리기에서 다시 만든다.** 스왑체인의 크기를 바꾸려면 백버퍼를 감싼 표면을 먼저 놓아야 해서, `ResizeBuffers`나 다시 감싸기가 실패하면 표면이 하나도 남지 않는다. 렌더러는 표면이 없으면 마지막으로 요청받은 크기로 다시 만들고, 만들지 못하면 `render()`가 그 오류를 돌려준다. 크기가 옛 값으로 돌아온 요청도 다시 만든다. GPU를 요구한 모드에는 CPU로 물러설 길이 없어 이 길이 오류 보고로 끝나야 한다.

CPU 전환도 실패하면 오류를 반환한다. CPU로 전환한 host가 다음 frame에서 자동으로 Direct3D를 다시 시도하지는 않는다. 전환 시 이전 DirectComposition target을 해제해야 GDI 결과가 화면에 드러난다.

### GPU 실패를 재현하는 주입점

내부 [`renderer_fault_injection`](../../src/host/skia_renderer.h)에 세 자리가 있다. 표면마다 따로 준다.

| 필드 | 실패하는 자리 | 보는 것 |
| --- | --- | --- |
| `at_creation` | GPU 렌더러를 만들 때 | 처음부터 CPU로 시작하는 길 |
| `after_frames` | 이만큼 그린 뒤. 렌더러를 부르지 않고 host가 실패로 친다 | 제시에 붙은 창을 놓고 물러서는 순서 |
| `abandon_context_after_frames` | 이만큼 그린 뒤의 frame **안에서**, 그림을 다 그리고 제출하기 바로 앞. Skia 컨텍스트만 버리고 장치는 그대로 둔다 | 렌더러가 제출 실패를 스스로 알아채는가 |

앞의 둘은 창 설정(`simulate_direct3d_failure`, `simulate_direct3d_loss_after_frames`와 다른 플랫폼의 `simulate_gpu_*`)으로도 켠다. 셋째는 라이브러리 시험 전용이라 공개 설정에 없다. 렌더러를 직접 세우는 시험에서 이렇게 준다.

```cpp
const auto host { luil::win32::create_renderer_host(window, luil::renderer_mode::automatic, { .abandon_context_after_frames = 1 }, composition_device, {}, error) };
```

첫 frame은 GPU로 표시되고, 둘째 `render()`는 안에서 실패를 알아채 CPU로 그린다. 예는 [`tests/direct3d_submit_failure_tests.cpp`](../../tests/direct3d_submit_failure_tests.cpp)와 [`tests/macos_metal_submit_failure_tests.mm`](../../tests/macos_metal_submit_failure_tests.mm)에 있다. 하드웨어 어댑터나 Metal device가 없으면 건너뛴다. Direct3D와 Metal 렌더러가 이 주입을 받고, Vulkan 렌더러는 제출 결과를 이미 보고 있어 주입점을 두지 않았다.

크기나 글자 픽셀 배치를 바꾸다 Direct3D의 백버퍼를 다시 감싸지 못하는 실패는 공용 주입점이 아니라 Win32 확장([`composition_renderer::fail_next_surface_setup`](../../src/win32/skia_renderer.h))이 재현한다. Vulkan과 Metal 렌더러도 감싸기에 실패하면 오류로 답하지만 그 실패를 재현하는 자리는 없다. 시험 전용이며, 다음에 표면을 감쌀 때 고른 자리(`GetBuffer` 또는 Skia의 감싸기)에서 한 번만 실패한다. 크기나 글자 픽셀 배치를 바꾸기 바로 앞에 건다. 앞의 백버퍼를 이미 감싼 마지막 백버퍼에서 실패하므로, 감싼 것까지 놓고 다음 그리기에서 다시 만드는지를 본다.

## CPU 전용 빌드

`LUIL_ENABLE_DIRECT3D=OFF`로 구성하면 Direct3D 렌더러 대신 "없음"을 돌려주는 stub이 들어간다. 모드별 동작은 다음과 같다.

| 모드 | CPU 전용 빌드의 동작 |
| --- | --- |
| `cpu` | 기본 빌드와 같다. |
| `automatic` | Direct3D 생성 실패와 같은 길로 CPU에 물러선다. |
| `direct3d` | 창 생성이 실패한다. smoke test에서는 종료 코드가 77이다. |

표면은 DirectComposition device도 만들지 않으므로 프로세스에 D3D12·DXGI가 올라오지 않는다. 앱 코드는 바꿀 필요가 없다. 나중에 GPU가 필요해지면 옵션만 다시 켠다.

CPU로 그리면 D3D12·DXGI의 장치·큐·스왑체인이 프로세스마다 잡는 메모리가 들지 않는다. 이 차이는 렌더러 모드에서 나고 빌드 옵션에서 나지 않는다. 빌드 옵션이 줄이는 것은 실행 파일 크기와 올라오는 DLL(D3D12·DXGI·D3DCompiler)이다. 4K에서 계속 움직이는 화면처럼 프레임 예산이 빠듯한 앱에 Direct3D가 필요하다.

## Android의 Vulkan

Android 앱 host([`android_app.h`](../../include/luil/android/android_app.h))의 기본 모드는 `automatic`이다. `libvulkan.so`를 dlopen하므로 Vulkan이 없는 기기에서도 라이브러리가 열리고 CPU로 물러선다.

**장치와 스왑체인의 수명이 다르다.** 창은 회전이 아닌 일(홈, 화면 끄기, 다른 앱)마다 사라졌다 다시 생긴다. [`vulkan_device`](../../src/android/vulkan_device.h)(인스턴스, 장치, queue, Skia context)는 Activity가 사는 동안 하나로 남고, 창마다 [`vulkan_skia_renderer`](../../src/android/vulkan_skia_renderer.h)가 `VkSurfaceKHR`과 스왑체인만 새로 세운다. 창이 사라지면 Skia가 쥔 GPU 자원을 돌려준다(`freeGpuResources`).

- 스왑체인은 FIFO(수직 동기)이고 이미지 수는 표면의 최소값이다. 형식은 CPU 경로와 같은 RGBA다.
- 이미지를 받을 때 새 semaphore로 기다리고, 다 그리면 이미지마다 하나인 semaphore에 신호한 뒤 표시한다. 낡은 스왑체인(`VK_ERROR_OUT_OF_DATE_KHR`)은 다시 세운다.
- 아직 한 번도 그리지 않은 이미지가 남아 있는 동안은 semaphore 대신 fence로 받아 CPU에서 기다린다. 새 이미지는 레이아웃이 UNDEFINED이고 Skia가 그 전환 장벽을 TOP_OF_PIPE에서 시작해, semaphore를 기다리는 단계와 이어지지 않기 때문이다(동기화 검증의 `SYNC-HAZARD-WRITE-AFTER-READ`). 스왑체인이 설 때 처음 몇 frame만 해당한다.
- 전변환은 identity다. 회전은 컴포지터가 한다. 회전된 표면에 identity를 쓰면 Android는 표시할 때마다 `VK_SUBOPTIMAL_KHR`을 돌려주므로, 그 까닭이면 다시 세우지 않는다. HWC가 회전한 레이어를 직접 합성하지 못하는 기기에서는 GPU 합성으로 내려간다.
- GPU 대기(스왑체인을 다시 세우거나 버리기 전, 이미지 받기)는 상한이 있다. 빈 제출에 fence를 걸어 [`fence_wait.h`](../../src/host/fence_wait.h)의 예산만큼 쪼개 기다리고, 넘기면 실패로 돌려 물러섬에 맡긴다.
- 장치를 잃거나 그리다 실패하면 CPU로 물러선다. Windows는 표면 하나가 물러서지만 Android는 **Activity 전체**가 물러선다. 창이 다시 생겨도 CPU로 그리고 장치를 놓는다. 물러설 때는 Vulkan 렌더러가 먼저 사라져 창과의 연결을 끊는다. 창은 생산자를 하나만 받으므로 그래야 CPU 렌더러가 버퍼를 잠글 수 있다.

**경로 재현.** 앱이 `apply_debug_properties(config)`를 부르면 시스템 속성으로 모드와 실패 주입을 바꿔 띄울 수 있다. 예제는 부른다.

```powershell
adb shell setprop debug.luil.renderer cpu                      # auto, cpu, gpu
adb shell setprop debug.luil.simulate_gpu_failure 1            # 생성 실패
adb shell setprop debug.luil.simulate_gpu_loss_after_frames 3  # 세 frame 뒤 손실
adb shell setprop debug.luil.renderer "''"                     # 지운다
```

고른 렌더러는 logcat의 `luil` 태그에 `renderer vulkan on <장치 이름>`처럼 남는다. 장치는 `vulkan device created`가 Activity마다 한 번이다.

**검증 레이어.** Khronos [Vulkan-ValidationLayers](https://github.com/KhronosGroup/Vulkan-ValidationLayers/releases) 릴리스의 `android-binaries-<판>.zip`에서 `arm64-v8a/libVkLayer_khronos_validation.so`를 꺼내 `<dir>/arm64-v8a/`에 두고 debug APK에 함께 싼다. debug APK는 디버그 가능 앱이라 시스템 속성으로 레이어를 켤 수 있다. 오류는 logcat의 `VALIDATION` 태그로 나온다. 동기화 검증은 기본으로 꺼져 있으므로 `debug.vulkan.khronos_validation.validate_sync`를 `true`로 함께 켠다. identity 전변환을 쓰므로 회전된 표면에서는 그것을 알리는 성능 경고(`WARNING-Swapchain-PreTransform`)가 난다.

```powershell
examples\android\gradlew.bat -p examples\android :app:assembleHelloDebug -Pluil.vulkanLayerDirectory=<dir>
adb shell setprop debug.vulkan.layers VK_LAYER_KHRONOS_validation
adb shell setprop debug.vulkan.khronos_validation.validate_sync true
adb shell setprop debug.vulkan.layers "''"                     # 끝나면 지운다
```

## 다시 그리기

[`window_surface`](../../src/win32/window_surface.cpp)는 frame·interaction 게시, 창 크기·DPI·테마 변경, timer를 무효화 요청으로 모으고 `WM_PAINT`에서 그린다. interaction은 표면 id로 걸러 다른 창의 hover·focus·drag가 섞이지 않게 하고, caption의 비클라이언트 hover를 합친다.

`ui_tree::next_update()`는 보이는 element와 tooltip의 가장 이른 갱신 시각을 반환한다. 플랫폼은 표면들의 예고를 모아 timer를 예약한다. 미래 시각은 그때 다시 그리라는 뜻이고, 현재 이하의 시각은 계속 갱신하라는 뜻이며, `nullopt`는 시간에 따른 그림 변경이 없다는 뜻이다. 앱 상태 자체의 시간 변경은 `logic_driver::next_tick()`과 `tick()`으로 처리한다.

Win32 timer는 현재 이하의 예고에 33ms, 16ms 미래 예고에 31ms(16 + 여유 15)를 건다. 실제 간격에는 메시지 큐와 OS timer의 지연이 더해진다.

현재는 해당 표면 전체를 다시 그려 제시한다. 부분 갱신을 도입한다면 요소가 예고 시각과 이전·다음 그림의 변경 영역을 함께 주고, 표면 좌표로 잘라 합친 뒤 그릴 수 있다. 오버레이 이동, 웹뷰 구멍, 배경 효과와 스왑체인별 이전 픽셀 보존을 함께 검증해야 한다.

## 웹뷰 합성

`webview_element`는 tree 안에서 웹뷰의 자리와 잘림을 제공한다. 렌더 전에 `apply_webviews()`가 배치와 가림 상태를 계산하고 renderer 아래의 composition visual에 페이지를 배치한다. native tree를 모두 그린 뒤 해당 영역만 비우므로 페이지가 드러난다. native 콘텐츠가 웹뷰 위를 가려야 하는 frame은 배치 계획에서 그 영역을 구멍 목록에서 제외한다.

CPU renderer의 `underlay()`는 null이므로 페이지를 합성할 수 없다. 이 경우와 WebView2를 만들 수 없는 경우에는 tree의 placeholder가 남는다. Direct3D에서 CPU로 전환한 표면도 웹뷰 합성 자리를 잃는다.
