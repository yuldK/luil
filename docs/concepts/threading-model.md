# 스레드 모델

luil은 [`app_host`](../../include/luil/app/app_host.h)를 통해 UI, input, logic 세 실행 맥락을 분리한다.

| 스레드 | 소유 |
| --- | --- |
| UI | HWND, renderer, 표면, WebView2, clipboard, TSF COM 호출 |
| input | raw 이벤트, `interaction_controller`, `interaction_snapshot` |
| logic | 앱 상태, `logic_driver`, `ui_frame` 게시 |

UI와 input은 불변 tree를 읽고, logic은 새 frame/tree를 만든다. 앱 상태는 logic에서만 변경하며 액션은 메시지로 전달한다. `channel`은 사건, `latest_slot`은 최신 상태를 운반한다.

## 게시 순서

`logic_driver::make_frame()`이 불변 frame을 반환하면 host는 주 tree, popup·보조 창 tree 목록, frame 순서로 각각의 slot에 게시한다. UI wake callback은 frame slot에 붙어 있으므로 tree 게시가 wake보다 앞선다. 각각 별도 slot이므로 모든 조회가 하나의 원자적인 frame transaction인 것은 아니다. UI는 자신이 본 slot version을 기억한다. input pump가 새 tree를 받기 전에는 이전 tree로 이벤트를 처리하므로 tree와 interaction이 서로 다른 frame일 수 있지만 어느 쪽도 수정되지 않는다.

input은 interaction snapshot을 값으로 게시하고 UI는 자신의 표면 id에 맞게 필터링한다. UI가 앱 메시지를 보내거나 input이 액션을 만들 때 앱 상태를 직접 참조하지 않는다.

## 종료

`app_host::shutdown()`은 UI thread에서 호출하며 취소 알림, 종료 app message, logic의 `shutdown_completed()` 확인, worker 중지, logic join, input join 순서로 진행한다. 종료 메시지는 inbox가 닫히기 전에 전달한다. `shutdown_completed()`는 앱이 종료 신호를 처리하고 종료 저장을 제출했는지 답한다. host는 그 확인 뒤 worker를 중지하고 inbox를 닫아 남은 메시지를 배출한다. 실제 저장 완료를 언제 보장할지는 앱의 종료 처리와 worker 중지 계약으로 정한다. 취소와 종료 처리가 응답하지 않으면 무기한 join하지 않고 fail-fast한다. `stop_workers()`는 logic 종료 처리 뒤, logic join 전에 UI 스레드에서 호출한다. `cancel()`·`make_close_message()`·`shutdown_completed()`도 UI 호출을 고려해 스레드 안전하게 구현해야 한다.

**앱의 훅이 받은 `app_host&`는 그 훅이 돌아올 때까지 유효하다.** 훅이 모달 대화상자를 돌리는 사이에 창이 닫히거나 세션이 끝날 수 있다. 플랫폼 host는 이때 `shutdown()`만 부르고 객체는 자기가 사라질 때까지 둔다. 멈춘 host에 게시한 것은 버려지므로 훅은 돌아온 뒤에 따로 확인하지 않아도 된다. 훅 하나가 도는 사이에 host가 멈추면 밀려 있던 앱 UI 명령과 파일 드롭은 더 부르지 않는다.

Win32에서 세션 종료(`WM_ENDSESSION`)는 host만 멈추고 창과 웹뷰를 남긴다. 다른 프로세스를 부르는 도중에도 끼어드는 보낸 메시지라, 웹뷰 목록을 순회하는 가운데 철거하면 목록이 깨진다. 웹뷰는 `WM_DESTROY`가 거둔다. 그 사이에 온 웹뷰 사건은 배출구가 host가 도는지 보고 버린다.

시간에 따른 logic 상태는 `next_tick()`이 다음 시각을 반환하고 `tick(now)`이 상태를 갱신한 뒤 새 frame을 게시한다. worker가 필요하면 앱이 소유하되 종료 시 `stop_workers()`에서 중지한다.

## 창 없는 사용

`app_host`의 wake callback은 비어 있을 수 있다. 따라서 logic/input/channel/slot 조립과 종료·메시지 처리는 HWND 없이도 테스트할 수 있으며, Win32 callback은 host를 사용하는 애플리케이션이 주입한다.

## 실행 중 실패

앱 오류는 메시지나 frame의 상태 값으로 전달한다. 그 길로 나르지 못한 실패는 라이브러리가 [`app_delegate::on_runtime_failure`](../../include/luil/app/app_delegate.h) 하나로 앱에 알린다.

| 종류 | 언제 | 함께 싣는 것 | `fatal` |
| --- | --- | --- | --- |
| `worker_stopped` | driver나 input 처리의 예외가 thread 진입 경계까지 나왔다 | `app_host::fault_message()` | 참 |
| `render_failed` | 표면을 그리지 못했거나 새 크기로 맞추지 못했다. 실행 중에 연 표면의 렌더러를 세우지 못한 것도 포함한다 (`automatic`은 CPU로 물러선 뒤에도 실패했을 때) | 표면 id | 주 창만 참 |
| `capture_failed` | `capture_request`·`record_request`를 하지 못했다. 녹화는 저장됐지만 frame을 흘린 때도 포함한다 | 요청 경로와 표면 id | 거짓 |

