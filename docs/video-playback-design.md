# 동영상 재생

로컬 MP4·AVI·MPEG-TS를 열고, 디코딩한 영상을 luil 캔버스에 그린다. 영상, 자막, 재생 컨트롤이 같은 클립·배율·그리기 순서를 따른다. 디코딩, 음성 출력, 재생 시계는 운영체제가 맡으므로 미디어 라이브러리를 함께 배포하지 않는다.

## 라이브러리 API와 동영상 전용 데모

Windows 앱은 `luil::luil`을 링크하고 논리 스레드에 `luil::win32::video_frame_player` 하나를 둔다. 로컬 파일을 `open(path)`한 뒤 `needs_tick()`인 동안 `update()`를 호출한다. `state()`가 `ready`가 되면 `play()`할 수 있고, `stop()`은 처음으로 되감는다. `ended`에서 다시 재생하거나 같은 인스턴스에 다른 파일을 열 수 있다. 오류가 나면 `state()`는 `failed`, `error()`는 실패한 작업과 오류 코드를 준다. 객체를 연 MTA 스레드에서 조작하고, 다 쓰면 그 스레드에서 `close()`한다. 현재 불변 프레임은 원본 종횡비를 유지하며 긴 변을 최대 1,920픽셀로 복사한다. [공개 헤더](../include/luil/win32/video_frame_player.h)

트리를 구성할 때는 `video_config::frame`에 `player.image()`를 넣고, `video_element` 생성자의 세 번째 인자로 자막과 버튼을 담은 `layer_element`를 넘긴다. 창 크기와 DPI가 바뀌면 영상과 오버레이 모두 같은 비율로 맞춘 영상 영역에 배치된다. SRT는 파일을 열 때 `luil::read_srt(path)`로 한 번 읽고, `luil::subtitle_at(cues, player.position())`로 현재 한글 자막을 고른다. 종료 시각과 다음 자막의 시작 시각이 같으면 다음 자막만 표시된다. [영상 요소](../include/luil/ui/video_element.h) · [SRT API](../include/luil/text/srt.h)

전용 데모 `luil_video.exe`는 8초 풍경 샘플 **능선의 새벽**으로 열린다. 생성한 풍경 이미지에 느린 카메라 이동, 짧은 연주음과 UTF-8 한글 SRT를 넣었다. 상단에서 **MP4 · AVI · TS**를 직접 고르고, 오른쪽 테마 버튼으로 시스템 → 어두움 → 밝음 순서로 바꾼다. 영상 왼쪽 아래의 **재생** 버튼은 재생 중 **중지**로 바뀐다. 옆 화살표로 다음 샘플을 열 수 있다. Windows의 투명 효과를 끄거나 고대비를 켜면 자막과 버튼 배경을 불투명하게 그린다. 아래 상태 줄에서 재생 상태와 자막 파일을 확인한다. MP4·TS는 H.264/AAC 960×540, AVI는 MJPEG/PCM 640×360이다. [화면 구성](../examples/video/scene.cpp) · [재생 상태와 입력 처리](../examples/video/main.cpp)

데모는 시작할 때 Windows 표시 언어 목록에서 한국어 또는 영어를 골라 버튼, 접근성 이름, 재생 상태와 오류를 표시한다. 일치하는 언어가 없으면 한국어를 쓴다. SRT 자막은 파일에 담긴 원문으로 표시한다.

탐색기에서 MP4·AVI·TS 파일을 데모 창에 놓으면 자동으로 재생한다. 재생 중에 다른 영상을 놓으면 새 영상으로 전환한다. 여러 파일을 함께 놓으면 지원하는 확장자의 첫 파일을 연다. 예를 들어 같은 폴더에 `여행.MP4`와 UTF-8 자막 `여행.srt`가 있으면 영상만 놓아도 자막이 표시된다. 이름이 다른 자막은 실행 인자 `--srt=`로 지정할 수 있다.

### 두 재생기의 계약

