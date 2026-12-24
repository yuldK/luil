# 초점 영역과 F6 순환

창의 큰 영역(탐색·목록·상세·상태 줄) 사이를 F6·Shift+F6으로 옮기는 규칙이다. 파일 탐색기·브라우저·편집기에서 흔한 Windows의 규약이다. tree가 영역을 표시하고 `interaction_controller`가 키를 해석한다.

관련 API는 [ui_element.h](../include/luil/ui/ui_element.h)의 `set_focus_region`, [ui_tree.h](../include/luil/ui/ui_tree.h)의 `next_focus_region`, [ui_interaction.h](../include/luil/ui/ui_interaction.h)의 `interaction_config::region_cycle_keys`다.

## 켜고 끄기

```cpp
luil::win32::window_config config {};
config.interaction.region_cycle_keys = true;

navigation->set_focus_region(true);
file_list->set_focus_region(true);
file_list->set_focus_entry(selected_row_id);
details->set_focus_region(true);
```

- 기본값은 거짓이다. 그때 F6은 지금처럼 앱 정책의 키 라우팅으로 흐른다. luil은 탈출 키·순환 키를 라이브러리가 예약하지 않는다는 규약을 지킨다 ([focus-group-design.md](focus-group-design.md)).
- 영역 표시만으로는 아무것도 바뀌지 않는다. 키를 켠 앱에서만 돈다.
- 앱은 창 runner의 설정에서 켠다. Windows는 `window_config::interaction`, Android는 `application_config::interaction`이고, runner가 그 값을 `app_host::config::interaction`으로 옮긴다 ([앱이 고르는 입력 설정](concepts/interaction.md#앱이-고르는-입력-설정)). macOS와 iOS의 runner는 아직 받지 않는다.
- Ctrl·Alt가 함께 눌린 F6은 돌지 않고 앱으로 흐른다. Ctrl+F6은 흔히 문서 창 순환이다.
- 돌 영역이 하나도 없으면 F6을 삼키지 않고 앱으로 흘린다 (Tab과 같은 규칙).
- Tab처럼 텍스트 박스보다 먼저 본다. 칸 안에서도 "다음 영역으로 나간다"는 뜻이다.

## 순서와 서는 자리

- 영역은 `focus_region()`이 참인 **보이는** element이고 순서는 tree 순서(pre-order)다. 화면 순서가 곧 도는 순서인 Tab과 같은 생각이다.
- 초점이 든 영역은 초점을 담은 **가장 안쪽** 영역이다. 앞으로면 다음, 뒤로면 앞 영역이고 끝에서 돈다. 영역 안에 영역이 있으면 pre-order에서 안쪽이 바깥 바로 뒤에 온다.
- 초점이 없거나 어느 영역에도 없으면 F6은 첫 영역, Shift+F6은 마지막 영역이다.
- 영역에 들어올 때 서는 자리는 영역의 `focus_entry`다. 비었거나 지금 초점을 받을 수 없으면 영역 안 첫 Tab 자리다. 묶음 진입(`focus_group`)과 같은 해석이라 영역 안의 묶음은 대표 하나로 접힌다.
- 가상 목록처럼 영역 자신이 Tab 자리면 그 자리부터 센다. 안쪽 영역의 자리는 그 영역에서만 센다. 따라서 바깥 영역의 첫 자식이 또 다른 영역이어도 Shift+F6으로 돌아올 때 같은 자리에 멈추지 않는다.
- 설 자리가 없는 영역(비었거나 전부 비활성)은 건너뛴다.
- 옮긴 초점은 키보드로 옮긴 것이라 초점 테를 그린다 (`focus_visible`).

## 가둠과 함께

가둠(`focus_trap`, modal dialog)이 서 있으면 **가둠 안의 영역만** 센다. 가둠 자신이 영역이어도 센다. 밖의 영역으로는 나가지 않고, 가둠 안에 영역이 없으면 F6은 앱으로 흐른다. Tab이 가둠 안만 도는 것과 같은 시작점이다 ([modal-dialog-design.md](modal-dialog-design.md)).

## 접근성

영역에 `pane`·`navigation` 같은 구조 역할을 주면 ([accessibility-design.md](accessibility-design.md)) 보조 기술이 읽는 순서와 F6 순서가 같다. 둘 다 tree 순서이기 때문이다. 영역 표시 자체는 접근 정보를 바꾸지 않는다.

## 시험

`tests/ui_interaction_tests.cpp`의 `[focus-region]`이 기본값의 흐름, 세 영역 순환과 반대 순환, `focus_entry`, 빈·숨은 영역 건너뛰기, 가둠 안 순환, Ctrl+F6, 중첩 영역을 확인한다.
