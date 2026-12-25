# 입력 pump

[`run_ui_input_pump`](../../include/luil/ui/ui_interaction.h)는 input 스레드에서 raw 입력을 소비하고, 현재 tree로 정규화한 뒤 액션을 목적지별로 보낸다.

```text
input_inbox.receive_wait(min(250ms, next_deadline - 지금))
    → tree_slot / surface_tree_slot.take_newer()
    → interaction_controller.process(event)
    → interaction_controller.advance(지금)
    → app_message       → logic inbox
    → ui_command        → UI callback
    → app_ui_command    → UI callback
    → clipboard request  → UI callback
    → capture / record   → UI callback
    → interaction_slot.publish() (변경 시)
```

250ms 대기는 이벤트가 없어도 새 tree를 받게 한다. 마지막 휠 뒤 새 tree가 게시되면 다음 대기에서 hover를 새 tree로 재판정한다.

이벤트 없이 시간이 흘러야 일어나는 판정도 있다. 지금은 터치 길게 누르기 하나다. controller는 시계를 조회하지 않으므로 다음 판정 시각(`next_deadline`)만 알린다. pump는 받기 대기를 그 시각까지로 줄이고, 깰 때마다(이벤트가 왔든 시간이 다 됐든) `advance(지금)`을 불러 그 판정을 실행한다. 그래서 손을 떼기 전에 메뉴가 열린다 ([터치 제스처와 펜 입력](../touch-pen-input-design.md)). test는 `advance`에 시각을 손으로 준다.

앱 메시지는 `reject_newest` 채널이 가득 찰 때 닫힌 채널만 조용히 포기하고, input pump 경로에서는 여유가 생길 때까지 짧게 재시도한다. `app_host::post_app_message`는 반환값을 관찰하지 않으므로 포화 시 게시가 거절될 수 있으며 `app_inbox_statistics()`로 확인한다. 종료 신호는 종료 예산 안에서 재시도한다.

raw 입력은 `drop_oldest` 정책이다. 포인터 이동의 중간 좌표는 버릴 수 있지만 누름·뗌·초점 상실이 포함될 수 있으므로 `envelope.sequence`가 건너뛴 것을 발견하면 `cancel_dropped_gestures()`로 진행 중인 press와 drag를 취소한다. 끝을 듣는 손잡이가 낸 액션(시트의 멈춤점)은 그대로 보낸다. 초점은 유지하고 다음 초점 이벤트가 갱신한다.

pump의 callback 자체는 input 스레드에서 호출된다. `app_host`는 이 callback에서 UI 명령·클립보드·화면 남기기 요청을 내부 큐에 넣고 UI를 깨우며, 실제 동작은 UI가 큐를 꺼내 실행한다. 캡처와 녹화는 `capture_command` 큐(`wake_signals::capture`, `take_capture_requests`)를 함께 쓴다. UIA 클릭도 정책 훅을 거친 뒤 이 길로 가므로 인자와 실행 순서를 보존한다. 액션의 실행 스레드는 타입으로 나뉜다. 앱 상태는 logic에서, 창 조작·파일 대화 상자·클립보드·캡처와 녹화는 UI에서 실행한다. pump는 Win32를 include하지 않고 callback만 호출한다. 클립보드가 다른 프로세스에 열려 있으면 유한한 재시도 후 실패하며, 텍스트가 없을 때는 `CF_HDROP`의 첫 파일 경로를 붙여넣을 수 있다.

UI로 가는 네 큐(창 명령, 앱 UI 명령, 클립보드, 화면 남기기)는 길이가 1024에 닿으면 새 요청을 거절한다. UI 스레드가 묶인 동안 거듭 넣어도 메모리가 끝없이 자라지 않게 하려는 것이다. 이미 선 요청은 버리지 않고, 넣는 쪽이 input 스레드든 `app_host::post_*`든 같은 규칙이다. 잃으면 되돌릴 수 없는 요청은 상한 밖이라 가득 찬 큐에도 낸 차례대로 선다.

| 요청 | 큐가 가득 찼을 때 |
| --- | --- |
| `application_exit`, 앱이 낸 `window_close` | 받는다. 다시 낼 쪽이 없다. 같은 명령이 이미 서 있으면 그것이 대신한다 |
| `clipboard_files_paste_request`, `clipboard_data_paste_request` | 받는다. 앱이 답을 기다리고, 거절의 답은 UI 스레드만 지을 수 있다 |
| `capture_request`, `record_request` | 받는다. 실패만 알리는 요청이라 소리 없이 거절하면 앱이 성공으로 안다 |
| 나머지 창 명령(입력이 낸 닫기 포함), `app_ui_command`, `clipboard_paste_request`, 복사 요청 셋 | 거절하고 센다 |

`post_*`는 큐가 받았는지를 돌려주고, element 액션의 거절은 `app_host::ui_request_queue_statistics()`의 `rejected`로만 드러난다. 넣다가 예외가 난 것도 `rejected`로 센다. 깨우는 신호를 잃은 요청은 큐에 남아 다음 신호에서 함께 나가며, 상한 때문에 거절할 때도 신호는 낸다.

`interaction_snapshot`은 값 타입이다. 이전에 게시한 snapshot과 다를 때만 slot에 게시하므로 같은 element 위에서의 단순한 포인터 이동은 UI를 깨우지 않는다.
