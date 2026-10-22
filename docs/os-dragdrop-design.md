# OS 파일 drag & drop

Windows 파일 drop은 내부 drag와 같은 `drag_payload`와 element `drop_target` 모델로 들어온다. platform 계층은 OLE 협상과 좌표를 맡고, UI 모델은 payload를 받을 element와 drop이 만들 액션을 정한다.

element API는 [`include/luil/ui/ui_element.h`](../include/luil/ui/ui_element.h), Windows 연결은 [`src/win32/win32_drop.h`](../src/win32/win32_drop.h)와 [`src/win32/window_surface.cpp`](../src/win32/window_surface.cpp)에 있다.

## 앱 설정

`window_config::accept_file_drop`을 켜면 주 창과 보조 top-level 창이 OLE 파일 drop을 등록한다. Popup은 잠깐 뜨는 menu 성격의 표면이라 drop target을 등록하지 않는다.

element에는 `drop_target`을 설정한다.

```cpp
luil::drop_target target {};
target.accepts = [](const luil::drag_payload& payload) {
    return payload.files.empty() == false;
};
target.on_drop = [](const luil::drag_payload& payload,
                     const luil::ui_action_context& context) {
    return std::vector<luil::input_action> {
        luil::make_app_action(open_files { payload.files, context.x, context.y })
    };
};
element->set_drop_target(std::move(target));
```

OS payload는 `custom_visual == true`이고 셸이 준 경로를 `files`에 순서대로 싣는다. 내부 drag 정체성 필드는 비어 있다. `custom_visual`은 OS가 drag 이미지를 그린다는 뜻이라 library ghost는 겹쳐 그리지 않는다. 보통의 drop 대상 강조는 그대로 남는다.

경로는 UTF-8로 바꾸며 셸 순서를 보존한다. library는 경로를 canonicalize하거나 절대 경로로 바꾼다고 보장하지 않는다.

## 협상과 안전 제한

Win32 adapter는 `IDropTarget`을 구현하고 `CF_HDROP`만 받는다. source가 copy를 허용하고 경로가 하나 이상일 때만 `DROPEFFECT_COPY`를 답한다. Move나 link를 답하지 않는다. 경로만 읽은 뒤 move를 주장하면 source가 앱이 옮기지 않은 원본을 지울 수 있다.

받기로 한 끌기라도 포인터 자리를 `hit_opaque` 표면(modal scrim·dialog 내용·메뉴·토스트)이 가리고 그 위에 수락 element가 없으면 `DROPEFFECT_NONE`을 답한다. 그 자리에 놓아도 받는 이가 없으므로 커서도 "받지 않음"을 보인다. 끌기 자체는 계속 쥐고 있어 가린 것 밖으로 옮기면 다시 `DROPEFFECT_COPY`가 된다. `Drop`은 아무도 받지 않았을 때만 `DROPEFFECT_NONE`을 답한다.

경로 목록은 4,096개로 제한한다. 밖에서 온 data object가 무한한 메모리 작업을 정하지 못하게 그 뒤의 항목은 무시한다.

OLE의 `DragEnter`, `DragOver`, `DragLeave`, `Drop`은 UI STA에서 동기로 온다. 화면 좌표는 대상 표면의 물리 client 좌표로 한 번 바꾼다.

## hover와 drop 흐름

진입, 이동, 떠남은 raw input event로 게시한다. Input controller는 이를 사용해 현재 drag visual과 포인터 아래 수락 element를 interaction snapshot에 게시한다. 따라서 hover 강조는 내부 drag와 같은 경로를 쓴다.

최종 `Drop`은 OLE effect를 동기로 답해야 한다. UI thread가 현재 표면 tree의 `ui_tree::drop_hit_test(x, y, payload)`를 직접 묻는다. `DragEnter`·`DragOver`의 effect도 같은 탐색으로 정한다. 이 탐색은 다음 규칙을 따른다.

- 보이는 최상위 수락 element를 찾는다.
- drop target이 아닌 보통 element는 아래 대상을 막지 않는다.
- `hit_opaque` element는 막는다. 그 안의 수락 element는 찾지만, 그것이 가린 아래 대상은 찾지 않고 결과를 `blocked`로 알린다. 내부 drag의 대상 탐색(`find_drop_target`)도 같은 규칙이다.
- clip과 visibility를 따른다.
- 완전한 payload로 `accepts`를 부른다. 자리마다 받기를 가르는 대상(`drop_target::accepts_at`)은 그 좌표로도 묻고, 거절한 자리는 받지 않은 것이라 아래 대상으로 내려가 다시 찾는다.

대상을 찾으면 `on_drop`을 element id와 물리 client 좌표로 부른다. 문맥의 수식 키(`control`·`shift`·`alt`)는 OLE가 `Drop`에 실은 키 상태(`MK_CONTROL`·`MK_SHIFT`·`MK_ALT`)다 — 다른 프로그램에서 끌어오는 동안 키보드 입력은 그쪽에 있어서, 이 thread의 `GetKeyState`는 낡은 값이다. 결과 `input_action`은 보통의 action dispatch를 거치므로 app message, UI command, clipboard action의 thread 규칙이 유지된다.

