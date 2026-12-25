#pragma once

#include "luil/ui/font_scale.h"

// 라이브러리 공개 API 전체를 한 번에 들이는 umbrella header다.
// 빌드 시간을 아끼려면 필요한 header만 골라 include해도 된다 —
// 어느 쪽이든 경로는 항상 `luil/` 접두로 시작한다.

#include "luil/version.h"
#include "luil/ui/pager_element.h"
#include "luil/ui/video_element.h"
#include "luil/ui/time_picker_element.h"
#include "luil/ui/dock_element.h"
#include "luil/net/websocket_client.h"
#include "luil/win32/media_player.h"
#include "luil/win32/video_frame_player.h"
#include "luil/text/srt.h"

// 스레드 경계 채널이다.
#include "luil/messaging/channel.h"
#include "luil/messaging/envelope.h"
#include "luil/messaging/latest_slot.h"

// 도메인 무관 텍스트 규칙이다 (UTF-8 순회, 한 줄 편집 상태 기계).
#include "luil/text/case_fold.h"
#include "luil/text/font_style.h"
#include "luil/text/fonts.h"
#include "luil/text/grapheme.h"
#include "luil/text/line_break.h"
#include "luil/text/string_table.h"
#include "luil/text/text_change.h"
#include "luil/text/text_edit.h"
#include "luil/text/text_format.h"
#include "luil/text/utf8_text.h"

// 색·글꼴 선호 값과 팔레트 합성이다.
#include "luil/theme/appearance.h"
#include "luil/theme/ui_style.h"
#include "luil/theme/ui_theme.h"

// view 무관 UI element 계층이다.
#include "luil/ui/accessibility.h"
#include "luil/ui/app_bar_element.h"
#include "luil/ui/app_message.h"
#include "luil/ui/badge_element.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/button_element.h"
#include "luil/ui/calendar_date.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/caption_metrics.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/clipboard_image.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/color_space.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/command_palette.h"
#include "luil/ui/commands.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/field_popup.h"
#include "luil/ui/glyph_element.h"
#include "luil/ui/grid_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/grouped_list_element.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_element.h"
#include "luil/ui/image_encode.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/ink.h"
#include "luil/ui/ink_canvas_element.h"
#include "luil/ui/item_model.h"
#include "luil/ui/label_element.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/layout_metrics.h"
#include "luil/ui/list_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/message_box.h"
#include "luil/ui/modal_host_element.h"
#include "luil/ui/number_input.h"
#include "luil/ui/page_transition.h"
#include "luil/ui/page_transition_element.h"
#include "luil/ui/palette_scope_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/progress_element.h"
#include "luil/ui/rating_element.h"
#include "luil/ui/rich_text.h"
#include "luil/ui/rich_text_commands.h"
#include "luil/ui/root_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/scroll_view_element.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/selection_model.h"
#include "luil/ui/severity.h"
#include "luil/ui/sheet_host_element.h"
#include "luil/ui/sidebar_element.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/spinner_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/split_handle_element.h"
#include "luil/ui/spring.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/strip_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/syntax_highlighter.h"
#include "luil/ui/table_element.h"
#include "luil/ui/teaching_tip_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/text_block.h"
#include "luil/ui/text_document.h"
#include "luil/ui/text_input_options.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/text_layout.h"
#include "luil/ui/text_layout_face.h"
#include "luil/ui/theme_picker_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/transition.h"
#include "luil/ui/ui_cursor.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_element_id.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_image.h"
#include "luil/ui/ui_inspect.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/undo_commands.h"
#include "luil/ui/undo_stack.h"
#include "luil/ui/ui_platform.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"
#include "luil/ui/webview_element.h"
#include "luil/ui/wrap_element.h"
#include "luil/ui/zoom_view_element.h"

// 플랫폼을 가리지 않는 앱 계약이다 (스레드 조립, frame, 렌더러 정책, 웹뷰 값).
#include "luil/app/app_delegate.h"
#include "luil/app/app_host.h"
#include "luil/app/window_values.h"
#include "luil/app/ui_popup.h"
#include "luil/app/ui_window.h"
#include "luil/app/docked_surface.h"
#include "luil/app/device_request.h"
#include "luil/app/background_work.h"
#include "luil/app/ui_frame.h"
#include "luil/app/color_picker_popup.h"
#include "luil/app/date_picker_popup.h"
#include "luil/app/file_dialog.h"
#include "luil/app/file_watcher.h"
#include "luil/app/frame_render.h"
#include "luil/app/menu_popup.h"
#include "luil/app/notification.h"
#include "luil/app/platform_services.h"
#include "luil/app/renderer_policy.h"
#include "luil/app/secret_store.h"
#include "luil/app/taskbar.h"
#include "luil/app/tray_icon.h"
#include "luil/app/global_hotkey.h"
#include "luil/app/webview.h"
#include "luil/app/window_delegate.h"

// Win32 platform 조립이다 (창 실행).
// app_host·renderer_policy·webview는 옛 경로의 헤더다 (luil/win32/app_host.h).
#include "luil/win32/app_host.h"
#include "luil/win32/drop_data.h"
#include "luil/win32/renderer_policy.h"
#include "luil/win32/webview.h"
#include "luil/win32/win32_window.h"

// Android platform 조립이다 (GameActivity 앱 실행).
// 선언만 담은 헤더라 다른 플랫폼에서 include해도 컴파일된다.
#include "luil/android/android_app.h"

// macOS platform 조립이다 (AppKit 앱 실행).
// 선언만 담은 헤더라 다른 플랫폼에서 include해도 컴파일된다. 부르면 macOS에서만 링크된다.
//  - 이 헤더의 선언은 아직 옛 이름(`luil::win32`)을 쓴다. 우산 헤더를 들인 소비자가 자기 것이 아닌 줄에서 경고를 받지 않도록
//    이 include에서만 옛 이름의 표시를 끈다. 그 선언이 새 이름을 쓰면 이 막음도 함께 지운다.
#if defined(__clang__)
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
    #pragma warning(push)
    #pragma warning(disable : 4996)
#endif
#include "luil/macos/macos_app.h"
#if defined(__clang__)
    #pragma clang diagnostic pop
#elif defined(_MSC_VER)
    #pragma warning(pop)
#endif

// iOS platform 조립이다 (UIKit 앱 실행).
// 선언만 담은 헤더라 다른 플랫폼에서 include해도 컴파일된다. 부르면 iOS에서만 링크된다.
#include "luil/ios/ios_app.h"

// HTTP 요청·답이다 (값과 몸 판정, 그리고 WinHTTP 위의 비동기 client).
#include "luil/net/http_body.h"
#include "luil/net/http_client.h"
#include "luil/net/http_media_type.h"
#include "luil/net/http_message.h"
#include "luil/net/smb_client.h"
