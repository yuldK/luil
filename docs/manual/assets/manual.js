/* luil 설명서 — 공용 스크립트
 *
 * 모든 문서가 쓰는 것만 둔다: 앱 껍데기(내비게이션 레일·앱 바·검색 팔레트·목록 창), 컴포넌트 카탈로그와 상세 탭,
 * 코드 강조와 줄 단위 해설(코드 읽기), 탭, 용어 툴팁, 실습 창 틀, 앞뒤 문서.
 * 문서마다의 실습은 그 페이지의 스크립트가 아래 LU 도우미를 써서 만든다.
 */
(function () {
  "use strict";

  // 왼쪽 목차와 앞뒤 문서의 차례. 문서를 더하면 여기에 한 줄을 더한다.
  const DOCS = {
    title: "luil 설명서",
    repo: "https://github.com/yuldK/luil",
    commit: "13f3b0c83b4e246dc8caea3c0b94df83953bd5fa",
    commitShort: "13f3b0c",
    commitDate: "2026-12-01",
    sections: [
      {
        id: "start",
        name: "시작하기",
        rail: "home",
        pages: [
          { id: "home", file: "index.html", title: "설명서 홈" },
          { id: "overview", file: "overview.html", title: "luil 개요" },
          { id: "start", file: "start.html", title: "설치와 첫 앱" },
        ],
      },
      {
        id: "concepts",
        name: "핵심 개념",
        rail: "concepts",
        pages: [
          { id: "threads", file: "threads.html", title: "스레드 모델" },
          { id: "messaging", file: "messaging.html", title: "스레드 경계 메시징" },
          { id: "ui-tree", file: "ui-tree.html", title: "불변 UI tree" },
          { id: "layout", file: "layout.html", title: "레이아웃" },
          { id: "input", file: "input.html", title: "입력과 포커스" },
          { id: "rendering", file: "rendering.html", title: "그리기와 렌더러" },
          { id: "text", file: "text.html", title: "텍스트 처리" },
          { id: "motion", file: "motion.html", title: "애니메이션" },
          { id: "undo", file: "undo.html", title: "앱 수준 실행 취소" },
          { id: "platforms", file: "platforms.html", title: "플랫폼과 host" },
          { id: "testing", file: "testing.html", title: "테스트와 빌드" },
        ],
      },
      {
        // 컴포넌트 상세. 카탈로그(components.html)의 카드에서 들어온다. 앞뒤 문서에는 넣지 않는다.
        id: "c",
        name: "컴포넌트",
        rail: "components",
        pages: [
          // catalog:pages — tools/gen_catalog.py가 catalog.json과 c-*.html에서 채운다. 손으로 고치지 않는다.
          { id: "c-stack", file: "c-stack.html", title: "스택" },
          { id: "c-wrap", file: "c-wrap.html", title: "랩" },
          { id: "c-grid", file: "c-grid.html", title: "그리드" },
          { id: "c-layer", file: "c-layer.html", title: "레이어" },
          { id: "c-panel", file: "c-panel.html", title: "패널" },
          { id: "c-expander", file: "c-expander.html", title: "익스팬더" },
          { id: "c-splitter", file: "c-splitter.html", title: "스플리터" },
          { id: "c-sidebar", file: "c-sidebar.html", title: "사이드바" },
          { id: "c-dock", file: "c-dock.html", title: "도킹 레이아웃" },
          { id: "c-scroll-view", file: "c-scroll-view.html", title: "스크롤 뷰" },
          { id: "c-scrollbar", file: "c-scrollbar.html", title: "스크롤바" },
          { id: "c-zoom-view", file: "c-zoom-view.html", title: "줌 뷰" },
          { id: "c-horizontal-scroll", file: "c-horizontal-scroll.html", title: "가로 스크롤 뷰" },
          { id: "c-button", file: "c-button.html", title: "버튼" },
          { id: "c-split-button", file: "c-split-button.html", title: "스플릿 버튼" },
          { id: "c-toggle-button", file: "c-toggle-button.html", title: "토글 버튼" },
          { id: "c-command-palette", file: "c-command-palette.html", title: "명령 팔레트" },
          { id: "c-shortcut", file: "c-shortcut.html", title: "단축키" },
          { id: "c-checkbox", file: "c-checkbox.html", title: "체크박스" },
          { id: "c-radio-button", file: "c-radio-button.html", title: "라디오 버튼" },
          { id: "c-radio-group", file: "c-radio-group.html", title: "라디오 그룹" },
          { id: "c-segmented-control", file: "c-segmented-control.html", title: "세그먼트 컨트롤" },
          { id: "c-toggle-switch", file: "c-toggle-switch.html", title: "토글 스위치" },
          { id: "c-chip", file: "c-chip.html", title: "칩" },
          { id: "c-slider", file: "c-slider.html", title: "슬라이더" },
          { id: "c-rating", file: "c-rating.html", title: "별점" },
          { id: "c-progress-bar", file: "c-progress-bar.html", title: "프로그레스 바" },
          { id: "c-spinner", file: "c-spinner.html", title: "스피너" },
          { id: "c-number-input", file: "c-number-input.html", title: "숫자 입력" },
          { id: "c-calendar", file: "c-calendar.html", title: "캘린더" },
          { id: "c-date-picker", file: "c-date-picker.html", title: "데이트 피커" },
          { id: "c-time-picker", file: "c-time-picker.html", title: "타임 피커" },
          { id: "c-color-picker", file: "c-color-picker.html", title: "컬러 피커" },
          { id: "c-label", file: "c-label.html", title: "레이블" },
          { id: "c-markdown", file: "c-markdown.html", title: "마크다운" },
          { id: "c-icon", file: "c-icon.html", title: "아이콘" },
          { id: "c-badge", file: "c-badge.html", title: "배지" },
          { id: "c-font", file: "c-font.html", title: "폰트" },
          { id: "c-text-input", file: "c-text-input.html", title: "한 줄 입력" },
          { id: "c-password-input", file: "c-password-input.html", title: "비밀번호 입력" },
          { id: "c-text-area", file: "c-text-area.html", title: "여러 줄 입력" },
          { id: "c-code-editor", file: "c-code-editor.html", title: "코드 에디터" },
          { id: "c-rich-text-editor", file: "c-rich-text-editor.html", title: "리치 텍스트 에디터" },
          { id: "c-list", file: "c-list.html", title: "리스트" },
          { id: "c-virtual-list", file: "c-virtual-list.html", title: "가상 리스트" },
          { id: "c-tree-view", file: "c-tree-view.html", title: "트리 뷰" },
          { id: "c-grouped-list", file: "c-grouped-list.html", title: "그룹 리스트" },
          { id: "c-table", file: "c-table.html", title: "테이블" },
          { id: "c-tree-table", file: "c-tree-table.html", title: "트리 테이블" },
          { id: "c-tab", file: "c-tab.html", title: "탭" },
          { id: "c-menu", file: "c-menu.html", title: "메뉴" },
          { id: "c-context-menu", file: "c-context-menu.html", title: "컨텍스트 메뉴" },
          { id: "c-menu-bar", file: "c-menu-bar.html", title: "메뉴 바" },
          { id: "c-breadcrumb", file: "c-breadcrumb.html", title: "브레드크럼" },
          { id: "c-pager", file: "c-pager.html", title: "페이저" },
          { id: "c-page-transition", file: "c-page-transition.html", title: "페이지 전환" },
          { id: "c-dropdown", file: "c-dropdown.html", title: "드롭다운" },
          { id: "c-combo-box", file: "c-combo-box.html", title: "콤보 박스" },
          { id: "c-popup", file: "c-popup.html", title: "팝업" },
          { id: "c-tooltip", file: "c-tooltip.html", title: "툴팁" },
          { id: "c-teaching-tip", file: "c-teaching-tip.html", title: "티칭 팁" },
          { id: "c-dialog", file: "c-dialog.html", title: "다이얼로그" },
          { id: "c-message-box", file: "c-message-box.html", title: "메시지 박스" },
          { id: "c-sheet", file: "c-sheet.html", title: "시트" },
          { id: "c-file-dialog", file: "c-file-dialog.html", title: "파일 다이얼로그" },
          { id: "c-toast", file: "c-toast.html", title: "토스트" },
          { id: "c-info-bar", file: "c-info-bar.html", title: "인포 바" },
          { id: "c-system-notification", file: "c-system-notification.html", title: "시스템 알림" },
          { id: "c-image", file: "c-image.html", title: "이미지" },
          { id: "c-video", file: "c-video.html", title: "비디오" },
          { id: "c-webview", file: "c-webview.html", title: "웹뷰" },
          { id: "c-ink-canvas", file: "c-ink-canvas.html", title: "잉크 캔버스" },
          { id: "c-title-bar", file: "c-title-bar.html", title: "타이틀 바" },
          { id: "c-app-bar", file: "c-app-bar.html", title: "앱 바" },
          { id: "c-window", file: "c-window.html", title: "창" },
          { id: "c-tray-icon", file: "c-tray-icon.html", title: "트레이 아이콘" },
          { id: "c-taskbar", file: "c-taskbar.html", title: "작업 표시줄" },
          { id: "c-global-hotkey", file: "c-global-hotkey.html", title: "전역 단축키" },
          { id: "c-drag-and-drop", file: "c-drag-and-drop.html", title: "드래그 앤 드롭" },
          { id: "c-theme", file: "c-theme.html", title: "테마" },
          { id: "c-palette-scope", file: "c-palette-scope.html", title: "팔레트 범위" },
          { id: "c-theme-picker", file: "c-theme-picker.html", title: "테마 피커" },
          { id: "c-accent-picker", file: "c-accent-picker.html", title: "강조색 피커" },
          // /catalog:pages
        ],
      },
      {
        // 가이드(조리법). 가이드 목록(guides.html)에서 들어온다. 앞뒤 문서에는 넣지 않는다.
        id: "g",
        name: "가이드",
        rail: "guides",
        pages: [
          // guides:pages — tools/gen_catalog.py가 guides.json과 g-*.html에서 채운다. 손으로 고치지 않는다.
          { id: "g-containers-skeleton", file: "g-containers-skeleton.html", title: "스택 안의 스택으로 화면 뼈대 만들기" },
          { id: "g-containers-toolbar", file: "g-containers-toolbar.html", title: "제목은 왼쪽, 버튼은 오른쪽인 툴바 만들기" },
          { id: "g-containers-wrap", file: "g-containers-wrap.html", title: "같은 크기 타일을 wrap으로 줄바꿈하기" },
          { id: "g-containers-strip", file: "g-containers-strip.html", title: "가로로 흐르는 띠(strip) 만들기" },
          { id: "g-containers-strip-toolbar", file: "g-containers-strip-toolbar.html", title: "넘침 버튼이 붙은 도구 띠 만들기" },
          { id: "g-containers-form", file: "g-containers-form.html", title: "라벨 열은 맞춤, 입력 열은 유연인 폼 만들기" },
          { id: "g-containers-cards", file: "g-containers-cards.html", title: "열 수를 앱이 고르는 카드 격자 만들기" },
          { id: "g-containers-layer", file: "g-containers-layer.html", title: "본문 위에 판과 오버레이 겹치기" },
          { id: "g-containers-panel", file: "g-containers-panel.html", title: "카드 바탕(panel) 만들기" },
          { id: "g-containers-group", file: "g-containers-group.html", title: "접이식 섹션(group) 만들기" },
          { id: "g-containers-root", file: "g-containers-root.html", title: "최상위 root 조립하기" },
          { id: "g-containers-side-panel", file: "g-containers-side-panel.html", title: "접는 사이드바 만들기" },
          { id: "g-containers-split", file: "g-containers-split.html", title: "위아래로 나눈 두 판 만들기" },
          { id: "g-containers-split-row", file: "g-containers-split-row.html", title: "좌우로 나눈 두 판 만들기" },
          { id: "g-containers-width", file: "g-containers-width.html", title: "창 폭 등급으로 한 판·두 판 고르기" },
          { id: "g-containers-width-custom", file: "g-containers-width-custom.html", title: "창 폭 등급 경계 바꾸기" },
          { id: "g-containers-dock-layout", file: "g-containers-dock-layout.html", title: "도킹 레이아웃 만들기" },
          { id: "g-containers-dock-helpers", file: "g-containers-dock-helpers.html", title: "패널 닫기, 떠 있는 패널 앞으로·옮기기" },
          { id: "g-containers-pager", file: "g-containers-pager.html", title: "넘기는 페이지 만들기" },
          { id: "g-scrolling-area", file: "g-scrolling-area.html", title: "흘리는 영역 만들기" },
          { id: "g-scrolling-policy", file: "g-scrolling-policy.html", title: "정책에 휠과 포커스 되살리기 잇기" },
          { id: "g-scrolling-edges", file: "g-scrolling-edges.html", title: "가장자리 그림자와 구분선 넣기" },
          { id: "g-scrolling-follow", file: "g-scrolling-follow.html", title: "끝을 따라가는 로그 창 만들기" },
          { id: "g-scrolling-view", file: "g-scrolling-view.html", title: "원시 창으로 흘리기" },
          { id: "g-scrolling-pair", file: "g-scrolling-pair.html", title: "스크롤바를 왼쪽에 둔 창 만들기" },
          { id: "g-scrolling-measured", file: "g-scrolling-measured.html", title: "레이아웃에서 재는 높이를 스크롤 뷰에 알리기" },
          { id: "g-scrolling-zoom", file: "g-scrolling-zoom.html", title: "줌 뷰로 도면 확대 보기 만들기" },
          { id: "g-scrolling-zoom-buttons", file: "g-scrolling-zoom-buttons.html", title: "줌 뷰에 확대 버튼과 축 맞춤 버튼 달기" },
          { id: "g-scrolling-rotate", file: "g-scrolling-rotate.html", title: "줌 뷰에서 도면 돌리기" },
          { id: "g-scrolling-pages", file: "g-scrolling-pages.html", title: "줌 뷰로 쪽 보기 만들기" },
          { id: "g-scrolling-visible", file: "g-scrolling-visible.html", title: "줌 뷰에서 보이는 것만 짓기" },
          { id: "g-buttons-icon", file: "g-buttons-icon.html", title: "아이콘 버튼 만들기" },
          { id: "g-buttons-text", file: "g-buttons-text.html", title: "텍스트 버튼과 링크 만들기" },
          { id: "g-buttons-visuals", file: "g-buttons-visuals.html", title: "버튼 모양과 비활성 정하기" },
          { id: "g-buttons-default", file: "g-buttons-default.html", title: "기본 버튼 정하기" },
          { id: "g-buttons-toggle", file: "g-buttons-toggle.html", title: "아이콘 토글과 위험 버튼 만들기" },
          { id: "g-buttons-split", file: "g-buttons-split.html", title: "스플릿 버튼과 드롭다운 버튼 만들기" },
          { id: "g-buttons-commands", file: "g-buttons-commands.html", title: "명령표 하나로 단축키 맞추기" },
          { id: "g-buttons-scope", file: "g-buttons-scope.html", title: "단축키 범위 고르고 자동 반복 거르기" },
          { id: "g-buttons-tooltips", file: "g-buttons-tooltips.html", title: "명령표에서 툴팁과 메뉴 줄 짓기" },
          { id: "g-buttons-rebind", file: "g-buttons-rebind.html", title: "단축키를 사용자가 다시 정하게 하기" },
          { id: "g-buttons-palette", file: "g-buttons-palette.html", title: "명령 팔레트 만들기" },
          { id: "g-buttons-selected", file: "g-buttons-selected.html", title: "고른 값을 싣는 텍스트 버튼 줄 만들기" },
          { id: "g-buttons-caption", file: "g-buttons-caption.html", title: "다이얼로그 캡션 만들기" },
          { id: "g-choices-checks", file: "g-choices-checks.html", title: "체크박스·라디오·스위치 만들기" },
          { id: "g-choices-switch", file: "g-choices-switch.html", title: "즉시 적용 스위치 만들기" },
          { id: "g-choices-mixed", file: "g-choices-mixed.html", title: "일부 켜짐이 있는 모두 선택 체크 만들기" },
          { id: "g-choices-labelless", file: "g-choices-labelless.html", title: "라벨이 칸 밖에 있는 체크 만들기" },
          { id: "g-choices-toggle-button", file: "g-choices-toggle-button.html", title: "서식 툴바의 토글 버튼 만들기" },
          { id: "g-choices-chips", file: "g-choices-chips.html", title: "토글 칩 줄 만들기" },
          { id: "g-choices-radio", file: "g-choices-radio.html", title: "라디오 그룹 만들기" },
          { id: "g-choices-segmented", file: "g-choices-segmented.html", title: "세그먼트 컨트롤 만들기" },
          { id: "g-choices-prefix", file: "g-choices-prefix.html", title: "한 화면에 선택 그룹 여럿 두기" },
          { id: "g-choices-theme", file: "g-choices-theme.html", title: "테마 카드 만들기" },
          { id: "g-choices-accent", file: "g-choices-accent.html", title: "강조색 견본 만들기" },
          { id: "g-choices-readonly", file: "g-choices-readonly.html", title: "누를 수 없는 선택 그룹 만들기" },
          { id: "g-values-slider", file: "g-values-slider.html", title: "슬라이더와 프로그레스 바 만들기" },
          { id: "g-values-percent", file: "g-values-percent.html", title: "0..100 슬라이더와 진행 표시 만들기" },
          { id: "g-values-magnet", file: "g-values-magnet.html", title: "자석 슬라이더 만들기" },
          { id: "g-values-integer", file: "g-values-integer.html", title: "드래그한 값을 정수로 보이기" },
          { id: "g-values-number", file: "g-values-number.html", title: "숫자 칸 만들기" },
          { id: "g-values-number-signed", file: "g-values-number-signed.html", title: "소수·음수 숫자 칸 만들기" },
          { id: "g-values-rating", file: "g-values-rating.html", title: "별점 만들기" },
          { id: "g-values-rating-touch", file: "g-values-rating-touch.html", title: "터치 앱의 별점 만들기" },
          { id: "g-values-progress", file: "g-values-progress.html", title: "프로그레스 바와 스피너 만들기" },
          { id: "g-pickers-calendar", file: "g-pickers-calendar.html", title: "인라인 달력 만들기" },
          { id: "g-pickers-date-field", file: "g-pickers-date-field.html", title: "날짜 칸과 달력 popup 만들기" },
          { id: "g-pickers-date-touch", file: "g-pickers-date-touch.html", title: "터치 앱의 날짜 popup과 주 첫 요일 맞추기" },
          { id: "g-pickers-date-store", file: "g-pickers-date-store.html", title: "날짜를 저장하고 다시 읽기" },
          { id: "g-pickers-time", file: "g-pickers-time.html", title: "시·분 타임 피커 만들기" },
          { id: "g-pickers-time-12h", file: "g-pickers-time-12h.html", title: "12시간제 타임 피커 만들기" },
          { id: "g-pickers-date-time", file: "g-pickers-date-time.html", title: "날짜 칸과 타임 피커를 한 줄에 놓기" },
          { id: "g-pickers-color", file: "g-pickers-color.html", title: "인라인 컬러 피커 만들기" },
          { id: "g-pickers-color-field", file: "g-pickers-color-field.html", title: "색 칸과 컬러 피커 popup 만들기" },
          { id: "g-pickers-color-touch", file: "g-pickers-color-touch.html", title: "터치 앱의 컬러 피커 만들기" },
          { id: "g-pickers-color-store", file: "g-pickers-color-store.html", title: "색을 설정 파일에 저장하기" },
          { id: "g-text-display-label", file: "g-text-display-label.html", title: "레이블 만들기" },
          { id: "g-text-display-markdown", file: "g-text-display-markdown.html", title: "마크다운 본문과 툴팁 만들기" },
          { id: "g-text-display-icons", file: "g-text-display-icons.html", title: "아이콘·배지·브레드크럼 만들기" },
          { id: "g-text-display-draw", file: "g-text-display-draw.html", title: "텍스트 직접 그리기" },
          { id: "g-text-display-fonts", file: "g-text-display-fonts.html", title: "앱 폰트 등록하고 글자 크기 따르기" },
          { id: "g-text-input-single", file: "g-text-input-single.html", title: "한 줄 입력 칸과 폼 만들기" },
          { id: "g-text-input-area", file: "g-text-input-area.html", title: "여러 줄 칸과 문서 보기 만들기" },
          { id: "g-text-input-validate", file: "g-text-input-validate.html", title: "입력 거르기와 숫자 칸 만들기" },
          { id: "g-text-input-links", file: "g-text-input-links.html", title: "텍스트 속 주소를 링크로 만들기" },
          { id: "g-text-input-code", file: "g-text-input-code.html", title: "코드 칸과 구문 강조 만들기" },
          { id: "g-text-input-rich", file: "g-text-input-rich.html", title: "리치 텍스트 편집기 만들기" },
          { id: "g-lists-flat", file: "g-lists-flat.html", title: "평평한 리스트 만들기" },
          { id: "g-lists-tree", file: "g-lists-tree.html", title: "작은 트리 뷰 만들기" },
          { id: "g-lists-lazy", file: "g-lists-lazy.html", title: "트리 뷰의 자식을 지연 로딩하기" },
          { id: "g-lists-select", file: "g-lists-select.html", title: "단일 선택과 여러 선택 다루기" },
          { id: "g-lists-check", file: "g-lists-check.html", title: "행마다 체크박스 달기" },
          { id: "g-lists-drag", file: "g-lists-drag.html", title: "리스트에서 드래그로 순서 바꾸기와 폴더에 드롭하기" },
          { id: "g-lists-menu", file: "g-lists-menu.html", title: "리스트 행에 컨텍스트 메뉴 달기" },
          { id: "g-lists-activate", file: "g-lists-activate.html", title: "두 번 누름과 Enter로 항목 열기" },
          { id: "g-lists-large", file: "g-lists-large.html", title: "아주 큰 리스트와 트리 만들기" },
          { id: "g-lists-grouped", file: "g-lists-grouped.html", title: "그룹 머리행이 있는 리스트 만들기" },
          { id: "g-lists-empty", file: "g-lists-empty.html", title: "리스트의 빈 상태 보이기" },
          { id: "g-table-minimal", file: "g-table-minimal.html", title: "가장 작은 테이블 만들기" },
          { id: "g-table-workbench", file: "g-table-workbench.html", title: "실제 앱의 테이블 한 벌 만들기" },
          { id: "g-table-sort", file: "g-table-sort.html", title: "테이블 머리글을 눌러 정렬하기" },
          { id: "g-table-resize", file: "g-table-resize.html", title: "테이블 열 폭을 드래그로 바꾸기" },
          { id: "g-table-align", file: "g-table-align.html", title: "테이블 칸 맞춤과 말줄임 정하기" },
          { id: "g-table-hscroll", file: "g-table-hscroll.html", title: "테이블 가로 스크롤 달기" },
          { id: "g-table-reorder", file: "g-table-reorder.html", title: "테이블 머리글을 드래그해 열 순서 바꾸기" },
          { id: "g-table-frozen", file: "g-table-frozen.html", title: "테이블 앞 열 고정하기" },
          { id: "g-table-check", file: "g-table-check.html", title: "테이블 체크 열 만들기" },
          { id: "g-table-cell", file: "g-table-cell.html", title: "앱이 짓는 테이블 칸 만들기" },
          { id: "g-table-tree", file: "g-table-tree.html", title: "트리 테이블 만들기" },
          { id: "g-table-menu", file: "g-table-menu.html", title: "머리글 메뉴로 열 숨기기" },
          { id: "g-table-edit", file: "g-table-edit.html", title: "셀 커서와 F2 편집 만들기" },
          { id: "g-tabs-basic", file: "g-tabs-basic.html", title: "탭 바 만들기" },
          { id: "g-tabs-move", file: "g-tabs-move.html", title: "드래그해서 탭 옮기기" },
          { id: "g-tabs-keys", file: "g-tabs-keys.html", title: "키보드로 탭 닫고 옮기기" },
          { id: "g-tabs-overflow", file: "g-tabs-overflow.html", title: "넘치는 탭 다루기" },
          { id: "g-tabs-badges", file: "g-tabs-badges.html", title: "탭에 배지와 상태 표시 달기" },
          { id: "g-tabs-style", file: "g-tabs-style.html", title: "탭 바 모양과 견본 정하기" },
          { id: "g-tabs-detach", file: "g-tabs-detach.html", title: "탭을 다른 창으로 떼어 내기" },
          { id: "g-tabs-pages", file: "g-tabs-pages.html", title: "탭과 페이지를 화면 전환으로 잇기" },
          { id: "g-menus-context", file: "g-menus-context.html", title: "가장 작은 컨텍스트 메뉴 만들기" },
          { id: "g-menus-menu-popup", file: "g-menus-menu-popup.html", title: "make_menu_popup으로 메뉴 만들기" },
          { id: "g-menus-submenu", file: "g-menus-submenu.html", title: "하위 메뉴와 라디오 항목 만들기" },
          { id: "g-menus-deep", file: "g-menus-deep.html", title: "여러 단계의 하위 메뉴 만들기" },
          { id: "g-menus-menubar", file: "g-menus-menubar.html", title: "메뉴 바 만들기" },
          { id: "g-menus-commands", file: "g-menus-commands.html", title: "명령표에서 항목과 단축키 열 짓기" },
          { id: "g-menus-below", file: "g-menus-below.html", title: "필드 아래에 붙는 메뉴 만들기" },
          { id: "g-menus-window", file: "g-menus-window.html", title: "보조 창에 앵커한 메뉴 만들기" },
          { id: "g-menus-look", file: "g-menus-look.html", title: "popup 모양 정하기" },
          { id: "g-menus-open", file: "g-menus-open.html", title: "키보드와 터치로 컨텍스트 메뉴 열기" },
          { id: "g-popups-dropdown", file: "g-popups-dropdown.html", title: "드롭다운 만들기" },
          { id: "g-popups-search", file: "g-popups-search.html", title: "검색 칸이 있는 드롭다운 만들기" },
          { id: "g-popups-keys", file: "g-popups-keys.html", title: "드롭다운에 여는 키와 포커스 떠남 닫기 달기" },
          { id: "g-popups-place", file: "g-popups-place.html", title: "필드 아래 popup 자리 정하기" },
          { id: "g-popups-combo", file: "g-popups-combo.html", title: "늦게 오는 후보로 콤보 박스 만들기" },
          { id: "g-popups-strict", file: "g-popups-strict.html", title: "목록에 있는 값만 받는 콤보 박스 만들기" },
          { id: "g-popups-tip", file: "g-popups-tip.html", title: "티칭 팁 만들기" },
          { id: "g-popups-tooltip", file: "g-popups-tooltip.html", title: "문자열·마크다운·직접 짠 내용 툴팁 만들기" },
          { id: "g-popups-dwell", file: "g-popups-dwell.html", title: "머무르면 열리는 카드와 호버 영역 만들기" },
          { id: "g-dialogs-box", file: "g-dialogs-box.html", title: "확인 다이얼로그 만들기" },
          { id: "g-dialogs-box-mobile", file: "g-dialogs-box-mobile.html", title: "휴대폰의 확인 다이얼로그 만들기" },
          { id: "g-dialogs-modal", file: "g-dialogs-modal.html", title: "내용을 직접 짓는 다이얼로그 만들기" },
          { id: "g-dialogs-sheet", file: "g-dialogs-sheet.html", title: "아래 시트 만들기" },
          { id: "g-dialogs-sheet-kinds", file: "g-dialogs-sheet-kinds.html", title: "옆 시트·서랍 만들고 놓은 속도로 이어 가기" },
          { id: "g-dialogs-file", file: "g-dialogs-file.html", title: "파일 다이얼로그 열기" },
          { id: "g-notifications-toast", file: "g-notifications-toast.html", title: "사라지는 토스트 만들기" },
          { id: "g-notifications-undo", file: "g-notifications-undo.html", title: "실행 취소 토스트 만들기" },
          { id: "g-notifications-info-bar", file: "g-notifications-info-bar.html", title: "인포 바 만들기" },
          { id: "g-notifications-os-windows", file: "g-notifications-os-windows.html", title: "Windows에서 OS 알림 올리기" },
          { id: "g-notifications-os-mobile", file: "g-notifications-os-mobile.html", title: "Android·iOS에서 OS 알림 올리기" },
          { id: "g-media-image", file: "g-media-image.html", title: "이미지 읽어 그리기" },
          { id: "g-media-animation", file: "g-media-animation.html", title: "애니메이션 이미지 돌리고 멈추기" },
          { id: "g-media-vector", file: "g-media-vector.html", title: "SVG·Lottie·아틀라스 조각 그리기" },
          { id: "g-media-clipboard", file: "g-media-clipboard.html", title: "클립보드로 이미지 복사하고 붙이기" },
          { id: "g-media-encode", file: "g-media-encode.html", title: "PNG·JPEG·WebP로 저장하기" },
          { id: "g-media-webview", file: "g-media-webview.html", title: "웹뷰에 웹 페이지 넣기" },
          { id: "g-media-bridge", file: "g-media-bridge.html", title: "웹 페이지와 JSON 주고받기" },
          { id: "g-media-video", file: "g-media-video.html", title: "비디오와 자막 띄우기" },
          { id: "g-media-native-video", file: "g-media-native-video.html", title: "네이티브 비디오 표면 붙이기" },
          { id: "g-media-ink", file: "g-media-ink.html", title: "잉크 캔버스 만들기" },
          { id: "g-media-ink-export", file: "g-media-ink-export.html", title: "잉크를 PNG로 내보내기" },
          // /guides:pages
        ],
      },
      {
        id: "app",
        name: "앱과 플랫폼",
        rail: "app",
        pages: [
          { id: "window", file: "window.html", title: "창과 셸 통합" },
          { id: "services", file: "services.html", title: "플랫폼 서비스와 네트워크" },
          { id: "theming", file: "theming.html", title: "테마와 스타일" },
          { id: "accessibility", file: "accessibility.html", title: "접근성" },
          { id: "i18n", file: "i18n.html", title: "다국어" },
        ],
      },
      {
        id: "ref",
        name: "레퍼런스",
        rail: "api",
        pages: [{ id: "api", file: "api.html", title: "API 찾아보기" }],
      },
    ],
    // 목록 화면. 레일의 한 자리가 여는 첫 화면이고, 그 자리에 속한 문서의 "뒤로"가 돌아오는 곳이다.
    hubs: [
      { id: "components", file: "components.html", title: "컴포넌트" },
      { id: "guides", file: "guides.html", title: "가이드" },
      { id: "concepts", file: "concepts.html", title: "핵심 개념" },
      { id: "app", file: "app.html", title: "앱과 플랫폼" },
    ],
  };
  // 이전 이름. 실습 스크립트가 LU.COURSE.repo 따위를 읽어도 그대로 돈다.
  const COURSE = DOCS;
  const ALL_PAGES = DOCS.sections.flatMap((s) => s.pages.map((p) => Object.assign({ section: s }, p)));
  const HUB_PAGES = DOCS.hubs.map((h) => Object.assign({ hub: true }, h));

  // 내비게이션 레일(넓은 화면)과 아래 탭 바(좁은 화면)의 다섯 자리. 그림은 24×24 선 그림의 path다.
  const RAIL = [
    { id: "home", title: "홈", file: "index.html", d: "M4 11.5 12 4l8 7.5M6.5 10v9.5h4v-5h3v5h4V10" },
    { id: "components", title: "컴포넌트", file: "components.html", d: "M4.5 4.5h6v6h-6zM13.5 4.5h6v6h-6zM4.5 13.5h6v6h-6zM13.5 13.5h6v6h-6z" },
    { id: "guides", title: "가이드", file: "guides.html", d: "M4.5 6.5l1.5 1.5 2.5-3M4.5 12.5l1.5 1.5 2.5-3M4.5 18.5l1.5 1.5 2.5-3M11.5 7h8M11.5 13h8M11.5 19h8" },
    { id: "concepts", title: "개념", file: "concepts.html", d: "M12 6.5c-2-1.3-4.6-1.8-7.5-1.5v13c2.9-.3 5.5.2 7.5 1.5 2-1.3 4.6-1.8 7.5-1.5V5c-2.9-.3-5.5.2-7.5 1.5zM12 6.5v13" },
    { id: "app", title: "플랫폼", file: "app.html", d: "M3.5 5.5h12v9h-12zM6.5 18.5h6M9.5 14.5v4M17.5 9.5h3v10h-3z" },
    { id: "api", title: "API", file: "api.html", d: "M9 4.5c-2 0-2.5 1-2.5 2.5v2.5c0 1.2-.8 2.3-2 2.5 1.2.2 2 1.3 2 2.5V17c0 1.5.5 2.5 2.5 2.5M15 4.5c2 0 2.5 1 2.5 2.5v2.5c0 1.2.8 2.3 2 2.5-1.2.2-2 1.3-2 2.5V17c0 1.5-.5 2.5-2.5 2.5" },
  ];

  const pad2 = (n) => String(n).padStart(2, "0");

  /* ---------- 작은 도우미 ---------- */

  function el(tag, props, ...children) {
    const node = document.createElement(tag);
    if (props) {
      for (const [k, v] of Object.entries(props)) {
        if (v == null || v === false) continue;
        if (k === "class") node.className = v;
        else if (k === "text") node.textContent = v;
        else if (k === "html") node.innerHTML = v;
        else if (k === "style" && typeof v === "object") Object.assign(node.style, v);
        else if (k.startsWith("on") && typeof v === "function") node.addEventListener(k.slice(2), v);
        else if (k === "dataset") Object.assign(node.dataset, v);
        else node.setAttribute(k, v === true ? "" : v);
      }
    }
    for (const c of children.flat()) {
      if (c == null || c === false) continue;
      node.append(c instanceof Node ? c : document.createTextNode(String(c)));
    }
    return node;
  }

  const SVG_NS = "http://www.w3.org/2000/svg";
  function svg(tag, attrs, ...children) {
    const node = document.createElementNS(SVG_NS, tag);
    if (attrs) {
      for (const [k, v] of Object.entries(attrs)) {
        if (v == null || v === false) continue;
        if (k === "text") node.textContent = v;
        else node.setAttribute(k, v);
      }
    }
    for (const c of children.flat()) {
      if (c == null || c === false) continue;
      node.append(c instanceof Node ? c : document.createTextNode(String(c)));
    }
    return node;
  }

  function icon(code, extra) {
    return el("i", { class: "ci" + (extra ? " " + extra : ""), "aria-hidden": "true", text: String.fromCodePoint(parseInt(code, 16)) });
  }

  function cssVar(name) {
    return getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  }

  const reducedQuery = window.matchMedia ? window.matchMedia("(prefers-reduced-motion: reduce)") : null;
  const reduced = () => !!(reducedQuery && reducedQuery.matches);

  const themeListeners = new Set();
  function onTheme(fn) {
    themeListeners.add(fn);
    return () => themeListeners.delete(fn);
  }
  function emitTheme() {
    for (const fn of themeListeners) {
      try {
        fn();
      } catch (e) {
        console.error(e);
      }
    }
  }

  function store(key, value) {
    try {
      if (value === undefined) return localStorage.getItem("luil-manual:" + key);
      if (value === null) localStorage.removeItem("luil-manual:" + key);
      else localStorage.setItem("luil-manual:" + key, value);
    } catch (e) {
      return null;
    }
    return null;
  }

  function sourceUrl(path, start, end) {
    let url = COURSE.repo + "/blob/" + COURSE.commit + "/" + path;
    if (start) url += "#L" + start + (end && end !== start ? "-L" + end : "");
    return url;
  }

  /* ---------- 테마 ---------- */

  const THEMES = ["system", "light", "dark"];
  const THEME_LABEL = { system: "시스템", light: "라이트", dark: "다크" };

  function currentTheme() {
    const t = document.documentElement.getAttribute("data-theme");
    return t === "light" || t === "dark" ? t : "system";
  }

  // 지금 실제로 보이는 테마. 미리보기 그림처럼 테마마다 파일이 다른 것이 쓴다.
  function effectiveTheme() {
    const t = currentTheme();
    if (t !== "system") return t;
    return window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light";
  }

  function setTheme(t) {
    if (t === "system") document.documentElement.removeAttribute("data-theme");
    else document.documentElement.setAttribute("data-theme", t);
    store("theme", t === "system" ? null : t);
    updateThemeButton();
    emitTheme();
  }

  function updateThemeButton() {
    const btn = document.querySelector('.topbar [data-act="theme"]');
    if (!btn) return;
    const t = currentTheme();
    btn.title = "테마: " + THEME_LABEL[t] + " (눌러서 바꾸기)";
    btn.querySelector(".label").textContent = THEME_LABEL[t];
  }

  if (window.matchMedia) {
    const mq = window.matchMedia("(prefers-color-scheme: dark)");
    const handler = () => {
      if (currentTheme() === "system") emitTheme();
    };
    if (mq.addEventListener) mq.addEventListener("change", handler);
    else if (mq.addListener) mq.addListener(handler);
  }

  /* ---------- 앱 껍데기: 앱 바와 내비게이션 레일 ---------- */

  function currentPage() {
    const id = document.body.dataset.page || "home";
    const known = ALL_PAGES.find((p) => p.id === id) || HUB_PAGES.find((p) => p.id === id);
    if (known) return known;
    // 아직 DOCS에 오르지 않은 컴포넌트 상세(쓰는 중인 c-<카드 id>.html)는 카탈로그의 카드로 알아본다
    const card = id.startsWith("c-") && window.LUIL_CATALOG ? window.LUIL_CATALOG.cards.find((c) => "c-" + c.id === id) : null;
    const sec = DOCS.sections.find((x) => x.id === "c");
    if (card && sec) return { id, file: id + ".html", title: card.name, section: sec };
    // 아직 DOCS에 오르지 않은 가이드(쓰는 중인 g-*.html)는 문서의 <title>로 알아본다
    const gsec = DOCS.sections.find((x) => x.id === "g");
    if (id.startsWith("g-") && gsec) return { id, file: id + ".html", title: document.title.split(" · ")[0], section: gsec };
    return ALL_PAGES[0];
  }

  function currentRail() {
    const page = currentPage();
    return page.hub ? page.id : page.section.rail;
  }

  // "뒤로"가 가는 곳. 목록 화면과 홈·API에는 없다.
  function parentPage(page) {
    if (page.hub || page.id === "home" || page.id === "api") return null;
    return HUB_PAGES.find((h) => h.id === page.section.rail) || ALL_PAGES[0];
  }

  function buildTopbar() {
    const bar = document.querySelector("header.topbar");
    if (!bar) return;
    const page = currentPage();
    const up = parentPage(page);
    bar.textContent = "";
    // DOM append는 null을 글 "null"로 넣으므로 빈 자리를 걸러 낸다
    const parts = [
      up ? el("a", { class: "cap-btn back", href: up.file, title: up.title + "(으)로", "aria-label": up.title + "(으)로 돌아가기" }, icon("EA9B")) : null,
      up
        ? el("span", { class: "bar-title", text: page.title })
        : el("a", { class: "brand", href: "index.html", title: "설명서 홈" }, icon("EAA4"), el("span", { class: "brand-name", text: page.hub ? page.title : DOCS.title })),
      el("span", { class: "spacer" }),
      el("button", { class: "search-trigger", type: "button", "data-act": "search", "aria-label": "설명서 검색", "aria-haspopup": "dialog" }, icon("EA6D"), el("span", { class: "label", text: "검색" }), el("kbd", { text: "/" })),
      el("button", { class: "cap-btn only-narrow", type: "button", "data-act": "nav", title: "이 문서의 목차", "aria-label": "이 문서의 목차", hidden: true }, icon("EB94")),
      el("button", { class: "cap-btn", type: "button", "data-act": "theme" }, icon("EAC6"), el("span", { class: "label", text: "시스템" })),
      el("a", { class: "cap-btn only-wide", href: DOCS.repo, target: "_blank", rel: "noopener", title: "GitHub 저장소", "aria-label": "GitHub 저장소" }, icon("EA84")),
    ];
    bar.append(...parts.filter(Boolean));
    updateThemeButton();

    bar.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-act]");
      if (!btn) return;
      const act = btn.dataset.act;
      if (act === "theme") setTheme(THEMES[(THEMES.indexOf(currentTheme()) + 1) % THEMES.length]);
      else if (act === "nav") openNavDrawer();
      else if (act === "search") openPalette();
    });
  }

  function buildRail() {
    if (document.querySelector("nav.rail")) return;
    const cur = currentRail();
    const nav = el("nav", { class: "rail", "aria-label": "설명서의 큰 갈래" });
    for (const r of RAIL) {
      const pic = svg("svg", { viewBox: "0 0 24 24", width: 24, height: 24, fill: "none", stroke: "currentColor", "stroke-width": 1.6, "stroke-linecap": "round", "stroke-linejoin": "round", "aria-hidden": "true" }, svg("path", { d: r.d }));
      nav.append(el("a", { href: r.file, "aria-current": r.id === cur ? "page" : null }, el("span", { class: "ind" }, pic), el("span", { class: "lbl", text: r.title })));
    }
    document.body.prepend(nav);
  }

  /* ---------- 검색 ---------- */

  // 색인은 tools/gen_search.py가 만든 assets/search-index.js다. 처음 검색 칸에 들어올 때 싣는다.
  let searchLoading = null;
  let searchEntries = null;

  // API 기호의 주소. luil:: 를 떼고 :: 는 --, _ 는 - 로 쓴다. 겹치면 차례대로 -2, -3 …을 붙인다.
  // 차례가 같아야 주소가 같으므로 api.html과 검색이 이 함수 하나를 쓴다.
  function apiSlugs(qnames) {
    const used = new Set();
    return qnames.map((q, i) => {
      let base = q.replace(/^luil::/, "").replace(/::/g, "--").replace(/_/g, "-").replace(/[^A-Za-z0-9-]/g, "");
      if (!base) base = "sym-" + i;
      let slug = base;
      let k = 2;
      while (used.has(slug)) slug = base + "-" + k++;
      used.add(slug);
      return slug;
    });
  }

  const API_KIND = { S: "구조체", C: "클래스", U: "공용체", E: "열거형", e: "열거값", f: "함수", m: "멤버 함수", c: "생성자", v: "필드", a: "별칭", k: "상수", K: "개념" };

  function expandSearch(raw) {
    if (!raw || !raw.docs) return [];
    const out = raw.docs.map((r) => ({ k: r[0], p: r[1], s: r[2], pt: r[3], st: r[4], t: r[5] }));
    const slugs = apiSlugs(raw.api.map((r) => r[0]));
    raw.api.forEach((r, i) => {
      out.push({ k: "api", p: "api.html", s: slugs[i], pt: (API_KIND[r[1]] || "기호") + " · " + String(raw.headers[r[2]] || "").replace(/^include\//, ""), st: r[0].replace(/^luil::/, ""), t: r[3] });
    });
    return out;
  }

  function loadSearch() {
    if (searchEntries) return Promise.resolve(searchEntries);
    if (searchLoading) return searchLoading;
    searchLoading = new Promise((resolve) => {
      const done = () => {
        searchEntries = expandSearch(window.LUIL_SEARCH);
        resolve(searchEntries);
      };
      if (window.LUIL_SEARCH) return done();
      const s = document.createElement("script");
      s.src = "assets/search-index.js";
      s.onload = done;
      s.onerror = () => resolve([]);
      document.head.append(s);
    });
    return searchLoading;
  }

  function norm(s) {
    return String(s || "").normalize("NFC").toLowerCase();
  }

  // 사람들이 흔히 치는 말(외래어·영어)과 설명서가 쓰는 말을 잇는다. 묶음 안의 어느 말로 찾아도 묶음의 다른 말로도 찾는다.
  // 설명서는 "버튼·드래그·포커스·폰트"처럼 우리말을 쓰므로 "버튼·드래그·포커스·폰트"로 찾으면 이 표가 다리를 놓는다.
  const SEARCH_ALIASES = [
    ["만들", "만드", "만들기", "짓기", "짓는", "make", "create", "생성", "구현", "implement"],
    ["드래그", "drag", "끌기", "끌어", "끄는", "끌면", "끌고", "드래그앤드롭", "드래그 앤 드롭", "drag-and-drop", "drag&drop", "dnd"],
    ["드롭", "drop", "놓기", "놓는", "놓을", "놓으면", "놓아", "놓은", "놓이"],
    ["다이얼로그", "dialog", "대화 상자", "대화상자", "모달", "modal", "메시지 상자", "메시지박스", "message_box", "messagebox", "알림창"],
    ["리스트", "list", "목록", "리스트뷰", "listview", "list view"],
    ["트리", "tree", "계층", "hierarchy"],
    ["트리 뷰", "트리뷰", "treeview", "tree view", "tree_view"],
    ["뷰", "view"],
    ["테이블", "table", "표", "데이터 그리드", "datagrid", "data grid", "그리드뷰", "gridview"],
    ["윈도우", "window", "창", "윈도"],
    ["윈도우즈", "윈도우", "windows", "win32"],
    ["맥", "mac", "macos", "맥os", "osx", "cocoa", "코코아"],
    ["아이폰", "iphone", "ios", "아이패드", "ipad"],
    ["안드로이드", "android"],
    ["모바일", "mobile", "휴대폰", "스마트폰", "phone"],
    ["포커스", "focus", "초점", "포커싱"],
    ["포커스 링", "focus ring", "focus_ring", "초점 링", "초점 테두리", "포커스 표시"],
    ["레이아웃", "layout", "배치"],
    ["폰트", "font", "글꼴", "서체", "typeface"],
    ["버튼", "button", "단추"],
    ["체크박스", "체크 박스", "checkbox", "check_box", "체크 상자"],
    ["라디오", "radio", "라디오 버튼", "라디오 단추"],
    ["스위치", "switch", "토글", "toggle"],
    ["콤보", "combo", "콤보박스", "콤보 박스", "combobox", "드롭다운", "dropdown", "drop_down", "셀렉트", "셀렉트박스", "select box", "선택 상자"],
    ["팝업", "popup", "pop-up", "팝오버", "popover", "flyout", "플라이아웃"],
    ["툴팁", "tooltip", "tool tip", "풍선 도움말", "안내 풍선", "힌트", "hint"],
    ["호버", "hover", "마우스 오버", "mouseover", "마우스를 올리", "마우스 올리", "머무름", "머무르"],
    ["메뉴", "menu"],
    ["메뉴바", "메뉴 막대", "menubar", "menu_bar", "menu bar"],
    ["우클릭", "오른쪽 클릭", "오른쪽 단추", "right click", "right-click", "컨텍스트 메뉴", "컨텍스트메뉴", "context menu", "context_menu"],
    ["프로그레스", "progress", "진행률", "진행 막대", "진행 표시", "프로그레스바", "progress bar", "로딩 바"],
    ["스피너", "spinner", "로딩 표시", "busy"],
    ["캘린더", "calendar", "달력", "날짜 선택", "날짜 고르기", "date picker", "date_picker", "datepicker", "데이트피커"],
    ["타임피커", "time picker", "time_picker", "timepicker", "시간 선택", "시각 고르기"],
    ["컬러", "color", "colour", "색", "색상", "색 고르기", "색 판", "컬러 피커", "color picker", "color_picker", "colorpicker"],
    ["슬라이더", "slider", "트랙바", "trackbar"],
    ["스크롤", "scroll", "스크롤바", "scrollbar", "스크롤 막대"],
    ["줌", "zoom", "확대", "축소", "확대 축소"],
    ["탭", "tab", "tabs", "탭 막대", "tab_bar"],
    ["이벤트", "event", "사건"],
    ["렌더링", "rendering", "render", "그리기", "렌더러", "renderer", "paint", "draw"],
    ["애니메이션", "animation", "animate", "모션", "motion", "움직임", "트랜지션", "transition", "tween", "easing", "이징"],
    ["실행 취소", "undo", "redo", "되돌리기", "되돌", "다시 실행", "언두", "리두", "히스토리"],
    ["단축키", "shortcut", "hotkey", "핫키", "키 조합", "가속기", "accelerator", "key_chord", "chord", "키바인딩", "keybinding", "key binding"],
    ["클립보드", "clipboard", "복사", "붙여넣기", "붙여 넣기", "copy", "paste", "잘라내기", "cut"],
    ["스레드", "쓰레드", "thread", "스레딩", "threading", "멀티스레드"],
    ["비동기", "async", "백그라운드", "background", "워커", "worker"],
    ["타이머", "timer", "interval"],
    ["다국어", "i18n", "국제화", "현지화", "l10n", "번역", "localization", "localisation", "로캘", "로케일", "locale"],
    ["접근성", "accessibility", "a11y", "스크린 리더", "스크린리더", "screen reader", "낭독", "narrator", "내레이터", "voiceover", "보이스오버", "talkback", "uia", "보조 기술"],
    ["고대비", "high contrast", "high_contrast", "하이 콘트라스트", "명암"],
    ["다크", "dark", "어두운", "어둡게", "다크모드", "다크 모드", "dark mode", "야간 모드"],
    ["테마", "theme", "스킨", "skin"],
    ["배율", "dpi", "scale", "스케일", "hidpi", "레티나", "retina", "고해상도"],
    ["이미지", "image", "그림", "사진", "png", "jpeg", "jpg", "gif", "webp", "svg", "비트맵", "bitmap"],
    ["비디오", "video", "영상", "동영상", "media_player", "미디어 플레이어"],
    ["자막", "subtitle", "srt"],
    ["웹뷰", "webview", "web view", "웹 페이지", "브라우저", "browser"],
    ["잉크", "ink", "펜", "pen", "필기", "손글씨", "스타일러스", "stylus"],
    ["텍스트박스", "텍스트 박스", "textbox", "text box", "텍스트 필드", "text field", "textfield", "입력창", "입력 창", "입력 칸", "한 줄 칸", "여러 줄 칸", "text_input", "text_edit", "에디트", "editbox", "텍스트 입력"],
    ["한글", "한국어", "ime", "입력기", "조합", "composition", "preedit", "한글 입력"],
    ["라벨", "label", "레이블", "글 표시"],
    ["마크다운", "markdown"],
    ["서식", "서식 글", "rich text", "rich_text", "리치 텍스트", "굵게", "bold", "italic", "기울임"],
    ["구문 강조", "코드 강조", "syntax highlight", "syntax highlighting", "highlight", "하이라이트", "하이라이팅"],
    ["링크", "link", "하이퍼링크", "hyperlink", "url"],
    ["줄바꿈", "줄 바꿈", "line break", "line_break", "word wrap", "줄 나눔", "줄 나누기"],
    ["말줄임", "말 줄임", "ellipsis", "엘립시스", "생략 부호", "truncate", "truncation", "잘림"],
    ["셀", "cell"],
    ["컬럼", "칼럼", "column", "열"],
    ["로우", "row", "행", "줄"],
    ["정렬", "sort", "sorting", "소트"],
    ["헤더", "header", "머리글"],
    ["사이드바", "sidebar", "side bar", "내비게이션", "navigation", "nav"],
    ["스플리터", "splitter", "split", "분할", "pane"],
    ["도킹", "docking", "dock", "도크"],
    ["그리드", "grid", "격자", "바둑판"],
    ["알림", "notification", "notify", "토스트", "toast", "스낵바", "snackbar", "배너", "banner"],
    ["시트", "sheet", "바텀 시트", "바텀시트", "bottom sheet", "bottom_sheet", "액션 시트", "action sheet"],
    ["아이콘", "icon", "codicon", "코디콘", "글리프", "glyph"],
    ["배지", "badge", "뱃지"],
    ["경로 막대", "breadcrumb", "브레드크럼", "빵부스러기", "경로 표시"],
    ["별점", "rating", "평점"],
    ["숫자 칸", "스핀박스", "spinbox", "spin box", "spin_box", "number box", "numeric", "숫자 입력", "업다운"],
    ["가상", "virtual", "가상화", "virtualized", "virtualization", "virtualize", "큰 목록", "대용량"],
    ["다중 선택", "복수 선택", "멀티 선택", "여러 선택", "multi select", "multiselect", "multi-select", "item_selection"],
    ["선택", "selection", "고르기", "고른", "고름"],
    ["지연 로딩", "lazy", "lazy loading", "늦게 불러", "게으른"],
    ["리사이즈", "resize", "크기 조절", "크기 조정", "크기를 바꾸"],
    ["전체 화면", "전체화면", "fullscreen", "full screen", "풀스크린"],
    ["트레이", "tray", "시스템 트레이", "알림 영역"],
    ["앱 바", "app bar", "app_bar", "캡션", "caption", "타이틀바", "title bar", "titlebar", "title_bar", "제목 표시줄"],
    ["창 여러 개", "다중 창", "멀티 윈도우", "multi window", "multiple windows", "보조 창", "새 창"],
    ["파일 대화 상자", "파일 열기", "file dialog", "file_dialog", "open file", "파일 고르기", "파일 선택", "save as", "다른 이름으로 저장"],
    ["네트워크", "network", "http", "https", "fetch", "다운로드", "download", "요청", "request"],
    ["웹소켓", "websocket", "web socket", "소켓", "socket"],
    ["smb", "공유 폴더", "네트워크 드라이브", "samba", "삼바"],
    ["파일 감시", "file watch", "file_watcher", "watcher", "감시", "변경 감지"],
    ["비밀", "secret", "keychain", "키체인", "credential", "자격 증명", "비밀번호", "password"],
    ["취소", "cancel", "cancellation", "중단", "abort"],
    ["재시도", "retry", "되풀이", "다시 시도"],
    ["저장", "save", "보관", "persist", "persistence", "영속"],
    ["성능", "performance", "최적화", "optimize", "optimization", "느리", "느려", "버벅"],
    ["디버그", "debug", "디버깅", "debugging"],
    ["테스트", "test", "시험", "unit test", "테스팅"],
    ["빌드", "build", "cmake", "컴파일", "compile", "vcpkg"],
    ["설치", "install", "시작하기", "첫 앱", "hello world", "헬로 월드", "튜토리얼", "tutorial", "getting started", "입문"],
    ["위젯", "widget", "컴포넌트", "component", "컨트롤", "control"],
    ["더블 클릭", "더블클릭", "double click", "double-click", "double_click", "doubleclick", "두 번 누르", "두 번 클릭", "두 번 눌"],
    ["롱프레스", "롱 프레스", "길게 누르", "길게 눌", "long press", "long_press", "longpress"],
    ["제스처", "gesture", "핀치", "pinch", "스와이프", "swipe", "플링", "fling", "튕기"],
    ["마우스", "mouse", "포인터", "pointer"],
    ["터치", "touch", "손가락"],
    ["키보드", "keyboard", "키 입력", "key"],
    ["화살표", "arrow", "방향키", "화살표 키", "arrow key"],
    ["메시지", "message", "msg"],
    ["불변", "immutable", "immutability"],
    ["너비", "폭", "width", "가로 길이"],
    ["높이", "height", "세로 길이"],
    ["크기", "size", "사이즈"],
    ["위치", "position", "좌표", "자리"],
    ["여백", "padding", "margin", "간격", "gap", "spacing", "틈"],
    ["맞춤", "정렬", "align", "alignment", "가운데 정렬", "왼쪽 정렬", "오른쪽 정렬"],
    ["숨기", "숨김", "hide", "hidden", "감추", "안 보이"],
    ["비활성", "disabled", "disable", "꺼진", "못 누르"],
    ["기본값", "default", "디폴트"],
    ["아이템", "item", "항목"],
    ["노드", "node", "가지"],
    ["펼치기", "펼침", "펼친", "expand", "expanded", "접힌", "collapse", "collapsed"],
    ["콜백", "callback", "핸들러", "handler", "액션", "action", "이벤트 핸들러"],
    ["클릭", "click", "누르", "누름", "눌러"],
    ["업데이트", "update", "갱신", "다시 그리", "redraw", "repaint", "refresh", "새로 고침", "invalidate"],
  ];
  const SEARCH_STOP = new Set(
    ("어떻게 어떡해 어떻게든 방법 방법은 방법이 무엇 무엇을 무엇이 뭐 뭘 뭔가 뭔가요 왜 언제 어디 어디서 어디에 수 있나 있나요 있어요 있을까 있을까요 " +
      "있는 있다 없나 없나요 싶다 싶어요 싶은데 싶습니다 하려면 하나요 하나 하는 합니까 합니다 해요 하면 되나요 되나 돼요 되요 좀 것 거 및 그리고 또는 앤 " +
      "how to do does i the a an is are can in of on for with what why when where which my me and or &").split(" ")
  );
  // 질문처럼 친 낱말의 끝("트리 뷰는", "만드나요")을 떼어 본다. 뗀 꼴은 원래 낱말보다 낮게 친다.
  const SEARCH_ENDINGS = ["하려면", "으려면", "려면", "하나요", "인가요", "할까요", "합니다", "합니까", "되나요", "하는데", "나요", "까요", "에서는", "에서", "으로는", "으로", "에는", "에게", "부터", "까지", "처럼", "하기", "하고", "하는", "하면", "해서", "해도", "하게", "이나", "은", "는", "이", "가", "을", "를", "의", "에", "로", "와", "과", "도", "만", "요", "고", "면", "기"];
  const ALIAS_MAP = new Map();
  SEARCH_ALIASES.forEach((group, gi) =>
    group.forEach((w) => {
      const k = norm(w);
      for (const key of new Set([k, k.replace(/\s+/g, "")])) {
        const list = ALIAS_MAP.get(key) || [];
        if (!list.includes(gi)) list.push(gi);
        ALIAS_MAP.set(key, list);
      }
    })
  );
  const escRe = (s) => s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  const matcherCache = new Map();

  // mode — "typed": 사용자가 친 낱말. 영어 식별자 꼴이면 낱말 머리에서만 맞는다(ime가 runtime에 걸리지 않게).
  //         한 글자 한국어(열·표·창)는 앞뒤 경계를 본다. 나머지는 글 어디서나.
  //        "stem": 끝을 뗀 꼴. 한 글자면 낱말 머리(세 → 세려면), 두 글자 이상이면 글 어디서나.
  //        "alias": 묶음에서 온 말. 영어는 낱말 머리에서, 셋 이하면 꼬리도 본다(tab이 table에 걸리지 않게).
  //                 한 글자 한국어는 앞뒤 경계를 본다.
  function matcherFor(word, mode) {
    const key = mode + ":" + word;
    let m = matcherCache.get(key);
    if (m) return m;
    const j = word.replace(/\s+/g, "");
    const oneHangul = /^[가-힣]$/.test(j);
    const wordEnd = "(?=$|[^가-힣]|[은는이가을를의에로와과도만으까부처랑])";
    let re = null;
    if (mode === "alias" && /^[a-z0-9_]+$/.test(j)) re = new RegExp("(^|[^a-z])" + escRe(j) + (j.length <= 3 ? "(?![a-z])" : ""));
    else if ((mode === "alias" || mode === "typed") && oneHangul) re = new RegExp("(^|[^가-힣])" + j + wordEnd);
    else if (mode === "typed" && /^[a-z][a-z0-9_:.~-]*$/.test(j)) re = new RegExp("(^|[^a-z])" + escRe(j));
    else if (mode === "stem" && oneHangul) re = new RegExp("(^|[^가-힣])" + j);
    m = re ? (x) => re.test(x) : (x, xj) => x.includes(word) || xj.includes(j);
    matcherCache.set(key, m);
    return m;
  }

  function searchTerms(query) {
    const raw = norm(query)
      .replace(/[?!.,;:"'`()[\]{}<>~…]+(?=\s|$)/g, " ")
      .replace(/(^|\s)[?!.,;"'`()[\]{}<>~…]+/g, " ")
      .split(/\s+/)
      .filter(Boolean);
    let toks = raw.filter((w) => !SEARCH_STOP.has(w));
    if (!toks.length) toks = raw;
    // 두세 낱말이 묶음의 한 말이면("다이얼로그", "context menu") 한 낱말로 본다
    const merged = [];
    for (let i = 0; i < toks.length; ) {
      let n = 1;
      for (const len of [3, 2]) {
        if (i + len <= toks.length && ALIAS_MAP.has(toks.slice(i, i + len).join(" "))) {
          n = len;
          break;
        }
      }
      merged.push(toks.slice(i, i + n).join(" "));
      i += n;
    }
    return merged.map((w) => {
      const alts = [{ s: w, w: 1, m: matcherFor(w, "typed") }];
      const seen = new Set([w]);
      const forms = [w];
      if (/^[가-힣]{2,}$/.test(w)) for (const e of SEARCH_ENDINGS) if (w.length > e.length && w.endsWith(e)) forms.push(w.slice(0, -e.length));
      forms.forEach((f, fi) => {
        if (fi > 0 && !seen.has(f)) {
          seen.add(f);
          alts.push({ s: f, w: 0.7, m: matcherFor(f, "stem") });
        }
        for (const gi of ALIAS_MAP.get(f) || ALIAS_MAP.get(f.replace(/\s+/g, "")) || []) {
          for (const a of SEARCH_ALIASES[gi]) {
            const s = norm(a);
            if (seen.has(s)) continue;
            seen.add(s);
            alts.push({ s, w: 0.8, m: matcherFor(s, "alias") });
          }
        }
      });
      return { w, alts };
    });
  }

  // 낱말마다 절 제목·문서 제목·본문에서 찾는다. 한국어는 띄어쓰기가 흔들리므로 공백을 지운 글에서도 찾는다.
  // 절 제목에 맞으면 가장 높고, 문서 제목(그 문서의 모든 절에 붙는다)은 그보다 낮다.
  // 모든 낱말이 맞으면 덤을 얹는다. 낱말이 둘 이상이면 하나만 빠진 것도 "일부"로 함께 보인다.
  function searchIndex(data, query, terms) {
    const q = norm(query).trim();
    if (!q) return [];
    terms = terms || searchTerms(q);
    const n = terms.length;
    if (!n) return [];
    const qJoined = q.replace(/\s+/g, "");
    const out = [];
    for (const d of data) {
      const st = d._s || (d._s = norm(d.st));
      const stJ = d._sj || (d._sj = st.replace(/\s+/g, ""));
      const pt = d._p || (d._p = norm(d.pt));
      const ptJ = d._pj || (d._pj = pt.replace(/\s+/g, ""));
      const text = d._x || (d._x = norm(d.t));
      const textJ = d._j || (d._j = text.replace(/\s+/g, ""));
      let hit = 0;
      let score = 0;
      let inTitle = false;
      for (const t of terms) {
        let best = 0;
        for (const a of t.alts) {
          if (10 * a.w <= best) continue;
          if (a.m(st, stJ)) {
            best = 10 * a.w;
            inTitle = true;
          } else if (4 * a.w > best && a.m(pt, ptJ)) best = 4 * a.w;
          else if (a.w > best && a.m(text, textJ)) best = a.w;
        }
        if (best) {
          hit++;
          score += best;
        }
      }
      if (hit < n && n > 1 && (stJ.includes(qJoined) || textJ.includes(qJoined))) {
        // 낱말로 나누면 놓치는 "트리뷰" 같은 붙여 쓴 질의
        hit = n;
        score = stJ.includes(qJoined) ? 20 : 3;
      }
      if (!hit || (hit < n && (n < 2 || hit < n - 1))) continue;
      if (hit === n && n > 1) score += 6;
      if (n === 1 && st.startsWith(terms[0].w)) score += 6;
      if (d.k === "api" && st.split("::").pop() === q) score += 30;
      if (d.k === "page") score += inTitle ? 6 : 2;
      if (d.k !== "api") score += n > 1 ? 3 : 0.5;
      // 개념 문서의 사례(특정 입력에서 무슨 일이 나는가)는 질문·설명보다 뒤에 둔다
      if (d.k === "case") score *= 0.6;
      out.push({ d, score, part: hit < n });
    }
    out.sort((a, b) => b.score - a.score);
    return out.slice(0, 24).map((r) => (r.part ? Object.assign({ partial: true }, r.d) : r.d));
  }

  // 결과 글에서 맞은 말 둘레를 잘라 보이고 맞은 말에 표시를 한다.
  function snippet(text, terms) {
    const t = String(text || "");
    const lower = norm(t);
    const marks = [];
    for (const term of terms) for (const a of term.alts) if (a.s.length > 1 || /[a-z0-9]/.test(a.s)) marks.push(a.s);
    let at = -1;
    for (const s of marks) {
      at = lower.indexOf(s);
      if (at >= 0) break;
    }
    const start = Math.max(0, at - 36);
    const piece = (start > 0 ? "…" : "") + t.slice(start, start + 120) + (start + 120 < t.length ? "…" : "");
    let html = escapeHtml(piece);
    const pats = [...new Set(marks.map((s) => escapeHtml(s)))].sort((a, b) => b.length - a.length).map(escRe);
    if (pats.length) html = html.replace(new RegExp(pats.join("|"), "gi"), (m) => "<mark>" + m + "</mark>");
    return html;
  }

  const KIND_LABEL = { page: "문서", sec: "문서", faq: "질문", case: "사례", api: "API" };

  const SEARCH_HINTS = ["트리 뷰 만들기", "버튼 단축키", "드래그 앤 드롭", "list_config", "포커스 이동", "다크 테마"];
  let palette = null;

  function buildSearch() {
    const wrap = el("div", { class: "search", role: "search" });
    const input = el("input", { type: "search", id: "manual-search", placeholder: "무엇을 찾나요? 예: 트리 뷰 만들기, list_config", "aria-label": "설명서 검색", autocomplete: "off", spellcheck: "false" });
    const pop = el("div", { class: "search-pop", role: "listbox", "aria-label": "검색 결과" });
    wrap.append(el("div", { class: "search-field" }, icon("EA6D", "s-ico"), input, el("button", { class: "cap-btn", type: "button", "data-act": "close", title: "닫기 (Esc)", "aria-label": "검색 닫기" }, icon("EA76"))), pop);
    let results = [];
    let sel = -1;
    let timer = 0;

    const mark = () => {
      pop.querySelectorAll("a").forEach((a, i) => a.setAttribute("aria-selected", i === sel ? "true" : "false"));
      const a = pop.querySelectorAll("a")[sel];
      if (a) a.scrollIntoView({ block: "nearest" });
    };
    const hints = () => {
      results = [];
      sel = -1;
      pop.textContent = "";
      const box = el("div", { class: "s-hints" }, el("span", { class: "s-hints-title", text: "이렇게 찾아 보세요" }));
      for (const h of SEARCH_HINTS) {
        box.append(
          el("button", {
            type: "button",
            class: "chip",
            text: h,
            onclick: () => {
              input.value = h;
              input.focus();
              render();
            },
          })
        );
      }
      pop.append(box);
    };
    const render = async () => {
      const q = input.value;
      if (!q.trim()) {
        hints();
        return;
      }
      const data = await loadSearch();
      if (q !== input.value) return;
      const terms = searchTerms(q);
      results = searchIndex(data, q, terms);
      pop.textContent = "";
      if (!results.length) {
        pop.append(el("div", { class: "s-empty", text: data.length ? "찾은 것이 없습니다. 다른 낱말이나 API 이름으로 찾아 보세요." : "검색 색인을 싣지 못했습니다." }));
      }
      for (const r of results) {
        const href = r.p + (r.s ? "#" + r.s : "");
        const a = el("a", { href, role: "option" });
        a.append(
          el("span", { class: "s-head" }, el("span", { class: "s-kind", text: KIND_LABEL[r.k] || "문서" }), el("span", { class: "s-title", text: r.st })),
          el("span", { class: "s-where", text: r.partial ? r.pt + " · 낱말 일부만 맞음" : r.pt }),
          el("span", { class: "s-snip", html: snippet(r.t, terms) })
        );
        pop.append(a);
      }
      sel = results.length ? 0 : -1;
      mark();
    };

    input.addEventListener("input", () => {
      clearTimeout(timer);
      timer = setTimeout(render, 80);
    });
    input.addEventListener("keydown", (e) => {
      const links = pop.querySelectorAll("a");
      if (e.key === "ArrowDown" && links.length) {
        e.preventDefault();
        sel = (sel + 1) % links.length;
        mark();
      } else if (e.key === "ArrowUp" && links.length) {
        e.preventDefault();
        sel = (sel - 1 + links.length) % links.length;
        mark();
      } else if (e.key === "Enter" && sel >= 0 && links[sel]) {
        e.preventDefault();
        const href = links[sel].getAttribute("href");
        closePalette();
        location.href = href;
      }
    });
    // 같은 문서 안의 자리로 가는 결과는 문서를 다시 싣지 않으므로 팔레트를 직접 닫는다
    pop.addEventListener("click", (e) => {
      if (e.target.closest("a")) closePalette();
    });
    wrap.addEventListener("click", (e) => {
      if (e.target.closest('[data-act="close"]')) closePalette();
    });
    hints();
    return { wrap, input, render };
  }

  // 검색은 앱의 검색 화면처럼 뜬다: 좁은 화면에서는 화면 전체, 넓은 화면에서는 가운데 팔레트.
  function openPalette(query) {
    if (!palette) {
      const s = buildSearch();
      const overlay = el("div", { class: "palette", role: "dialog", "aria-modal": "true", "aria-label": "설명서 검색", hidden: true }, el("div", { class: "palette-box" }, s.wrap));
      overlay.addEventListener("mousedown", (e) => {
        if (e.target === overlay) closePalette();
      });
      overlay.addEventListener("keydown", (e) => {
        if (e.key === "Escape") {
          e.stopPropagation();
          closePalette();
        } else if (e.key === "Tab") {
          // 포커스를 팔레트 안에 가둔다
          const items = Array.from(overlay.querySelectorAll("input, button, a[href]"));
          const first = items[0];
          const last = items[items.length - 1];
          if (e.shiftKey && document.activeElement === first) {
            e.preventDefault();
            last.focus();
          } else if (!e.shiftKey && document.activeElement === last) {
            e.preventDefault();
            first.focus();
          }
        }
      });
      document.body.append(overlay);
      palette = Object.assign(s, { overlay, opener: null });
    }
    if (palette.overlay.hidden) palette.opener = document.activeElement;
    palette.overlay.hidden = false;
    document.documentElement.classList.add("palette-open");
    loadSearch();
    if (typeof query === "string") {
      palette.input.value = query;
      palette.render();
    }
    palette.input.focus();
    palette.input.select();
  }

  function closePalette() {
    if (!palette || palette.overlay.hidden) return;
    palette.overlay.hidden = true;
    document.documentElement.classList.remove("palette-open");
    const o = palette.opener;
    if (o && o.focus && document.contains(o)) o.focus();
  }

  function setupSearchKeys() {
    document.addEventListener("keydown", (e) => {
      const t = e.target;
      const typing = t && t.closest && t.closest("input, textarea, select, [contenteditable]");
      if ((e.key === "/" && !typing && !e.ctrlKey && !e.metaKey && !e.altKey) || ((e.ctrlKey || e.metaKey) && (e.key === "k" || e.key === "K"))) {
        e.preventDefault();
        openPalette();
      }
    });
  }

  /* ---------- 목록 창: 지금 갈래의 문서 목록과 이 문서의 목차 ---------- */

  function sectionList() {
    return Array.from(document.querySelectorAll(".doc-body > section.sec[id]"));
  }

  function sectionTitle(s) {
    const h = s.querySelector(".sec-head h2, h2");
    return s.dataset.tab || s.dataset.toc || (h ? h.textContent.trim() : s.id);
  }

  function hasTabs() {
    return !!document.querySelector(".doc-body[data-tabs]");
  }

  function cardHref(c) {
    return c.detail || (c.page ? c.page + (c.anchor ? "#" + c.anchor : "") : "components.html");
  }

  // 목록 창을 채운다. 채울 것이 없으면(홈, 목록 화면, 문서가 하나뿐인 갈래) false를 돌려준다.
  function fillNav(nav) {
    const page = currentPage();
    nav.textContent = "";
    const sec = page.section;
    const cat = window.LUIL_CATALOG;
    if (page.hub || page.id === "home" || (sec.pages.length < 2 && !(cat && (sec.id === "c" || sec.id === "g")))) return false;
    const hub = parentPage(page);
    if (sec.id === "g" && cat && cat.guides) {
      // 가이드: 지금 가이드와 같은 분류의 가이드를 늘어놓고, 이 문서의 목차를 단다
      const me = cat.guides.find((g) => "g-" + g.id === page.id);
      nav.append(el("a", { class: "nav-up", href: hub.file }, icon("EA9B"), "가이드 목록"));
      const group = cat.categories.find((g) => me && g.id === me.category);
      const list = cat.guides.filter((g) => me && g.category === me.category);
      const ul = el("ul");
      for (const g of list) {
        const cur = "g-" + g.id === page.id;
        const li = el("li", null, el("a", { href: "g-" + g.id + ".html", "aria-current": cur ? "page" : null, text: g.title }));
        if (cur) {
          const secs = sectionList();
          if (secs.length) {
            const sub = el("ul", { class: "page-toc", "aria-label": "이 문서의 목차" });
            for (const x of secs) sub.append(el("li", null, el("a", { href: "#" + x.id, "data-sec": x.id, text: sectionTitle(x) })));
            li.append(sub);
          }
        }
        ul.append(li);
      }
      if (!list.length) return false;
      nav.append(el("div", { class: "nav-sec" }, el("div", { class: "nav-sec-title", text: group ? group.name : "가이드" }), ul));
      return true;
    }
    if (sec.id === "c" && cat) {
      // 컴포넌트 상세: 카탈로그의 카드 이름을 분류별로 늘어놓는다
      nav.append(el("a", { class: "nav-up", href: hub.file }, icon("EA9B"), "컴포넌트 카탈로그"));
      for (const g of cat.categories) {
        const cards = cat.cards.filter((c) => c.category === g.id);
        if (!cards.length) continue;
        const ul = el("ul");
        for (const c of cards) ul.append(el("li", null, el("a", { href: cardHref(c), "aria-current": "c-" + c.id === page.id || (c.detail && c.detail.split("#")[0] === page.file) ? "page" : null, text: c.name })));
        nav.append(el("div", { class: "nav-sec" }, el("div", { class: "nav-sec-title", text: g.name }), ul));
      }
      return true;
    }
    const box = el("div", { class: "nav-sec" }, el("div", { class: "nav-sec-title", text: sec.name }));
    if (hub && hub.hub) nav.append(el("a", { class: "nav-up", href: hub.file }, icon("EA9B"), hub.title));
    const ul = el("ul");
    for (const p of sec.pages) {
      const cur = p.id === page.id;
      const li = el("li", null, el("a", { href: p.file, "aria-current": cur ? "page" : null, text: p.title }));
      if (cur && !hasTabs()) {
        const secs = sectionList();
        if (secs.length) {
          const sub = el("ul", { class: "page-toc", "aria-label": "이 문서의 목차" });
          for (const s of secs) sub.append(el("li", null, el("a", { href: "#" + s.id, "data-sec": s.id, text: sectionTitle(s) })));
          li.append(sub);
        }
      }
      ul.append(li);
    }
    box.append(ul);
    nav.append(box);
    return true;
  }

  let currentSection = null;
  function markSection(id) {
    currentSection = id;
    document.querySelectorAll("a[data-sec]").forEach((a) => a.classList.toggle("current", a.dataset.sec === id));
    const nav = document.querySelector("nav.sitenav:not(.in-drawer)");
    const a = nav && nav.querySelector("a[data-sec].current");
    if (a && nav.scrollHeight > nav.clientHeight) {
      const r = a.getBoundingClientRect();
      const nr = nav.getBoundingClientRect();
      if (r.top < nr.top + 32 || r.bottom > nr.bottom - 32) nav.scrollTop += r.top - nr.top - nav.clientHeight / 3;
    }
  }

  function setupSitenav() {
    const nav = document.querySelector("nav.sitenav");
    const shell = document.querySelector(".doc-shell");
    const filled = nav ? fillNav(nav) : false;
    if (shell) shell.classList.toggle("solo", !filled);
    const btn = document.querySelector('.topbar [data-act="nav"]');
    if (btn) btn.hidden = !filled;
    if (filled) {
      const cur = nav.querySelector('a[aria-current="page"]');
      // 지금 문서가 처음부터 보이면 그대로 둔다. 아래에 가려 있을 때만 끌어올린다.
      if (cur && cur.offsetTop + cur.offsetHeight > nav.clientHeight - 24) nav.scrollTop = cur.offsetTop - nav.clientHeight / 3;
    }
    const secs = sectionList();
    if (hasTabs() || !secs.length || !("IntersectionObserver" in window)) return;
    const visible = new Map();
    const io = new IntersectionObserver(
      (entries) => {
        for (const en of entries) visible.set(en.target.id, en.isIntersecting);
        const cur = secs.find((s) => visible.get(s.id));
        if (cur) markSection(cur.id);
      },
      { rootMargin: "-20% 0px -70% 0px" }
    );
    secs.forEach((s) => io.observe(s));
  }

  // 좁은 화면에서는 목록 창이 시트로 뜬다 (휴대폰에서는 아래에서, 그보다 넓으면 옆에서).
  function openNavDrawer() {
    const page = currentPage();
    const drawer = el("div", { class: "nav-drawer", role: "dialog", "aria-modal": "true", "aria-label": "이 문서의 목차" });
    const close = el("button", { class: "cap-btn", type: "button", title: "닫기", "aria-label": "닫기" }, icon("EA76"));
    const nav = el("nav", { class: "sitenav in-drawer", "aria-label": "이 문서의 목차" });
    fillNav(nav);
    if (currentSection) nav.querySelectorAll("a[data-sec]").forEach((a) => a.classList.toggle("current", a.dataset.sec === currentSection));
    const sheet = el("div", { class: "sheet" }, el("div", { class: "sheet-head" }, el("span", { text: "목차" }), close), nav);
    drawer.append(sheet);
    const opener = document.activeElement;
    const done = () => {
      drawer.remove();
      document.removeEventListener("keydown", onKey, true);
      if (opener && opener.focus && document.contains(opener)) opener.focus();
    };
    const onKey = (e) => {
      if (e.key === "Escape") {
        e.stopPropagation();
        done();
      }
    };
    drawer.addEventListener("click", (e) => {
      if (e.target === drawer || e.target.closest("a") || e.target.closest("button") === close) done();
    });
    document.addEventListener("keydown", onKey, true);
    document.body.append(drawer);
    const cur = nav.querySelector("a[data-sec].current") || nav.querySelector('a[aria-current="page"]');
    if (cur) cur.scrollIntoView({ block: "center" });
    close.focus();
  }

  function setupCrumbs() {
    const c = document.querySelector(".crumbs[data-auto]");
    if (!c) return;
    const page = currentPage();
    const hub = parentPage(page);
    c.textContent = "";
    c.append(el("a", { href: "index.html", text: DOCS.title }), el("span", { class: "sep", text: "/" }), hub && hub.hub ? el("a", { href: hub.file, text: hub.title }) : el("span", { text: page.section.name }));
  }

  /* ---------- 미리보기 그림: luil이 실제로 그린 PNG, 테마마다 한 장 ---------- */

  function previewSrc(id) {
    return "assets/previews/" + id + "-" + effectiveTheme() + ".png";
  }

  function setupPreviews(root) {
    (root || document).querySelectorAll("img[data-preview]").forEach((img) => {
      const src = previewSrc(img.dataset.preview);
      if (img.getAttribute("src") !== src) img.setAttribute("src", src);
    });
  }

  /* ---------- 컴포넌트 카탈로그 (components.html) ---------- */

  const CARD_KIND = { mode: "의 모드", property: "의 속성" };

  function catalogCard(c, cat) {
    const pv = el("span", { class: "ccard-pv" });
    if (c.preview) pv.append(el("img", { "data-preview": c.id, alt: "", loading: "lazy", decoding: "async", width: 320, height: 180 }));
    else pv.append(el("span", { class: "ccard-none", text: c.types && c.types[0] ? c.types[0] : c.name }));
    const of = c.of && CARD_KIND[c.kind] ? cat.cards.find((x) => x.id === c.of) : null;
    const body = el(
      "span",
      { class: "ccard-body" },
      el("span", { class: "ccard-name" }, c.name, of ? el("span", { class: "ccard-of", text: of.name + CARD_KIND[c.kind] }) : null),
      el("span", { class: "ccard-sum", text: c.summary }),
      c.types && c.types.length ? el("span", { class: "ccard-types" }, c.types.slice(0, 1).map((t) => el("code", { text: t }))) : null
    );
    return el("a", { class: "ccard", href: cardHref(c), "data-id": c.id }, pv, body);
  }

  function setupCatalog() {
    const root = document.querySelector("[data-catalog]");
    const cat = window.LUIL_CATALOG;
    if (!root || !cat) return;
    const input = el("input", { type: "search", id: "catalog-filter", placeholder: "이름이나 형식으로 거르기 (예: 트리, slider)", "aria-label": "컴포넌트 거르기", autocomplete: "off", spellcheck: "false" });
    const count = el("span", { class: "catalog-count", role: "status" });
    const chips = el("div", { class: "chips catalog-chips", role: "group", "aria-label": "분류" });
    const groups = el("div", { class: "catalog-groups", id: "cat-all" });
    const empty = el("p", { class: "catalog-empty", hidden: true }, "맞는 컴포넌트가 없다. 다른 낱말로 거르거나 ", el("button", { type: "button", class: "linklike", text: "설명서 전체에서 찾는다", onclick: () => openPalette(input.value) }), ".");
    root.append(el("div", { class: "catalog-tools" }, el("label", { class: "catalog-filter" }, icon("EA6D"), input), count), chips, groups, empty);

    const text = (c) => norm([c.name, c.summary, (c.types || []).join(" "), (c.aliases || []).join(" ")].join(" "));
    const hay = new Map(cat.cards.map((c) => [c.id, text(c)]));
    const sections = cat.categories
      .map((g) => {
        const cards = cat.cards.filter((c) => c.category === g.id);
        if (!cards.length) return null;
        const grid = el("div", { class: "ccards" }, cards.map((c) => catalogCard(c, cat)));
        const sec = el("section", { class: "catalog-group", id: "cat-" + g.id, "aria-labelledby": "cat-h-" + g.id }, el("h2", { id: "cat-h-" + g.id }, g.name, el("span", { class: "n", text: String(cards.length) })), grid);
        groups.append(sec);
        return { g, cards, sec };
      })
      .filter(Boolean);

    const chipFor = (id, name) => el("a", { class: "chip", href: "#cat-" + (id || "all"), "data-cat": id, text: name });
    chips.append(chipFor("", "전체"), ...sections.map((x) => chipFor(x.g.id, x.g.name)));

    const apply = () => {
      const h = decodeURIComponent(location.hash.slice(1));
      const active = h.startsWith("cat-") && sections.some((x) => "cat-" + x.g.id === h) ? h.slice(4) : "";
      const words = norm(input.value).split(/\s+/).filter(Boolean);
      let shown = 0;
      for (const x of sections) {
        let n = 0;
        for (const a of x.sec.querySelectorAll(".ccard")) {
          const ok = words.every((w) => hay.get(a.dataset.id).includes(w));
          a.hidden = !ok;
          if (ok) n++;
        }
        const on = n > 0 && (!active || active === x.g.id);
        x.sec.hidden = !on;
        if (on) shown += n;
      }
      chips.querySelectorAll(".chip").forEach((c) => c.setAttribute("aria-current", c.dataset.cat === active ? "true" : "false"));
      count.textContent = shown === cat.cards.length ? "컴포넌트 " + shown + "개" : cat.cards.length + "개 중 " + shown + "개";
      empty.hidden = shown > 0;
    };
    // 분류 칩은 주소의 #을 바꾼다. 뒤로 가기가 카탈로그를 떠나도록 기록은 쌓지 않는다.
    chips.addEventListener("click", (e) => {
      const chip = e.target.closest(".chip");
      if (!chip) return;
      e.preventDefault();
      history.replaceState(null, "", chip.dataset.cat ? chip.getAttribute("href") : location.pathname + location.search);
      apply();
    });
    input.addEventListener("input", apply);
    window.addEventListener("hashchange", apply);
    apply();
    setupPreviews(root);
  }

  /* ---------- 가이드 목록 (guides.html) ---------- */

  function setupGuides() {
    const root = document.querySelector("[data-guides]");
    const cat = window.LUIL_CATALOG;
    if (!root || !cat || !cat.guides) return;
    const input = el("input", { type: "search", id: "guides-filter", placeholder: "하려는 일로 거르기 (예: 트리, 정렬, 드래그)", "aria-label": "가이드 거르기", autocomplete: "off", spellcheck: "false" });
    const count = el("span", { class: "catalog-count", role: "status" });
    const chips = el("div", { class: "chips catalog-chips", role: "group", "aria-label": "분류" });
    const groups = el("div", { class: "catalog-groups", id: "cat-all" });
    const empty = el("p", { class: "catalog-empty", hidden: true }, "맞는 가이드가 없다. 다른 낱말로 거르거나 ", el("button", { type: "button", class: "linklike", text: "설명서 전체에서 찾는다", onclick: () => openPalette(input.value) }), ".");
    root.append(el("div", { class: "catalog-tools" }, el("label", { class: "catalog-filter" }, icon("EA6D"), input), count), chips, groups, empty);
    const names = new Map(cat.cards.map((c) => [c.id, c.name]));
    const hay = new Map(cat.guides.map((g) => [g.id, norm([g.title, g.summary, (g.cards || []).map((c) => names.get(c) || c).join(" ")].join(" "))]));
    const sections = cat.categories
      .map((g) => {
        const list = cat.guides.filter((x) => x.category === g.id);
        if (!list.length) return null;
        const ul = el("ul", { class: "hub-list" });
        for (const x of list) ul.append(el("li", { "data-id": x.id }, el("a", { href: "g-" + x.id + ".html" }, el("span", { class: "hub-t", text: x.title }), el("span", { class: "hub-d", text: x.summary }), icon("EA9C"))));
        const sec = el("section", { class: "catalog-group", id: "cat-" + g.id, "aria-labelledby": "cat-h-" + g.id }, el("h2", { id: "cat-h-" + g.id }, g.name, el("span", { class: "n", text: String(list.length) })), ul);
        groups.append(sec);
        return { g, sec };
      })
      .filter(Boolean);
    const chipFor = (id, name) => el("a", { class: "chip", href: "#cat-" + (id || "all"), "data-cat": id, text: name });
    chips.append(chipFor("", "전체"), ...sections.map((x) => chipFor(x.g.id, x.g.name)));
    const apply = () => {
      const h = decodeURIComponent(location.hash.slice(1));
      const active = h.startsWith("cat-") && sections.some((x) => "cat-" + x.g.id === h) ? h.slice(4) : "";
      const words = norm(input.value).split(/\s+/).filter(Boolean);
      let shown = 0;
      for (const x of sections) {
        let n = 0;
        for (const li of x.sec.querySelectorAll("li[data-id]")) {
          const ok = words.every((w) => hay.get(li.dataset.id).includes(w));
          li.hidden = !ok;
          if (ok) n++;
        }
        const on = n > 0 && (!active || active === x.g.id);
        x.sec.hidden = !on;
        if (on) shown += n;
      }
      chips.querySelectorAll(".chip").forEach((c) => c.setAttribute("aria-current", c.dataset.cat === active ? "true" : "false"));
      count.textContent = shown === cat.guides.length ? "가이드 " + shown + "개" : cat.guides.length + "개 중 " + shown + "개";
      empty.hidden = shown > 0;
    };
    chips.addEventListener("click", (e) => {
      const chip = e.target.closest(".chip");
      if (!chip) return;
      e.preventDefault();
      history.replaceState(null, "", chip.dataset.cat ? chip.getAttribute("href") : location.pathname + location.search);
      apply();
    });
    input.addEventListener("input", apply);
    window.addEventListener("hashchange", apply);
    apply();
  }

  /* ---------- 컴포넌트 상세의 탭 (.doc-body[data-tabs]) ----------
   * 절(section.sec) 하나가 탭 한 칸이다. 탭마다 주소(#id)가 있어 링크와 검색 결과가 그 칸을 바로 연다.
   * 스크립트가 돌지 않으면 모든 절이 차례로 보인다.
   */

  function setupDetailTabs() {
    const body = document.querySelector(".doc-body[data-tabs]");
    if (!body) return;
    const panes = sectionList();
    if (!panes.length) return;
    const bar = el("div", { class: "dtabs", role: "tablist", "aria-label": "이 컴포넌트의 문서" });
    const tabs = panes.map((s) => {
      const a = el("a", { href: "#" + s.id, role: "tab", id: "dtab-" + s.id, "aria-controls": s.id, text: sectionTitle(s) });
      s.setAttribute("role", "tabpanel");
      s.setAttribute("aria-labelledby", a.id);
      s.classList.add("pane");
      return a;
    });
    bar.append(...tabs);
    body.before(bar);
    body.classList.add("tabbed");

    const route = (initial) => {
      const id = decodeURIComponent(location.hash.slice(1));
      let target = id ? document.getElementById(id) : null;
      let pane = target ? target.closest("section.sec.pane") : null;
      if (!pane) {
        pane = panes[0];
        target = null;
      }
      panes.forEach((p) => p.classList.toggle("on", p === pane));
      tabs.forEach((a, i) => {
        const on = panes[i] === pane;
        a.setAttribute("aria-selected", on ? "true" : "false");
        a.tabIndex = on ? 0 : -1;
        if (on && bar.scrollWidth > bar.clientWidth) bar.scrollLeft = a.offsetLeft - (bar.clientWidth - a.offsetWidth) / 2;
      });
      if (target && target !== pane) target.scrollIntoView();
      else if (!initial) {
        // 탭 바가 위에 붙어 있을 만큼 내려와 있었으면 새 칸의 처음으로 올린다
        const stuck = parseFloat(getComputedStyle(bar).top) || 0;
        if (bar.getBoundingClientRect().top <= stuck + 1) window.scrollTo(0, window.scrollY + body.getBoundingClientRect().top - stuck - bar.offsetHeight);
      }
    };
    const go = (i) => {
      history.replaceState(null, "", "#" + panes[i].id);
      route(false);
    };
    tabs.forEach((a, i) => {
      a.addEventListener("click", (e) => {
        e.preventDefault();
        go(i);
      });
      a.addEventListener("keydown", (e) => {
        const k = e.key === "ArrowRight" ? i + 1 : e.key === "ArrowLeft" ? i - 1 : e.key === "Home" ? 0 : e.key === "End" ? tabs.length - 1 : -1;
        if (k < 0 || k >= tabs.length || k === i) return;
        e.preventDefault();
        go(k);
        tabs[k].focus();
      });
    });
    window.addEventListener("hashchange", () => route(false));
    route(true);
  }

  /* ---------- 코드 ---------- */

  const GAP = /^\s*⋯(?:@(\d+))?\s*$/;

  function escapeHtml(s) {
    return s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
  }

  // 강조한 HTML을 줄로 자른다. 줄을 넘는 span은 줄 끝에서 닫고 다음 줄에서 다시 연다.
  function splitHighlighted(html) {
    const lines = [];
    const stack = [];
    let cur = "";
    const re = /(<span[^>]*>)|(<\/span>)|(\n)|([^<\n]+)|(<)/g;
    let m;
    while ((m = re.exec(html))) {
      if (m[1]) {
        stack.push(m[1]);
        cur += m[1];
      } else if (m[2]) {
        stack.pop();
        cur += m[2];
      } else if (m[3]) {
        cur += "</span>".repeat(stack.length);
        lines.push(cur);
        cur = stack.join("");
      } else cur += m[0];
    }
    cur += "</span>".repeat(stack.length);
    lines.push(cur);
    return lines;
  }

  function dedent(text) {
    const lines = text.replace(/\r\n?/g, "\n").replace(/^\n+/, "").replace(/\s+$/, "").split("\n");
    let min = Infinity;
    for (const l of lines) {
      if (!l.trim()) continue;
      const ind = l.match(/^[ \t]*/)[0].length;
      if (ind < min) min = ind;
    }
    if (!isFinite(min) || min === 0) return lines;
    return lines.map((l) => l.slice(Math.min(min, l.match(/^[ \t]*/)[0].length)));
  }

  // highlight.js의 기본 묶음에 없는 언어(cmake·powershell)는 처음 만날 때 같은 판의 언어 파일을 불러오고,
  // 그 언어로 된 상자만 줄을 그대로 둔 채 다시 칠한다. 불러오지 못하면 강조 없이 둔다.
  const codeSource = new WeakMap();
  const langWait = new Map();
  function needLanguage(lang, box) {
    if (!/^[a-z0-9-]+$/.test(lang)) return;
    if (langWait.has(lang)) {
      const waiting = langWait.get(lang);
      if (waiting) waiting.push(box);
      return;
    }
    langWait.set(lang, [box]);
    const s = document.createElement("script");
    s.src = "https://cdnjs.cloudflare.com/ajax/libs/highlight.js/11.9.0/languages/" + lang + ".min.js";
    s.onload = () => {
      const boxes = langWait.get(lang) || [];
      langWait.set(lang, null);
      if (window.hljs && window.hljs.getLanguage(lang)) boxes.forEach(rehighlight);
    };
    s.onerror = () => langWait.set(lang, null);
    document.head.append(s);
  }

  function rehighlight(box) {
    const info = codeSource.get(box);
    if (!info) return;
    let html;
    try {
      html = window.hljs.highlight(info.plain, { language: info.lang, ignoreIllegals: true }).value;
    } catch (e) {
      return;
    }
    const hl = splitHighlighted(html);
    const rows = box.querySelectorAll("pre .ln:not(.gap) .lc");
    let r = 0;
    info.gapInfo.forEach((g, i) => {
      if (g) return;
      const lc = rows[r++];
      if (lc) lc.innerHTML = hl[i] || " ";
    });
  }

  function renderCode(box) {
    if (box.dataset.rendered) return;
    box.dataset.rendered = "1";
    const src = box.querySelector('script[type="text/plain"]');
    const raw = src ? src.textContent : box.textContent;
    const lines = dedent(raw);
    const lang = box.dataset.lang || "cpp";
    const start = Number(box.dataset.start || 1);

    // 생략 줄(⋯@N)은 강조기의 상태를 깨지 않도록 주석으로 바꿔 넘긴다.
    const gapInfo = lines.map((l) => {
      const m = l.match(GAP);
      return m ? { next: m[1] ? Number(m[1]) : null } : null;
    });
    const commentFor = lang === "cmake" || lang === "powershell" || lang === "bash" || lang === "python" ? "# ⋯" : "// ⋯";
    const plain = lines.map((l, i) => (gapInfo[i] ? commentFor : l)).join("\n");
    let html;
    if (window.hljs && lang !== "text" && window.hljs.getLanguage(lang)) {
      try {
        html = window.hljs.highlight(plain, { language: lang, ignoreIllegals: true }).value;
      } catch (e) {
        html = escapeHtml(plain);
      }
    } else {
      html = escapeHtml(plain);
      if (window.hljs && lang !== "text") needLanguage(lang, box);
    }
    codeSource.set(box, { plain, gapInfo, lang });
    const hl = splitHighlighted(html);

    const code = el("code");
    let n = start;
    let last = start;
    for (let i = 0; i < lines.length; i++) {
      if (gapInfo[i]) {
        code.append(el("span", { class: "ln gap", "aria-hidden": "true" }, el("span", { class: "lc", text: "    " + (box.dataset.gapText || "생략") })));
        if (gapInfo[i].next) n = gapInfo[i].next;
        continue;
      }
      const row = el("span", { class: "ln", "data-n": String(n) });
      const lc = el("span", { class: "lc" });
      lc.innerHTML = hl[i] || " ";
      row.append(lc);
      code.append(row);
      last = n;
      n++;
    }
    const pre = el("pre", { tabindex: "0" }, code);

    const path = box.dataset.path;
    const head = el("div", { class: "code-head" });
    head.append(icon(path ? "EAE9" : "EAC4"));
    if (path) {
      const label = box.dataset.label || path + (box.dataset.start ? ":" + start : "");
      if (box.dataset.nolink != null) head.append(el("span", { class: "path" }, el("bdi", { text: label })));
      else
        head.append(
          el("a", { class: "path", href: sourceUrl(path, box.dataset.start ? start : 0, box.dataset.start ? last : 0), target: "_blank", rel: "noopener", title: "GitHub에서 원본 보기 (" + COURSE.commitShort + ")" }, el("bdi", { text: label }))
        );
    } else head.append(el("span", { class: "path" }, el("bdi", { text: box.dataset.label || lang })));
    const tools = el("div", { class: "tools" });
    // tools/check_samples.py가 공개 헤더에 대고 컴파일해 본 예제다
    if (box.dataset.compile) tools.append(el("span", { class: "compiled", title: "tools/check_samples.py가 기준 커밋의 공개 헤더에 대고 컴파일해 확인한 예제 (-fsyntax-only)" }, icon("EAB2"), el("span", { text: "컴파일 확인" })));
    const copy = el("button", { type: "button", title: "코드 복사" }, icon("EBCC"), el("span", { text: "복사" }));
    copy.addEventListener("click", () => {
      const text = lines.map((l, i) => (gapInfo[i] ? "// ..." : l)).join("\n");
      const ok = () => {
        copy.lastChild.textContent = "복사했습니다";
        setTimeout(() => (copy.lastChild.textContent = "복사"), 1600);
      };
      const fallback = () => {
        const range = document.createRange();
        range.selectNodeContents(code);
        const sel = window.getSelection();
        sel.removeAllRanges();
        sel.addRange(range);
        copy.lastChild.textContent = "선택했습니다 — Ctrl+C";
        setTimeout(() => (copy.lastChild.textContent = "복사"), 2400);
      };
      try {
        navigator.clipboard.writeText(text).then(ok, fallback);
      } catch (e) {
        fallback();
      }
    });
    tools.append(copy);
    head.append(tools);

    if (src) src.remove();
    box.textContent = "";
    box.append(head, pre);
  }

  function parseLines(spec) {
    const out = new Set();
    if (!spec) return out;
    for (const part of String(spec).split(",")) {
      const [a, b] = part.split("-").map((x) => Number(x.trim()));
      if (!a) continue;
      for (let i = a; i <= (b || a); i++) out.add(i);
    }
    return out;
  }

  function highlightLines(box, spec, scroll) {
    const set = parseLines(spec);
    let first = null;
    box.querySelectorAll(".ln[data-n]").forEach((ln) => {
      const on = set.has(Number(ln.dataset.n));
      ln.classList.toggle("hi", on);
      if (on && !first) first = ln;
    });
    box.classList.toggle("focusing", set.size > 0);
    if (scroll && first) {
      const pre = box.querySelector("pre");
      if (pre && pre.scrollHeight > pre.clientHeight + 4) {
        const top = first.offsetTop - pre.clientHeight * 0.25;
        pre.scrollTo({ top: Math.max(0, top), behavior: reduced() ? "auto" : "smooth" });
      }
    }
  }

  /* ---------- 코드 읽기 ---------- */

  function setupWalk(walk) {
    const box = walk.querySelector(".code");
    const srcList = walk.querySelector(".walk-steps-src");
    if (!box || !srcList) return;
    renderCode(box);
    const steps = Array.from(srcList.children).map((li) => ({ lines: li.dataset.lines, title: li.dataset.title || "", html: li.innerHTML }));
    srcList.remove();
    if (!steps.length) return;

    const panel = el("div", { class: "walk-panel" });
    const dots = el("div", { class: "dots", role: "tablist", "aria-label": "해설 단계" });
    const prev = el("button", { class: "btn sm ghost", type: "button", title: "이전 단계" }, icon("EAB5"));
    const next = el("button", { class: "btn sm soft", type: "button", title: "다음 단계" }, el("span", { text: "다음" }), icon("EAB6"));
    const bar = el("div", { class: "walk-bar" }, el("span", { text: "읽는 순서" }), dots, el("div", { class: "nav" }, prev, next));
    const body = el("div", { class: "walk-step", "aria-live": "polite" });
    panel.append(bar, body);
    walk.append(panel);

    let i = 0;
    const show = (k, scroll) => {
      i = Math.max(0, Math.min(steps.length - 1, k));
      const s = steps[i];
      body.innerHTML = "";
      const where = s.lines ? s.lines.replace(/-/g, "–").replace(/,/g, ", ") + "행" : "";
      body.append(el("div", { class: "where", text: (i + 1) + " / " + steps.length + (where ? " · " + where : "") }));
      if (s.title) body.append(el("h4", { text: s.title }));
      const p = el("div");
      p.innerHTML = s.html;
      body.append(p);
      highlightLines(box, s.lines, scroll);
      dots.querySelectorAll("button").forEach((b, j) => b.setAttribute("aria-current", j === i ? "step" : "false"));
      prev.disabled = i === 0;
      next.disabled = i === steps.length - 1;
    };
    steps.forEach((s, j) => {
      dots.append(el("button", { type: "button", role: "tab", text: String(j + 1), title: s.title || "단계 " + (j + 1), onclick: () => show(j, true) }));
    });
    prev.addEventListener("click", () => show(i - 1, true));
    next.addEventListener("click", () => show(i + 1, true));
    show(0, false);
  }

  /* ---------- 탭 ---------- */

  function setupTabs() {
    document.querySelectorAll(".tabs").forEach((tabs, ti) => {
      const panels = Array.from(tabs.querySelectorAll(":scope > [data-tab]"));
      if (!panels.length) return;
      const list = el("div", { class: "tablist", role: "tablist" });
      const buttons = panels.map((p, i) => {
        const id = "tab-" + ti + "-" + i;
        p.id = p.id || id + "-panel";
        p.setAttribute("role", "tabpanel");
        p.setAttribute("aria-labelledby", id);
        const b = el("button", { type: "button", role: "tab", id, "aria-controls": p.id, text: p.dataset.tab });
        b.addEventListener("click", () => select(i));
        b.addEventListener("keydown", (e) => {
          if (e.key === "ArrowRight" || e.key === "ArrowLeft") {
            e.preventDefault();
            const k = (i + (e.key === "ArrowRight" ? 1 : panels.length - 1)) % panels.length;
            select(k);
            buttons[k].focus();
          }
        });
        list.append(b);
        return b;
      });
      const select = (k) => {
        panels.forEach((p, i) => (p.hidden = i !== k));
        buttons.forEach((b, i) => {
          b.setAttribute("aria-selected", i === k ? "true" : "false");
          b.tabIndex = i === k ? 0 : -1;
        });
        tabs.dispatchEvent(new CustomEvent("tabchange", { detail: { index: k } }));
      };
      tabs.prepend(list);
      select(Number(tabs.dataset.initial || 0));
    });
  }

  /* ---------- 용어 툴팁 ---------- */

  let termPop = null;
  function showTerm(t) {
    hideTerm();
    const tip = t.dataset.tip;
    if (!tip) return;
    termPop = el("div", { class: "term-pop", role: "tooltip" });
    if (t.dataset.term) termPop.append(el("b", { text: t.dataset.term }));
    termPop.append(el("span", { text: tip }));
    document.body.append(termPop);
    const r = t.getBoundingClientRect();
    const pr = termPop.getBoundingClientRect();
    let left = r.left + window.scrollX + r.width / 2 - pr.width / 2;
    left = Math.max(window.scrollX + 12, Math.min(left, window.scrollX + document.documentElement.clientWidth - pr.width - 12));
    let top = r.bottom + window.scrollY + 8;
    if (r.bottom + pr.height + 16 > window.innerHeight && r.top > pr.height + 16) top = r.top + window.scrollY - pr.height - 8;
    termPop.style.left = left + "px";
    termPop.style.top = top + "px";
  }
  function hideTerm() {
    if (termPop) termPop.remove();
    termPop = null;
  }
  function setupTerms() {
    document.querySelectorAll(".term").forEach((t) => {
      t.tabIndex = 0;
      t.setAttribute("aria-describedby", "");
      t.addEventListener("mouseenter", () => showTerm(t));
      t.addEventListener("mouseleave", hideTerm);
      t.addEventListener("focus", () => showTerm(t));
      t.addEventListener("blur", hideTerm);
      t.addEventListener("click", (e) => {
        e.preventDefault();
        if (termPop) hideTerm();
        else showTerm(t);
      });
    });
    window.addEventListener("scroll", hideTerm, { passive: true });
  }

  /* ---------- 실습 창 틀 ---------- */

  function setupWindows() {
    document.querySelectorAll(".lw[data-title]").forEach((w) => {
      if (w.querySelector(":scope > .lw-cap")) return;
      const cap = el("div", { class: "lw-cap" });
      cap.append(icon(w.dataset.icon || "EB7F", "mark"), el("span", { class: "lw-title", text: w.dataset.title }));
      if (w.dataset.surface) cap.append(el("span", { class: "lw-surface", text: w.dataset.surface }));
      const tools = el("div", { class: "lw-tools" });
      if (w.hasAttribute("data-reset")) {
        tools.append(el("button", { type: "button", title: "처음 상태로", onclick: () => w.dispatchEvent(new CustomEvent("lw-reset")) }, icon("EAD2")));
      }
      if (w.requestFullscreen) {
        tools.append(
          el("button", {
            type: "button",
            title: "이 실험만 크게 보기",
            onclick: () => {
              if (document.fullscreenElement === w) document.exitFullscreen().catch(() => {});
              else w.requestFullscreen().catch(() => {});
            },
          }, icon("EB4C"))
        );
      }
      cap.append(tools);
      w.prepend(cap);
    });
  }

  /* ---------- 앞뒤 문서 ---------- */

  function setupPager() {
    const pager = document.querySelector(".pager[data-auto]");
    if (!pager) return;
    const page = currentPage();
    // 컴포넌트 상세는 카탈로그에서 들어오는 화면이라 읽는 차례에 넣지 않는다
    const order = ALL_PAGES.filter((p) => p.section.id !== "c" && p.section.id !== "g");
    const i = order.findIndex((p) => p.id === page.id);
    if (i < 0) return;
    const prev = order[i - 1];
    const next = order[i + 1];
    pager.textContent = "";
    pager.append(
      prev ? el("a", { class: "prev", href: prev.file }, el("span", { class: "dir" }, icon("EA9B"), "이전 문서"), el("span", { class: "ttl", text: prev.title })) : el("span"),
      next ? el("a", { class: "next", href: next.file }, el("span", { class: "dir" }, "다음 문서", icon("EA9C")), el("span", { class: "ttl", text: next.title })) : el("span")
    );
  }

  function setupFooter() {
    const foot = document.querySelector("footer.site-foot");
    if (!foot || foot.dataset.filled) return;
    foot.dataset.filled = "1";
    foot.innerHTML = "";
    const inner = el("div", { class: "inner" });
    inner.append(
      el(
        "div",
        null,
        el("div", null, "luil 설명서 — C++20 UI 프레임워크 luil의 사용 설명서. 코드 발췌와 줄 번호는 ", el("a", { href: DOCS.repo + "/tree/" + DOCS.commit, target: "_blank", rel: "noopener", text: "main " + DOCS.commitShort }), " (" + DOCS.commitDate + ") 기준입니다."),
        el("div", null, "luil 소스와 문서는 MIT 라이선스입니다. 아이콘은 Microsoft의 Codicons(CC BY 4.0)를 이 설명서에 쓰는 글리프만 남겨 실었습니다.")
      ),
      el("div", null, el("a", { href: DOCS.repo, target: "_blank", rel: "noopener", text: "github.com/yuldK/luil" }))
    );
    foot.append(inner);
  }
  /* ---------- 흐름도: 세 스레드를 가로지르는 이벤트 ----------
   *
   * 넓은 화면에서는 스레드가 가로 띠(시간은 왼쪽 → 오른쪽), 좁은 화면에서는 세로 칸
   * (시간은 위 → 아래)이다. viewBox를 그릇의 실제 폭으로 잡아 글자가 줄지 않는다.
   * hop(a, b)이 점 하나를 a에서 b로 옮기고 Promise를 돌려주므로 장면을 async로 짠다.
   */
  function flow(container, model) {
    const api = { gen: 0, speed: 1, horizontal: true };
    let nodes = {};
    let root = null;
    let layer = null;
    let lastW = 0;

    const lanesIndex = {};
    model.lanes.forEach((l, i) => (lanesIndex[l.id] = i));

    function clip(cx, cy, tx, ty, w, h) {
      // (cx,cy)에서 (tx,ty)로 가는 선이 (cx,cy) 중심의 w×h 상자를 나가는 점
      const dx = tx - cx;
      const dy = ty - cy;
      if (!dx && !dy) return [cx, cy];
      const sx = dx ? w / 2 / Math.abs(dx) : Infinity;
      const sy = dy ? h / 2 / Math.abs(dy) : Infinity;
      const s = Math.min(sx, sy);
      return [cx + dx * s, cy + dy * s];
    }

    function render() {
      const W = Math.max(300, Math.round(container.clientWidth || 720));
      lastW = W;
      const labelW = 118;
      const horizontal = (W - labelW - 8) / model.cols >= (model.minCol || 98);
      api.horizontal = horizontal;
      nodes = {};
      const markerId = "fa-" + Math.random().toString(36).slice(2, 8);
      let H;
      const geo = {};
      const L = model.lanes.length;
      if (horizontal) {
        const laneH = model.laneH || 92;
        const colW = (W - labelW - 8) / model.cols;
        H = L * laneH + 4;
        model.lanes.forEach((ln, i) => (geo["lane:" + ln.id] = { x: 0, y: 2 + i * laneH, w: W, h: laneH - 4 }));
        for (const s of model.stations) {
          const i = lanesIndex[s.lane];
          geo[s.id] = { cx: labelW + colW * (s.col + 0.5), cy: 2 + i * laneH + (laneH - 4) / 2, w: Math.min(colW - 12, 132), h: 50 };
        }
      } else {
        const headH = 46;
        const rowH = model.rowH || 68;
        const laneW = W / L;
        H = headH + model.cols * rowH + 10;
        model.lanes.forEach((ln, i) => (geo["lane:" + ln.id] = { x: i * laneW + 1, y: 0, w: laneW - 2, h: H }));
        for (const s of model.stations) {
          const i = lanesIndex[s.lane];
          geo[s.id] = { cx: (i + 0.5) * laneW, cy: headH + s.col * rowH + rowH / 2, w: laneW - 14, h: 48 };
        }
      }

      const s = svg("svg", { viewBox: `0 0 ${W} ${H}`, width: W, height: H, role: "img", "aria-label": model.label || "스레드 사이의 흐름" });
      s.append(
        svg("defs", null,
          svg("marker", { id: markerId, viewBox: "0 0 10 10", refX: "9", refY: "5", markerWidth: "9", markerHeight: "9", markerUnits: "userSpaceOnUse", orient: "auto-start-reverse" },
            svg("path", { d: "M0,0 L10,5 L0,10 z", class: "d-arrowhead" })))
      );
      // 띠
      model.lanes.forEach((ln) => {
        const g = geo["lane:" + ln.id];
        s.append(svg("rect", { x: g.x, y: g.y, width: g.w, height: g.h, rx: 4, class: "d-lane " + ln.id }));
        if (horizontal) {
          s.append(svg("circle", { cx: 16, cy: g.y + 22, r: 4, class: "d-dot " + ln.id }));
          s.append(svg("text", { x: 26, y: g.y + 26, class: "d-text b", text: ln.name }));
          if (ln.sub) s.append(svg("text", { x: 14, y: g.y + 46, class: "d-text sm dim", text: ln.sub }));
          if (ln.sub2) s.append(svg("text", { x: 14, y: g.y + 62, class: "d-text sm dim", text: ln.sub2 }));
        } else {
          s.append(svg("circle", { cx: g.x + g.w / 2 - textWidthGuess(ln.short || ln.name) / 2 - 8, cy: 19, r: 4, class: "d-dot " + ln.id }));
          s.append(svg("text", { x: g.x + g.w / 2 + 4, y: 23, "text-anchor": "middle", class: "d-text b", text: ln.short || ln.name }));
        }
      });
      // 선
      const edgeLayer = svg("g");
      s.append(edgeLayer);
      for (const e of model.edges || []) {
        const a = geo[e.from];
        const b = geo[e.to];
        if (!a || !b) continue;
        const [x1, y1] = clip(a.cx, a.cy, b.cx, b.cy, a.w + 6, a.h + 6);
        const [x2, y2] = clip(b.cx, b.cy, a.cx, a.cy, b.w + 8, b.h + 8);
        edgeLayer.append(svg("line", { x1, y1, x2, y2, class: "d-line" + (e.dash ? " dash" : ""), "marker-end": `url(#${markerId})` }));
        if (e.label && horizontal) {
          const mx = (x1 + x2) / 2;
          const my = (y1 + y2) / 2;
          const vertical = Math.abs(y2 - y1) > Math.abs(x2 - x1);
          edgeLayer.append(svg("text", { x: vertical ? mx + 6 : mx, y: vertical ? my + 4 : my - 6, "text-anchor": vertical ? "start" : "middle", class: "d-text mono faint d-halo", text: e.label }));
        }
      }
      // 정거장
      for (const st of model.stations) {
        const g = geo[st.id];
        const grp = svg("g", { class: "d-station " + st.lane, "data-id": st.id });
        grp.append(svg("rect", { x: g.cx - g.w / 2, y: g.cy - g.h / 2, width: g.w, height: g.h, rx: 4, class: "d-box" }));
        grp.append(svg("text", { x: g.cx, y: g.cy - (st.sub ? 3 : -4), "text-anchor": "middle", class: "d-text b", text: st.title }));
        if (st.sub) grp.append(svg("text", { x: g.cx, y: g.cy + 14, "text-anchor": "middle", class: "d-text mono dim", text: st.sub }));
        s.append(grp);
        nodes[st.id] = { g: grp, geo: g };
      }
      layer = svg("g");
      s.append(layer);
      container.textContent = "";
      container.append(s);
      root = s;
      fitStationText();
    }

    // 상자보다 긴 글은 글자 폭을 눌러 상자 안에 맞춘다 (좁은 화면의 긴 타입 이름).
    function fitStationText() {
      for (const n of Object.values(nodes)) {
        const max = n.geo.w - 10;
        n.g.querySelectorAll("text").forEach((t) => {
          try {
            if (t.getComputedTextLength() > max) {
              t.setAttribute("textLength", max);
              t.setAttribute("lengthAdjust", "spacingAndGlyphs");
            }
          } catch (e) {
            /* 아직 그려지지 않았으면 건너뛴다 */
          }
        });
      }
    }

    function textWidthGuess(t) {
      return String(t).length * 7.2;
    }

    api.render = render;

    api.mark = (id, on) => {
      const n = nodes[id];
      if (n) n.g.classList.toggle("on", on !== false);
    };

    api.clear = () => {
      Object.values(nodes).forEach((n) => n.g.classList.remove("on", "done"));
      if (layer) layer.textContent = "";
    };

    api.reset = () => {
      api.gen++;
      api.clear();
    };

    api.hop = (from, to, opts) => {
      opts = opts || {};
      const gen = api.gen;
      const a = nodes[from];
      const b = nodes[to];
      if (!a || !b || !layer) return Promise.resolve(false);
      api.mark(from, true);
      const base = (opts.ms || 620) / api.speed;
      if (reduced()) {
        return new Promise((res) => {
          setTimeout(() => {
            if (gen !== api.gen) return res(false);
            a.g.classList.remove("on");
            a.g.classList.add("done");
            api.mark(to, true);
            res(true);
          }, Math.min(420, base));
        });
      }
      const dot = svg("circle", { r: 6, cx: a.geo.cx, cy: a.geo.cy, class: "d-flow-dot " + (opts.kind || "accent") });
      layer.append(dot);
      return new Promise((res) => {
        const t0 = performance.now();
        const step = (t) => {
          if (gen !== api.gen) {
            dot.remove();
            return res(false);
          }
          // 화면 크기가 바뀌어 다시 그렸으면 새 자리를 따른다.
          const A = nodes[from].geo;
          const B = nodes[to].geo;
          const k = Math.min(1, (t - t0) / base);
          const e = k < 0.5 ? 2 * k * k : 1 - Math.pow(-2 * k + 2, 2) / 2;
          dot.setAttribute("cx", A.cx + (B.cx - A.cx) * e);
          dot.setAttribute("cy", A.cy + (B.cy - A.cy) * e);
          if (k < 1) requestAnimationFrame(step);
          else {
            dot.remove();
            const na = nodes[from];
            if (na && !opts.keep) {
              na.g.classList.remove("on");
              na.g.classList.add("done");
            }
            api.mark(to, true);
            res(true);
          }
        };
        requestAnimationFrame(step);
      });
    };

    api.wait = (ms) => {
      const gen = api.gen;
      return new Promise((res) => setTimeout(() => res(gen === api.gen), ms / api.speed));
    };

    render();
    if ("ResizeObserver" in window) {
      const ro = new ResizeObserver(() => {
        const W = Math.round(container.clientWidth);
        if (W && Math.abs(W - lastW) > 6) {
          const marked = Object.entries(nodes).filter(([, n]) => n.g.classList.contains("on")).map(([id]) => id);
          const doneIds = Object.entries(nodes).filter(([, n]) => n.g.classList.contains("done")).map(([id]) => id);
          const savedLayer = layer ? Array.from(layer.childNodes) : [];
          render();
          marked.forEach((id) => api.mark(id, true));
          doneIds.forEach((id) => nodes[id] && nodes[id].g.classList.add("done"));
          savedLayer.forEach((n) => layer.append(n));
        }
      });
      ro.observe(container);
    }
    return api;
  }

  /* ---------- 시작 ---------- */

  function boot() {
    buildRail();
    buildTopbar();
    setupSearchKeys();
    setupCrumbs();
    setupDetailTabs();
    setupSitenav();
    setupCatalog();
    setupGuides();
    setupPreviews();
    onTheme(() => setupPreviews());
    document.querySelectorAll(".walk").forEach(setupWalk);
    document.querySelectorAll(".code").forEach(renderCode);
    setupTabs();
    setupTerms();
    setupWindows();
    setupPager();
    setupFooter();
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape") hideTerm();
    });
  }

  window.LU = { DOCS, COURSE, PAGES: ALL_PAGES, openSearch: openPalette, effectiveTheme, apiSlugs, el, svg, icon, cssVar, onTheme, reduced, store, sourceUrl, highlightLines, renderCode, escapeHtml, pad2, flow };

  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", boot);
  else boot();
})();
