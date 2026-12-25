# 편집형 콤보

`combo_box_element`는 입력 칸과 후보 popup을 조립한다. root와 입력 칸은 같은 kind이며 owner는
각각 앱의 이름과 `:input` 접미사다. 정책의 `text_target_of`는 같은 편집 대상을 돌려준다.
후보 popup은 `suggestion_popup(anchor)`로 만들고 frame에 싣는다. 입력 초점은 popup 클릭에도 남는다.

popup 높이는 담은 줄(후보 행, 받는 중의 진행 표시)만큼이고 `popup_height`를 넘지 않는다. 고정 높이로 세우면 후보가
적을 때 빈 판이 아래 화면을 가린다. 다 받았는데 후보가 없으면 고를 수 없는 줄 하나가 그것을 알린다. 이 줄은
후보가 아니라 ↑↓·Page·Enter가 보지 않는다. 글은 `empty_label`이고 비면 기본 문구("결과 없음")다. 아무 말 없이 popup이
서지 않으면 찾지 못한 것인지 아직 찾지 않은 것인지 알 수 없다. 후보를 한 번도 받지 않은 상태(`items`가 없다)에서는
없다고 말할 수 없어 기본 문구를 세우지 않고, `empty_label`을 준 앱의 글만 세운다. 줄이 필요 없는 앱(자유 입력이 주이고
후보가 덤인 칸)은 `show_empty_row`를 끈다. 그러면 담을 것이 없어 popup의 높이가 0이고 창이 서지 않는다.

입력·IME 상태를 반영한 뒤 `displayed_text()`로 `begin_combo_query`를 부르고, 반환 token을
`suggestion_request(token)`에 넘긴다. 앱의 비동기 결과는 `accept_combo_suggestions`로 받는다.
다른 token과 이미 완료된 token은 버린다. `suggestion_request`는 상태의 token과 같으면 그 token의 `query`를 보낸다.
새 질의를 시작해도 앞 후보는 새 결과가 올 때까지 남아 강조·↑↓·Enter가 이어진다.
다 받은 후보는 표시 글이 그 `query`와 같으면 원천의 답으로 보고 다시 거르지 않는다. 받는 중이거나 글이
그 뒤 바뀌었으면 기본 필터로 표시 글이 라벨에 포함되는(대소문자 구분) 후보만 남긴다. `matches`를 주면 언제나 그것으로 거른다.
선택·확정·복원·열림·강조·스크롤은 다른 luil 요소처럼 앱 메시지다. 확정한 앱은 열림 상태도 닫는다.
`allow_custom=false`이면 후보 밖 확정을 `invalid`로 보내며 앱의 검증 메시지를 칸 아래에 표시한다.
받는 중에는 남은 앞 후보와 정확히 같은 글을 선택한다. 부분 일치도 열린 목록에서 사용자가 이번 질의의
↑↓·Page로 직접 강조한 경우에는 선택한다. 나머지는 `invalid` 없이 Enter를 삼킨다.
앱은 `move` 메시지에 발행 당시의 token과 후보 키를 담고 `record_combo_move(state, token, key)`가
참일 때만 강조를 옮긴다. 새 질의는 직전의 수동 이동을 잊는다. 자동 강조에는 이 함수를 쓰지 않는다.
이동을 적는 앱은 `combo_suggestion_state::records_moves`를 처음부터 참으로 둔다(`record_combo_move`도 켠다).
거짓이면 강조가 누구의 것인지 가릴 수 없어, 받는 중의 Enter도 열린 목록에서 강조된 후보를 확정한다.
검증 글은 콤보의 오류 라벨에 그린다. 보조 기술에서는 `validation_message`가 내부 입력의 오류 글에 우선하며
콤보와 편집 칸 양쪽에서 읽을 수 있다. 알림은 편집 칸에서 한 번 낸다.

↑↓·Page와 Enter는 열린 후보의 동작이고 Esc는 조합·열림·편집 복원의 순서다.
Home·End(Shift 포함)는 열려 있어도 글 칸의 caret을 옮긴다. 편집형 콤보의 관례다.
조합 중 키는 IME에 맡긴다. 새 token을 요청한 동안에는 스피너를 표시한다. 스피너의 접근 이름은 `loading_name`이고
비면 기본 문구("추천 항목을 불러오는 중")다. 화면에는 그리지 않는다 ([기본 문구](default-text-design.md)).

열린 콤보(`open`이 참이고 `set_open`이 있다)는 root에 `set_focus_leave_action`을 달아, 키보드 초점이 콤보의 가지를
떠나면 `set_open(false)`를 보낸다. Tab·Shift+Tab·보조 기술의 초점 이동은 플랫폼의 popup 닫힘(`pointer_press_outside`)에
오지 않는다. 이 훅이 없으면 후보 popup이 떠 있는 채 ↑↓·Enter가 새 칸으로 가고 행만 눌린다. 초점은 입력 칸(`:input`)에 서지만
훅은 root에 있어 칸에 선 초점이 떠나는 것을 받는다. 칸 안의 부품(펼침 단추)을 눌러도 초점은 칸에 남아 떠남이 아니다. 창의 비활성화(Alt+Tab)는 초점의 떠남이 아니라 이 훅은 서지 않는다. 그래도 후보는 닫힌다 — 활성 바뀜은 플랫폼 popup 닫힘(`activation_changed`)으로 오고 후보 popup의 `dismiss`는 계기를 가리지 않는다.
주 창의 다른 자리를 누르면 플랫폼 닫힘과 이 훅이 함께 와 `set_open(false)`가 두 번 올 수 있다. 목표 상태를 나르는
메시지라 거듭 와도 결과가 같다. 닫힌 콤보는 훅을 달지 않는다. 계약은 [keyboard-focus-design.md](keyboard-focus-design.md)의
"초점이 가지를 떠날 때"에 있다.

## 조상 전파 연동

조상 전파([key-propagation-design.md](key-propagation-design.md))를 쓴다. 생성자가
`set_key_handler`로 `on_key`를 연결하므로 입력 칸이 쓰지 않은 키가 콤보로 온다. `ancestor_keys_connected()`는
늘 참이다. 이 함수를 부르는 앱이 그대로 빌드되게 둔다. 데스크톱 demo의 변경 작업대가 작성자 칸으로 이 경로를 쓴다.