**worker가 멈추면 host가 UI thread를 깨운다.** 예외를 삼킨 thread는 어느 thread가 무엇으로 멈췄는지 `fault_message()`에 남기고, 정리를 마친 뒤 `wake_signals::snapshot`을 부른다. 멈춘 thread는 더 게시하지 않아 놓친 신호를 메울 다음 게시가 없으므로, 신호가 거짓을 돌려주면 짧은 상한(약 0.2초) 안에서 다시 보낸다. 내용을 지키는 자물쇠는 다른 자물쇠와 함께 잡지 않는다.

훅을 부르는 규칙은 다음과 같다. 모든 플랫폼 host가 같은 계약을 따른다.

- **UI thread에서, 이벤트 하나를 처리하는 차례에 부른다.** 실패는 그리기나 크기 변경 한가운데서 난다. 그 자리에서 훅을 부르면 앱이 띄운 대화상자의 루프가 같은 자리로 다시 들어온다. host는 난 자리에서 쌓기만 하고 다음 차례에 낸다.
- **실패 하나에 한 번이고 겹치지 않는다.** 훅이 도는 동안 난 실패는 훅이 돌아온 뒤에 낸다. 이어지는 render 실패는 다시 그려질 때까지 한 번만 알린다. 치명적인 render 실패 뒤에는 그 창을 더 그리지 않는다.
- **훅이 도는 동안 사용자의 닫기는 미뤘다가 훅 뒤에 다시 낸다.** 세션 종료처럼 미룰 수 없는 일은 thread를 멈춘다. `app_host` 객체는 다른 훅과 같이 살아 있다("종료").
- **훅의 답은 "앱이 받았는가"다.** 거짓이거나 훅이 던졌으면 라이브러리가 맡는다. 진단은 답과 관계없이 남긴다. `fatal`이면 아래 표의 길로 사용자에게 알리고 끝낸다. 받았으면 알리지 않고 끝낸다.
- **`fatal`이면 답과 관계없이 끝난다.** 창 닫기의 정리 길을 그대로 지나므로 마지막 배치 보고와 종료 저장이 일어난다. `ui_frame::close`는 거치지 않는다. 그 동작을 받을 logic이 없을 수 있다. 앱이 스스로 끝나지 않는 iOS는 창을 닫지 않고 마지막 화면을 남긴 채 더 그리지 않는다. 치명적인 실패를 알린 뒤에 난 실패는 앱에 알리지 않고 진단만 남긴다.
- 종료 중에 난 예외는 알리지 않고 진단만 남긴다. 앱은 이미 정리에 들어갔다.

네 host가 모두 이 훅을 부른다. 앱이 받지 않은 치명적인 실패를 알리는 길과 끝내는 모양은 플랫폼마다 다르다.

| 플랫폼 | 앱이 받지 않은 치명적인 실패 | 치명적인 실패 뒤 |
| --- | --- | --- |
| Windows | 메시지 상자 | 창을 닫고 `run_application_window`가 1을 돌려준다 |
| macOS | 알림 창(`NSAlert`) | 앱을 끝내고 `run_application`이 1을 돌려준다 |
| iOS | 대화상자(`UIAlertController`). 뒤에 있었으면 앞으로 올 때 보인다 | 끝나지 않는다. `run_application`은 돌아오지 않는다 |
| Android | 시스템 Toast | Activity를 끝내고 `run_application`이 1을 돌려준다 |

iOS host는 앱이 받지 않은 치명적인 실패 뒤에 사용자의 입력을 버린다. 그리기만 실패했으면 logic thread는 살아 있어, 멈춘 화면에 대고 누른 것이 보이지 않는 화면의 동작(저장·삭제)을 실행할 수 있다. 터치, 키, 글 입력, 보조 기술의 실행이 모두 그렇고 웹뷰의 페이지도 눌리지 않는다. 대화상자는 그 화면 밖에 서므로 눌린다. 시스템이 장면을 떼었다가 다시 붙이면 마지막 화면이 사라져 빈 화면이 되므로 대화상자를 다시 보인다. 앱이 받은 실패면 알림도 입력도 앱의 몫이라 host가 막지 않는다.

macOS host는 창 크기를 끌거나 메뉴·modal 창이 떠 있는 동안 통지를 미룬다. 파일 패널은 sheet라 떠 있어도 기다리지 않는다 (Windows와 다르다, [macOS 창 설계](../macos-window-design.md)).