`video_frame_player`는 영상을 luil 캔버스에 그리는 앱의 것이고, [`media_player`](selected-nodes.md#windows-미디어-연결)는 소리만 내거나 창의 네이티브 표면에 영상을 띄우는 앱의 것이다. 네이티브 표면은 창의 UI thread에 묶이고 tree에 싣는 불변 장은 논리 스레드가 만들므로, 두 재생기는 thread·생성·오류 방식이 다르다.

| | `media_player` | `video_frame_player` |
| --- | --- | --- |
| Windows의 thread | COM을 초기화한 창의 UI thread(STA) | MTA 논리 스레드. `open`이 COM을 초기화하며 STA thread에서 열면 `failed`다 |
| macOS의 thread | 메인 thread | 연 thread 하나 |
| 생성 | `create`. 실패하면 null과 `error` | 생성자. OS 자원은 `open`이 만든다 |
| 원본 | UTF-8의 파일 경로·URL | 로컬 파일의 `std::filesystem::path` |
| 조작의 실패 | `false`와 `error` | `state()`의 `failed`와 `error()` |
| 비동기 실패 | `deliver`의 `failed` 사건. `snapshot()`도 `failed`인 동안 같은 `error`·`native_error`를 담는다. 여는 데 실패한 뒤의 조작은 앞 원본을 되살리지 않고 상태는 `failed`로 끝나며, 그때 어떤 사건이 오는지는 플랫폼의 재생기에 달려 있어 정해 두지 않는다 | `update`가 알아내 `failed`로 둔다 |
| 되감기 | `rewind` | `stop` |
| 닫기 | `stop`이나 소멸. 다시 열지 못한다 | `close`나 소멸. `close`한 재생기는 다시 연다 |

`video_frame_player`를 `logic_driver`의 멤버로 두면 driver의 소멸은 논리 스레드에서 일어나지 않는다. 닫는 메시지를 처리할 때 `close()`한다. Windows의 `open`이 한 COM 초기화는 연 스레드에서 되돌려야 하기 때문이다. 닫은 재생기는 쥔 것이 없어 어느 스레드에서 없애도 된다.

오류 글은 둘 다 라이브러리 문구 표(`video_error_*`)의 것이다. OS가 낸 실패의 글에는 그 코드가 들고, 잘못된 인자나 멈춘 재생기처럼 부르기 전에 거절한 글에는 코드가 없다. 문구에는 재생 프레임워크의 이름을 넣지 않아 플랫폼들이 같은 열쇠를 쓴다.

두 재생기 모두 조작과 닫기를 부른 스레드가 계약과 맞는지 Debug 빌드가 assert한다.

### 실행 방법

저장소의 Windows 예제 빌드 의존성이 준비된 상태에서 다음 명령으로 실행한다. 다른 파일은 `--video=`로 지정하고, SRT는 기본으로 영상과 같은 경로·이름에서 읽는다. 별도 자막은 `--srt=`로 지정한다. `--renderer=auto|direct3d|cpu`로 렌더러를 고른다.

```powershell
cmake --preset vs2026-examples-release
cmake --build --preset vs2026-examples-release --target luil_video
$player = '.\build\vs2026-examples-release\examples\Release\luil_video.exe'
& $player
& $player '--video=examples/video/assets/motion.avi'
& $player '--video=examples/video/assets/motion.ts' '--srt=examples/video/assets/motion.srt'
```

`--frame-log=새파일.csv`는 이미지로 복사된 프레임마다 Media Engine의 PTS(100ns)와 복사 완료 시각(QPC)을 기록한다. 첫 줄에 QPC 주파수를 쓰고 정상 종료할 때 엔진의 누락·렌더링 카운터를 덧붙인다. 이미 있는 파일을 주면 생성 오류를 표시한다.

## Windows의 프레임 경로

- **프레임 전달.** Media Engine에 D3D11 장치 관리자를 연결한다. `OnVideoStreamTick`이 새 프레임을 알리면 `TransferVideoFrame`으로 BGRA 텍스처에 받고, CPU가 읽을 수 있는 표면을 거쳐 불변 luil 이미지로 옮긴다. WIC 비트맵 출력은 MJPEG AVI에서 `MF_E_TRANSFORM_TYPE_NOT_SET`으로 실패해 쓰지 않는다. CPU·Direct3D 렌더러가 같은 이미지를 그린다. [재생기 구현](../src/win32/video_frame_player.cpp)
- **게시.** 데모는 영상·자막·상태가 모두 같으면 frame을 다시 게시하지 않는다. 같은 그림을 다시 제출하면 표시 대기열이 차서 영상이 소리보다 늦는다.
- **새 프레임 우선 표시.** 재생 중인 주 창의 frame은 `prefer_latest_presentation`을 지정한다. Direct3D는 이 frame에 동기 간격 0과 `DXGI_PRESENT_DO_NOT_WAIT`를 써서 오래된 그림을 건너뛰고, GPU 백 버퍼가 사용 중이면 그리기를 건너뛴다. 대기열이 차도 이미 제출한 GPU 작업의 fence는 기록한다. 일반 UI의 동기 간격은 1이다.
- **소리.** 파일을 열기 전에 Windows 내장 리샘플러를 필수 오디오 효과로 연결한다. 이것이 없으면 AC-3 5.1 음성이 재생 중에도 무음으로 나온다. 선택 효과로 연결해도 무음이다.
- **지원 형식.** 열 수 있는 파일은 Windows에 설치된 디코더가 정한다. MPEG-2 영상 디코더는 선택 구성이고, Windows 11 24H2부터 AC-3는 기본 포함 대상이 아니다. [Windows 코덱·컨테이너 지원표](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/supported-codecs)

데모의 `--smoke-test`는 창을 세워 한 frame을 그리고 끝난다. 영상은 열지 않는다. ctest의 `luil_smoke_video`가 이것을 보며, 데모 실행 파일이 Media Foundation DLL을 직접 부르므로 그것이 없는 Windows에서는 시험을 끈다.

## Windows의 재생 사건

`media_player`는 MFPlay다. `open`은 새 원본을 청하기 전에 앞 원본을 뗀다. 떼지 않으면 새 원본을 열지 못했을 때 앞 원본이 계속 재생되고, 멈추기만 하면 뒤의 `play`가 앞 원본을 다시 튼다. MFPlay는 사건을 자기 thread의 큐로 나르므로 새 원본을 연 뒤에도 앞 원본의 사건이 늦게 온다. 사건의 매체 항목으로 지금 `open`의 것인지 가려 앞 원본의 것은 버리고, 항목 없는 재생·끝 사건은 여는 중이면 앞 원본의 것으로 본다. 매체 항목을 싣지 않는 오류 사건은 가릴 수 없어 지금 원본의 것으로 본다. 버리면 앱이 실패를 모르기 때문이다. 그래서 `open` 직후에 앞 원본의 오류가 새 원본의 실패로 나갈 수 있다 ([`media_player_events.h`](../src/win32/media_player_events.h)).

## macOS

같은 공개 헤더(`luil::win32` 이름 공간의 `media_player`·`video_frame_player`)를 macOS에서 AVFoundation으로 세운다. 장 재생기 `video_frame_player`는 iOS에서도 macOS와 같은 몸으로 짓고, 표면 재생기 `media_player`는 iOS와 Android에 없다. 앱 코드와 예제의 화면·driver는 플랫폼마다 같다. 몸은 [`media_player_macos.mm`](../src/macos/media_player_macos.mm)·[`video_frame_player_macos.mm`](../src/macos/video_frame_player_macos.mm)이고, 상태 짝·시각 변환·장 크기·URL 판별은 AppKit을 모르는 [`media_rules`](../src/macos/media_rules.h)다.

| 경계 | Windows | macOS |
| --- | --- | --- |
| 장 재생기 | Media Engine + D3D11 readback | AVPlayer + AVPlayerItemVideoOutput(BGRA). 소리·시계는 AVPlayer가 낸다 |
| 장 재생기의 thread | 만든 MTA 논리 thread | 만든 thread 하나(앱의 논리 thread). KVO를 쓰지 않고 `update`가 읽는다 |
| `ready` | `HAVE_CURRENT_DATA` | `readyToPlay` 뒤 처음 장을 0으로 한 번 탐색해 받는다. 영상 track이 없거나 500 ms 안에 장이 없으면 장 없이 `ready`다 |
| 장 시각 | `OnVideoStreamTick` | 출력이 답한 표시 시각(`CMTime`)을 100 ns로 옮긴다 |
| `statistics` | 버린 장·그린 장 | 접근 기록의 버린 장(로컬 파일은 대개 빈 값). 그린 장은 늘 빈 값 |
| `parent_window` | HWND | `NSWindow*` (`on_native_window_created`의 값) |
| 네이티브 표면 | `WS_CHILD` 창, `HWND_TOP` | 내용 view 맨 위의 AVPlayerLayer view. 눌림을 받지 않아 아래 Skia view의 overlay가 받는다 |
| `set_video_bounds` | 물리 픽셀 | 물리 픽셀 ÷ `backingScaleFactor`의 점, 왼쪽 위 원점. 뒤에 선 형제(웹뷰)보다 다시 위로 선다 |
| `deliver` | MF worker | 재생기의 직렬 dispatch queue |
| `repaint` | `UpdateVideo` | 할 일 없음 (layer가 스스로 그린다) |

`media_player`의 사건은 MFPlay와 같은 차례다. 항목의 `status`가 readyToPlay → `ready`, `timeControlStatus`가 실제로 playing → `playing`, `pause` → `paused`, `rewind` → `stopped`, 끝 알림 → `ended`, 항목·재생 실패 → `failed`(`native_error`는 `NSError`의 code)다. 탐색·볼륨은 사건을 내지 않는다. 늦게 온 KVO는 지금 값으로 다시 보고, 이전 원본의 알림은 원본 번호로 버린다. `ended`에서 `play`하면 처음부터 다시 간다. `open`은 두 글자 이상의 scheme이 붙은 원본을 URL로, 나머지를 파일 경로로 연다.

host는 Windows와 같은 세 훅을 메인 thread에서 부른다 (`on_native_window_created`·`on_native_frame`·`on_native_window_destroying`). 앱은 [선택 노드의 연결 예](selected-nodes.md#windows-미디어-연결)를 그대로 쓴다.

전용 데모는 앱 번들 `luil_video.app`이다. 견본은 `Contents/Resources/video`에 있고, `--frame-log`(QPC 기록)는 받지 않는다. 견본의 MP4(H.264/AAC)·AVI(MJPEG/PCM)는 장과 소리를 낸다. MPEG-TS는 열리고 시계가 가지만 AVPlayerItemVideoOutput이 장을 주지 않아 데모가 포스터를 보인다.

검증은 `luil_macos_platform_tests`의 [`macos_media_tests.mm`](../tests/macos_media_tests.mm)다. AVAssetWriter로 그 자리에서 만든 단색 H.264 영상(24 fps)으로 장 시각의 증가·정지 뒤 첫 장·1,920픽셀 상한, 사건 차례·두 번 열기·실패의 `native_error`, 표면의 자리·가림·제거를 본다. 예제 견본은 숨은 test `[.samples]`가 연다. 데모는 `luil_macos_video_smoke`가 첫 frame을 그린다.