`Drop` 뒤에는 hover와 drag 상태를 지우는 떠남 event도 게시한다.

## 창 전체 fallback

완료된 drop을 받는 element가 없으면 platform은 `window_delegate::on_file_dropped`을 경로 순서대로 한 번씩 부른다. `true`를 돌려주면 나머지 경로를 보지 않는다. Element 대상은 좌표가 있는 동작을 제공하고, 이 callback은 간단한 창 전체 파일 열기 경로를 유지한다.

element가 payload를 받았으면 fallback은 부르지 않는다. 불투명 표면이 가린 자리(`blocked`)에서도 부르지 않는다. modal이 떠 있는 동안 뒤의 창이 파일을 여는 일이 없다.

## 안에서 시작한 끌기와의 관계

안에서 시작한 끌기(탭·목록 행)는 OLE를 쓰지 않는다. 같은 `drag_payload`와 `drop_target`을 쓰지만 끄는 동안의 포인터를 입력 controller가 직접 따라가므로, 앱 밖(탐색기·다른 앱)에 놓을 수는 없고 앱의 창들 사이에서만 놓인다. 두 끌기의 갈림은 다음과 같다.

| | OS 파일 끌기 | 안에서 시작한 끌기 |
| --- | --- | --- |
| 포인터를 쥐는 쪽 | OLE (`DoDragDrop`은 밖의 source가 돈다) | 누른 창의 캡처 |
| 다른 창으로 넘어감 | 창마다 `DragEnter`·`DragLeave`가 온다 | 플랫폼이 화면에서 포인터 밑 창을 찾아 이벤트에 싣는다(`pointer_over`, [여러 top-level window](multi-window-design.md)) |
| 놓을 자리 탐색 | UI thread가 그 표면 tree에 동기로 묻는다 | input thread가 포인터가 놓인 표면 tree에서 찾는다 |
| 받는 대상이 없을 때 | 창 전체 fallback(`window_delegate::on_file_dropped`) | 끌기를 시작한 쪽의 `drag_source::on_unclaimed_drop` |
| 불투명 표면이 가린 자리 | fallback을 부르지 않는다 | `on_unclaimed_drop`을 부르지 않는다 |
| 창 밖의 그림 | 셸이 그린다 (`custom_visual`) | 플랫폼의 투명 창이 그린다 |

받는 대상이 없는 놓기를 알리는 규칙이 한 벌이다. 불투명 표면이 가린 자리는 빈 자리가 아니라 막힌 자리라, 파일 끌기의 fallback도 안에서 시작한 끌기의 알림도 그 자리에서는 서지 않는다 — modal이 떠 있는 동안 뒤의 창이 파일을 열지 않는 것과 탭이 떼어지지 않는 것이 같은 이유다.

받는 쪽이 자기 강조를 그리는 대상(`drop_target::custom_highlight` — 탭 막대의 틈 표시)은 기본 테두리를 그리지 않는다. 파일 끌기에도 같다.

## 수명과 실패

`com_sta_scope`가 COM STA와 OLE를 초기화한다. 대상 표면은 attach할 때 `IDropTarget` 하나를 등록하고 `HWND`가 사라지기 전에 revoke한다. OLE 초기화나 등록이 실패하면 그 표면의 파일 drop만 꺼지고 나머지 창은 계속 동작한다.

drag event에는 표면 id가 실린다. 보조 창은 자기 tree에서 대상을 강조하고 drop을 해석한다. 출발 표면이 사라지면 그 표면에 매인 gesture 상태를 정리한다. 안에서 시작한 끌기도 출발 표면이 사라지면 놓기 없이 취소된다 — 그 창이 쥔 캡처가 함께 풀려 뗌을 받을 수 없기 때문이다.

## 검증

[`tests/win32_drop_tests.cpp`](../tests/win32_drop_tests.cpp)는 경로 순서와 상한, 빈 payload, COM 전달, copy-only 협상, copy를 허락하지 않은 source의 거절, 가린 자리의 NONE 답, element 액션, fallback과 불투명 표면이 막은 fallback, 끌어 놓기를 통과시키는 카드 아래의 element와 fallback을 확인한다. 형식 이름과 표준 상수의 왕복, 가상 파일만 실은 source의 형식 목록(같은 형식 한 번), host로 가는 형식과 `Drop`의 객체, 링크만 허락한 source의 거절, 형식만 실린 끌기가 받는 element 위에서만 받히는 것과 그 `on_drop`이 원시 객체로 가상 파일 이름·`FileContents`(되감은 흐름)·URL을 꺼내는 것, 도우미의 상한과 없는 형식도 같은 파일이다. [`tests/raster_draw_tests.cpp`](../tests/raster_draw_tests.cpp)는 OS가 drag visual을 소유해도 대상 강조가 남는지 확인한다. 자리마다 받기를 가르는 대상이 거절한 자리에서 아래 대상이 답하는 것과, 안에서 시작한 끌기의 받는 대상 없는 놓기·취소·불투명 표면 규칙은 [`tests/ui_interaction_tests.cpp`](../tests/ui_interaction_tests.cpp)가 확인한다.