Win32 host는 주 창을 막은 모달 대화상자가 떠 있거나, 사용자가 창을 끌고 있거나, 메뉴가 열려 있으면 그것이 끝날 때까지 통지를 미룬다. 그 루프 안에서 창을 닫으면 루프를 부른 쪽이 사라진 창으로 돌아온다. 시작 훅, 앱 UI 명령, 파일 드롭, 둘째 인스턴스의 인자를 처리하는 훅과 라이브러리가 띄운 파일 대화상자는 주 창을 막지 않아도 돌아올 때까지 미룬다. frame마다 부르는 `on_native_frame`은 미루지 않으므로 거기서 모달을 돌리지 않는다. 통지만 미루고 사용자나 앱의 닫기는 미루지 않는다. 앱은 자기 훅의 모달이 떠 있어도 끝낼 수 있어야 한다.

### 앱의 함수가 UI thread에서 던질 때

host가 UI thread에서 부르는 앱의 함수(delegate 훅, `interaction_policy`, frame·popup·창에 실은 factory, 웹뷰의 `on_event`)가 던진 예외는 `on_runtime_failure`로 오지 않는다. 네 host 모두 부르는 자리에서 거두어 진단 하나를 남기고, 같은 이벤트의 남은 일을 잇는다. 예외가 OS의 콜백 밖으로 나가면 앱이 끝나거나 그 이벤트의 남은 일이 사라지기 때문이다.

던진 자리는 앱이 답하지 않은 것과 같이 다룬다. 메시지 factory면 게시하지 않고, 편집이나 명령이면 그것만 버리고, 파일 대화상자의 결과면 그 차례를 닫는다. 예외는 셋이다.

- **시작 훅.** Windows·macOS·Android는 `on_native_window_created`와 `on_started`의 예외를 거두지 않는다. 이벤트 루프가 돌기 전이라 `run_application…`을 부른 쪽으로 나간다. iOS의 `on_started`는 UIKit의 콜백 안에서 불리므로 거두고 진단만 남긴다.
- **요소의 가상 함수.** 그리기, hit test, `text_input` 같은 `ui_element`의 가상 함수는 던지지 않아야 한다. Windows는 창 프로시저의 마지막 그물이 받지만 macOS·iOS·Android에는 그 그물이 없어 앱이 끝날 수 있다. 입력기가 초점 칸에 글을 묻는 자리처럼 몇몇은 거두지만 앱이 기대할 약속은 아니다.
- **input thread에서도 불리는 함수.** 끌기를 받을지 묻는 `accepts`와 `accepts_at`은 던지지 않아야 한다. UI thread에서 던지면 그 끌기만 거두지만 input thread에서 던지면 `worker_stopped`가 된다.

## 플랫폼 host

`app_host`·글꼴 registry·렌더러 실패 물러섬·터치 접촉 추적은 플랫폼을 모르는 `luil_core`에 있다. 플랫폼 host가 맡는 것은 다음이다.

- 진입점을 부른 thread가 UI thread다. host는 그 thread에서 이벤트 루프를 돌리고 `wake_signals`를 자기 루프에 맞게 구현한다 (Win32는 `PostMessageW`).
- OS 입력을 `raw_input_event`로 옮겨 `post_raw_input`에 넣는다. 터치·펜은 `pointer_sample`의 접촉 단계로 옮겨 공용 추적기에 넣는다.
- `take_ui_commands`·`take_app_ui_commands`·`take_clipboard_requests`가 꺼낸 명령을 UI thread에서 실행한다.
- 링크로 묶이는 두 함수를 하나씩 정의한다. 글꼴 자원을 주는 `platform_font_source()`와 회복할 수 없는 종료인 `platform_fail_fast()`다. 등록 순서가 없어 창 없는 test와 input thread도 같은 자원을 본다.
- 신호를 처리할 때마다 `app_host::faulted()`를 보고, 참이면 "실행 중 실패"의 규칙대로 한 번 알리고 끝낸다. 그리기와 화면 남기기의 실패도 같은 훅으로 보낸다.
- 표면마다 GPU·CPU 렌더러 생성 함수를 `renderer_factories`로 넘겨 `renderer_host`를 세운다.

`app_host`의 공개 면은 [헤더](../../include/luil/app/app_host.h)에서 두 구역으로 갈린다. 앱이 부르는 구역은 메시지와 UI 요청의 게시, 권한, 햅틱, 터치 몸짓 설정, 배경 작업 시간, 진단이다. 플랫폼 host만 부르는 구역은 조립 값과 생성·종료, 입력 넣기, 게시본 집기, 큐 꺼내기다. 앱의 delegate 훅도 같은 `app_host&`를 받으므로 컴파일러는 구역을 지키지 않는다. 형을 둘로 가르면 훅의 서명이 바뀌어 앱 코드가 깨지므로 한 클래스로 둔다.

Win32 host는 [`win32_window.h`](../../include/luil/win32/win32_window.h)의 `run_application_window()`이고, Android가 같은 자리에 서는 모양은 [Android 플랫폼 구조](../android-design.md)에 있다.
