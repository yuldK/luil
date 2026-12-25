#include "luil/android/android_app.h"

#include "android/android_clipboard.h"
#include "android/android_fonts.h"
#include "android/android_input.h"
#include "android/android_settings.h"
#include "android/android_system_theme.h"
#include "android/android_text_input.h"
#include "android/android_window_control.h"
#include "android/cpu_skia_renderer.h"
#include "android/device_request.h"
#include "android/java_vm.h"
#include "android/main_thread.h"
#include "android/popup_dismiss_answer.h"
#include "android/runtime_failure_queue.h"
#include "android/vulkan_device.h"
#include "android/vulkan_skia_renderer.h"
#include "host/app_call_guard.h"
#include "host/file_dialog_gate.h"
#include "host/focus_request_tracker.h"
#include "host/font_registry.h"
#include "host/frame_state.h"
#include "host/notification_queue.h"
#include "host/overlay_input.h"
#include "host/popup_metrics.h"
#include "host/popup_reconcile.h"
#include "host/skia_renderer.h"
#include "host/system_appearance_observer.h"
#include "host/text_edit_menu.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/ui_platform.h"
#include "text/skia_setup.h"

#include "include/core/SkFont.h"
#include "include/core/SkTypeface.h"

#include <game-activity/GameActivity.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <game-text-input/gametextinput.h>

#include <android/api-level.h>
#include <android/configuration.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_window.h>

#include <sys/eventfd.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace luil::android {
    namespace {
        constexpr const char* log_tag { "luil" };
        // 연속 애니메이션(next_update가 "지금"을 답하는 것)의 다시 그리기 간격이다.
        // Win32와 같은 30fps다.
        constexpr std::chrono::milliseconds continuous_repaint_interval { 33 };
        // Android 밀도의 기준(mdpi)이다. 배율은 이 값에 대한 비라 논리 픽셀 1이 1dp다.
        constexpr int density_baseline { ACONFIGURATION_DENSITY_MEDIUM };
        // 알림이 런처 intent에 싣는 id extra다 (notification_android.cpp와 같은 이름).
        constexpr const char* notification_extra_name { "luil.notification.id" };
        // `Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY`다.
        constexpr jint intent_flag_launched_from_history { 0x00100000 };

        void log_error(const std::u8string_view message)
        {
            __android_log_print(ANDROID_LOG_ERROR, log_tag, "%.*s", static_cast<int>(message.size()), reinterpret_cast<const char*>(message.data()));
        }

        // 앱의 함수를 부른다. 던지면 `failure`를 진단으로 남기고 빈 값을 준다 (host/app_call_guard.h).
        //  - 요소의 가상 함수(그리기, hit test 등)는 감싸지 않는다. 던지지 않아야 하는 함수다.
        template<typename call_type>
        auto call_app(const std::u8string_view failure, call_type&& call) noexcept
        {
            return guard_app_call(call, [failure] { log_error(failure); });
        }

        // 서기 전에 Activity를 끝낸다. glue는 `onDestroy`가 올 때까지 이 thread가 looper를 돌기를 기다린다.
        void finish_before_start(android_app& app)
        {
            GameActivity_finish(app.activity);
            while (app.destroyRequested == 0)
            {
                int events { 0 };
                android_poll_source* source { nullptr };
                if (ALooper_pollOnce(-1, nullptr, &events, reinterpret_cast<void**>(&source)) == ALOOPER_POLL_ERROR)
                    return;
                if (source != nullptr)
                    source->process(&app, source);
            }
        }

        // 시스템 속성 하나를 읽는다. 없거나 비었으면 빈 문자열이다.
        [[nodiscard]] std::string read_property(const char* const name)
        {
            char value[PROP_VALUE_MAX] {};
            const int length { __system_property_get(name, value) };
            return std::string { value, static_cast<std::size_t>(std::max(0, length)) };
        }

        // 표면 가장자리 중 시스템이 덮는 몫이다 (물리 픽셀).
        struct edge_insets
        {
            int left { 0 };
            int top { 0 };
            int right { 0 };
            int bottom { 0 };

            [[nodiscard]] bool operator==(const edge_insets&) const noexcept = default;
        };

        // 시스템 막대·디스플레이 컷아웃·소프트 키보드가 덮는 가장자리다. 가장자리마다 큰 쪽을 비킨다.
        // targetSdk 35부터 창은 화면 끝까지 그려지므로(edge-to-edge) 이것을 비키지 않으면
        // 내용이 상태 표시줄과 제스처 막대 밑에 깔린다. 키보드가 올라오면 아래 가장자리가 그만큼
        // 커져 앱이 줄어든 크기로 다시 배치한다.
        //  - 앱이 막대를 숨겼으면(몰입 모드) 막대는 세지 않는다. 쓸어 꺼낸 막대는 원래 내용 위에 겹치고,
        //    화면을 켜거나 다른 창에서 돌아오는 순간 시스템이 막대를 잠깐 다시 보였다가 host가 도로 숨길 때도
        //    내용이 튀지 않는다. 컷아웃과 키보드는 그대로 비킨다.
        //  - 앱이 컷아웃 밑까지 그리겠다고 했으면 컷아웃은 비키지 않는다 (`device_request::draw_under_cutout`).
        [[nodiscard]] edge_insets read_safe_insets(GameActivity* const activity, const bool bars_hidden, const bool draw_under_cutout)
        {
            ARect bars {};
            if (bars_hidden == false)
                GameActivity_getWindowInsets(activity, GAMECOMMON_INSETS_TYPE_SYSTEM_BARS, &bars);
            ARect cutout {};
            if (draw_under_cutout == false)
                GameActivity_getWindowInsets(activity, GAMECOMMON_INSETS_TYPE_DISPLAY_CUTOUT, &cutout);
            ARect keyboard {};
            GameActivity_getWindowInsets(activity, GAMECOMMON_INSETS_TYPE_IME, &keyboard);
            return edge_insets {
                .left = std::max(bars.left, cutout.left),
                .top = std::max(bars.top, cutout.top),
                .right = std::max(bars.right, cutout.right),
                .bottom = std::max({ bars.bottom, cutout.bottom, keyboard.bottom }),
            };
        }

        // glue가 GameActivity의 IME 알림에 단 처리기와 UI thread를 깨울 eventfd다.
        // glue는 IME 상태가 바뀌면 표시만 세우고 looper를 깨우지 않는다. 우리는 이벤트가
        // 없으면 잠들어 있으므로, 알림을 가로채 glue의 처리기를 부른 뒤 깨운다.
        //  - 알림은 Java 메인 thread에서 온다. 그래서 값을 원자로 둔다.
        //  - 처리기는 glue의 함수 하나라 Activity마다 같다. 한 번 적으면 거두지 않는다.
        std::atomic<void (*)(GameActivity*, const GameTextInputState*)> glue_text_input_handler { nullptr };
        std::atomic<int> text_input_wake_fd { -1 };

        void on_text_input_event(GameActivity* const activity, const GameTextInputState* const state)
        {
            if (auto* const glue { glue_text_input_handler.load() }; glue != nullptr)
                glue(activity, state);
            if (const int wake_fd { text_input_wake_fd.load() }; wake_fd >= 0)
            {
                const std::uint64_t one { 1 };
                static_cast<void>(write(wake_fd, &one, sizeof(one)));
            }
        }

        // 화면 밀도를 배율로 옮긴다 (160 → 1.0, 480 → 3.0).
        // 밀도를 모르는 값(기본·없음·임의)이면 1이다.
        [[nodiscard]] float read_scale(AConfiguration* const configuration)
        {
            const std::int32_t density { AConfiguration_getDensity(configuration) };
            if (density <= 0 || density >= ACONFIGURATION_DENSITY_ANY || density == ACONFIGURATION_DENSITY_NONE)
                return 1.0f;
            return static_cast<float>(density) / static_cast<float>(density_baseline);
        }

        // 사용자 UI 언어의 BCP-47 태그다 (`ko-KR` 꼴). 읽지 못하면 빈 문자열이다.
        [[nodiscard]] std::string read_language(AConfiguration* const configuration)
        {
            char language[2] {};
            AConfiguration_getLanguage(configuration, language);
            if (language[0] == '\0')
                return {};
            std::string tag { language, 2 };
            char country[2] {};
            AConfiguration_getCountry(configuration, country);
            if (country[0] != '\0')
            {
                tag.push_back('-');
                tag.append(country, 2);
            }
            return tag;
        }

        // 시스템의 밝은 모드 여부다. 어두운 모드가 아니면 밝다고 본다.
        //  - glue의 `AConfiguration`이 아니라 GameActivity가 Java의 `Configuration`에서 받아 둔 값을 읽는다.
        //    앱이 도는 중에 어두운 모드를 바꾸면 glue가 AssetManager에서 다시 읽은 구성은 옛 값이다.
        [[nodiscard]] bool read_prefers_light(GameActivity* const activity)
        {
            // `Configuration.UI_MODE_NIGHT_MASK`와 `UI_MODE_NIGHT_YES`다.
            constexpr int night_mask { 0x30 };
            constexpr int night_yes { 0x20 };
            return (GameActivity_getUIMode(activity) & night_mask) != night_yes;
        }

        // popup이 떠 있는가, 앱이 뒤로 가기를 받겠다고 했는가(`ui_frame::back`), 볼륨 키를 받겠다고 했는가
        // (`device_request::volume_keys`)다. 키 필터는 glue가 Java thread에서 부르므로 원자로 둔다.
        std::atomic<bool> popups_visible { false };
        std::atomic<bool> back_claimed { false };
        std::atomic<bool> volume_keys_claimed { false };

        // 프로세스에 하나뿐인 값(IME 깨우기 fd, 키 차지, 대체 글꼴, 강조색)의 주인인 application이다.
        //  - 끝낸 Activity의 `android_main`은 `onDestroy`를 받을 때까지 살아 있어, 그 사이 앱을 다시 띄우면 새
        //    Activity의 application과 겹친다. 뒤에 선 쪽이 주인이고, 주인이 아니면 그 값들을 쓰지도 거두지도 않는다.
        std::mutex process_state_mutex {};
        const void* process_state_owner { nullptr };

        // 시스템이 맡는 키는 Activity에 남긴다. 거짓을 돌려주면 Activity의 기본 처리를 받는다
        // (`app_takes_key`). 뒤로 가기를 남기면 Activity가 앱을 끝내고 `app_host::shutdown()`이 돈다.
        bool key_event_filter(const GameActivityKeyEvent* const event)
        {
            return app_takes_key(event->keyCode, key_claims { popups_visible.load(), back_claimed.load(), volume_keys_claimed.load() });
        }

        constexpr std::int64_t nanoseconds_per_millisecond { 1'000'000 };

        // 손가락·펜·마우스(포인터 계열)를 받는다. GameActivity의 기본 필터는 터치스크린만
        // 받아 펜 호버와 마우스가 오지 않는다.
        bool motion_event_filter(const GameActivityMotionEvent* const event)
        {
            return (event->source & AINPUT_SOURCE_CLASS_MASK) == AINPUT_SOURCE_CLASS_POINTER;
        }

        // GameActivity의 움직임 이벤트를 변환층의 값으로 옮긴다. 구조체는 이 호출 동안만 유효하다.
        [[nodiscard]] motion_input copy_motion(const GameActivityMotionEvent& event)
        {
            motion_input input {};
            input.source = event.source;
            input.action = event.action;
            input.flags = event.flags;
            input.action_button = event.actionButton;
            input.button_state = event.buttonState;
            input.meta_state = event.metaState;
            // 현재 표본의 시각은 Java `MotionEvent.getEventTime`과 같은 밀리초다. 과거 표본은
            // 나노초 배열로 온다 (기기에서 `CLOCK_MONOTONIC`과 맞대 확인했다). 키 이벤트의 시각은
            // 나노초라 단위가 서로 다르다.
            input.current.time_ns = event.eventTime * nanoseconds_per_millisecond;
            for (std::uint32_t index { 0 }; index < event.pointerCount; ++index)
            {
                const GameActivityPointerAxes& axes { event.pointers[index] };
                motion_pointer pointer { axes.id, axes.toolType, GameActivityPointerAxes_getX(&axes), GameActivityPointerAxes_getY(&axes) };
                // 펜의 압력·기울기는 `start`가 켠 축이다 (ink-input-design.md).
                pointer.pressure = GameActivityPointerAxes_getAxisValue(&axes, AMOTION_EVENT_AXIS_PRESSURE);
                pointer.tilt = GameActivityPointerAxes_getAxisValue(&axes, AMOTION_EVENT_AXIS_TILT);
                pointer.orientation = GameActivityPointerAxes_getAxisValue(&axes, AMOTION_EVENT_AXIS_ORIENTATION);
                input.current.pointers.push_back(pointer);
            }
            if (event.pointerCount > 0)
            {
                input.vertical_scroll = GameActivityPointerAxes_getAxisValue(&event.pointers[0], AMOTION_EVENT_AXIS_VSCROLL);
                input.horizontal_scroll = GameActivityPointerAxes_getAxisValue(&event.pointers[0], AMOTION_EVENT_AXIS_HSCROLL);
            }
            for (int position { 0 }; position < event.historySize; ++position)
            {
                motion_frame frame {};
                frame.time_ns = event.historicalEventTimesNanos[position];
                for (std::uint32_t index { 0 }; index < event.pointerCount; ++index)
                {
                    const int pointer { static_cast<int>(index) };
                    const float x { GameActivityMotionEvent_getHistoricalX(&event, pointer, position) };
                    const float y { GameActivityMotionEvent_getHistoricalY(&event, pointer, position) };
                    motion_pointer past { event.pointers[index].id, event.pointers[index].toolType, x, y };
                    // 인자 순서는 축이 먼저다 (GameActivityEvents.h).
                    past.pressure = GameActivityMotionEvent_getHistoricalAxisValue(&event, AMOTION_EVENT_AXIS_PRESSURE, pointer, position);
                    past.tilt = GameActivityMotionEvent_getHistoricalAxisValue(&event, AMOTION_EVENT_AXIS_TILT, pointer, position);
                    past.orientation = GameActivityMotionEvent_getHistoricalAxisValue(&event, AMOTION_EVENT_AXIS_ORIENTATION, pointer, position);
                    frame.pointers.push_back(past);
                }
                input.history.push_back(std::move(frame));
            }
            return input;
        }

        [[nodiscard]] key_input copy_key(const GameActivityKeyEvent& event)
        {
            return key_input {
                .action = event.action,
                .key_code = event.keyCode,
                .meta_state = event.metaState,
                .repeat_count = event.repeatCount,
                .unicode_char = event.unicodeChar,
                .time_ns = event.eventTime,
            };
        }

        // 가족 이름 → typeface(글꼴 미리 보기)와 글자 → 대체 typeface를 함께 맡는다.
        // 둘 다 core 글꼴 registry의 같은 cache를 본다 (Win32 host와 같은 모양이다).
        struct registry_font_resolver final : font_resolver, font_fallback
        {
            [[nodiscard]] SkTypeface* family(const std::u8string_view name) const override
            {
                return family_typeface(name).get();
            }

            [[nodiscard]] sk_sp<SkTypeface> for_codepoint(const char32_t codepoint) const override
            {
                return fallback_typeface(codepoint);
            }

            [[nodiscard]] sk_sp<SkTypeface> for_styled_codepoint(const char32_t codepoint, const font_style style) const override
            {
                return fallback_typeface(codepoint, style);
            }
        };

        // GameActivity Activity 하나의 수명이다.
        // native_app_glue의 `android_main` thread에서만 산다 — 그 thread가 luil의 UI thread다.
        //  - IME가 묻는 창구(`text_input_host`)도 맡는다. 초점을 가진 텍스트 칸을 tree에서 찾는다.
        class application final : public text_input_host
        {
            // 주 표면 위에 겹쳐 그리는 popup 하나다.
            struct overlay_entry
            {
                std::u8string id {};
                std::shared_ptr<const ui_tree> tree {};
                // 표면 좌표다 (물리 픽셀).
                pixel_rect bounds {};
                bool border { true };
                std::function<input_action(popup_dismiss_reason)> dismiss {};
                // 이 frame에서 이미 닫자고 했다 (`take_popup_dismiss_action`).
                bool requested { false };
                std::u8string anchor {};
                int anchor_x { 0 };
                int anchor_y { 0 };
                float scroll_y { 0.0f };
                float max_scroll_y { 0.0f };
                struct followed_focus
                {
                    ui_element_id target {};
                    float y { 0.0f };
                    float height { 0.0f };
                    int viewport_height { 0 };

                    [[nodiscard]] bool operator==(const followed_focus&) const noexcept = default;
                };
                std::optional<followed_focus> followed {};
                std::function<app_message(const rect_f&)> placed {};
                std::optional<rect_f> reported_bounds {};
                // 실제 크기·배율과 그 통지다 (`ui_popup::metrics`). 같은 앵커로 이어 실린 popup은 지난 기록을 이어 받는다.
                popup_metrics measured {};
                popup_metrics_report metrics {};

                [[nodiscard]] float content_origin_y() const noexcept
                {
                    return static_cast<float>(bounds.y) - scroll_y;
                }
            };

        public:
            application(android_app* const app, const application_config& config, const application_environment& environment)
                : app_ { app }
                , config_ { config }
                , environment_ { environment }
            {
            }

            application(const application&) = delete;
            application(application&&) = delete;
            application& operator=(const application&) = delete;
            application& operator=(application&&) = delete;

            ~application() override
            {
                // `stop`을 지나지 않은 길이다. `on_started`나 요소의 함수가 던진 예외가 `run` 밖으로 나간다. worker가 아래에서
                // 닫을 깨우기 fd에 쓰지 않고, 앱의 종료 처리가 JVM에 붙은 thread에서 돌게 먼저 멈춘다. 이미 멈췄으면 아무 일도 없다.
                if (host_ != nullptr)
                    host_->shutdown();
                // IME 알림이 더는 이 객체를 깨우지 않게 먼저 떼어 낸다.
                if (glue_text_input_ != nullptr)
                    app_->activity->callbacks->onTextInputEvent = glue_text_input_;
                ime_.reset();
                // 렌더러가 창보다, 그리고 그것이 빌려 쓰는 Vulkan 장치보다 먼저 사라진다.
                // 창은 glue가 쥐고 있다.
                renderer_.reset();
                vulkan_.reset();
                if (wake_fd_ >= 0)
                {
                    ALooper_removeFd(app_->looper, wake_fd_);
                    close(wake_fd_);
                }
                release_process_state();
                app_->userData = nullptr;
                app_->onAppCmd = nullptr;
                if (jni_attached_)
                    app_->activity->vm->DetachCurrentThread();
            }

            // --- text_input_host ---

            [[nodiscard]] std::optional<text_input_target> focused_text_target() const override
            {
                if (host_ == nullptr || environment_.policy == nullptr)
                    return std::nullopt;
                const interaction_snapshot interaction { host_->acquire_interaction() };
                // 주 표면이거나 겹쳐 그린 popup의 초점이다. 그 밖의 표면(보조 창)은 없다.
                if (interaction.focused_surface.empty() == false && find_overlay(interaction.focused_surface) == nullptr)
                    return std::nullopt;
                return call_app(u8"The text target policy threw an exception.", [&] { return environment_.policy->text_target_of(interaction.focused_input.kind); });
            }

            [[nodiscard]] text_input_document committed_document() const override
            {
                const text_location location { focused_text_location() };
                const std::optional<text_input_snapshot> value { location.element != nullptr ? location.element->text_input() : std::nullopt };
                if (value.has_value() == false)
                    return {};
                return { std::u8string { value->text }, value->caret, value->anchor, value->applied_sequence, value->secret, value->multiline, value->read_only };
            }

            [[nodiscard]] text_input_options input_options() const override
            {
                const text_location location { focused_text_location() };
                const auto value { location.element != nullptr ? location.element->text_input() : std::nullopt };
                return value.has_value() ? value->options : text_input_options {};
            }

            void configure_keyboard(const bool secret)
            {
                const text_input_options input { input_options() };
                const bool multiline { committed_document().multiline };
                std::uint32_t type { TYPE_CLASS_TEXT };
                if (secret)
                    type |= TYPE_TEXT_VARIATION_PASSWORD;
                else if (multiline)
                    // 여러 줄 칸이다. 키보드의 Enter가 줄 바꿈이 되도록 아래에서 확정 동작도 떼어 낸다.
                    type |= TYPE_TEXT_FLAG_MULTI_LINE;
                else
                    switch (input.kind)
                    {
                    case text_input_kind::number:
                    case text_input_kind::decimal:
                        type = TYPE_CLASS_NUMBER;
                        if (input.kind == text_input_kind::decimal)
                            type |= TYPE_NUMBER_FLAG_DECIMAL;
                        if (input.signed_number)
                            type |= TYPE_NUMBER_FLAG_SIGNED;
                        break;
                    case text_input_kind::phone:
                        type = TYPE_CLASS_PHONE;
                        break;
                    case text_input_kind::email:
                        type |= TYPE_TEXT_VARIATION_EMAIL_ADDRESS;
                        break;
                    case text_input_kind::url:
                        type |= TYPE_TEXT_VARIATION_URI;
                        break;
                    default:
                        break;
                    }
                int action { IME_ACTION_DONE };
                switch (input.action)
                {
                case text_input_action::search:
                    action = IME_ACTION_SEARCH;
                    break;
                case text_input_action::go:
                    action = IME_ACTION_GO;
                    break;
                case text_input_action::send:
                    action = IME_ACTION_SEND;
                    break;
                case text_input_action::next:
                    action = IME_ACTION_NEXT;
                    break;
                case text_input_action::previous:
                    action = IME_ACTION_PREVIOUS;
                    break;
                case text_input_action::none:
                    action = IME_ACTION_NONE;
                    break;
                default:
                    break;
                }
                // actionId와 imeOptions의 하위 action 비트는 별개다. 둘 다 있어야 IME가 검색·다음 단추를 그린다.
                //  - 여러 줄 칸은 `IME_FLAG_NO_ENTER_ACTION`으로 Enter를 확정 단추가 아닌 줄 바꿈 단추로 그리게 한다.
                const std::uint32_t learning { secret ? IME_FLAG_NO_PERSONALIZED_LEARNING : 0u };
                const std::uint32_t newline_enter { multiline && secret == false ? IME_FLAG_NO_ENTER_ACTION : 0u };
                const std::uint32_t options { IME_FLAG_NO_FULLSCREEN | IME_FLAG_NO_EXTRACT_UI | static_cast<std::uint32_t>(action) | learning | newline_enter };
                GameActivity_setImeEditorInfo(app_->activity, static_cast<GameTextInputType>(type), static_cast<GameTextInputActionType>(action), static_cast<GameTextInputImeOptions>(options));
                GameActivity_restartInput(app_->activity);
            }

            void submit_text()
            {
                const text_location location { focused_text_location() };
                if (const auto* const element { dynamic_cast<const text_input_element*>(location.element) }; element != nullptr && element->config().submit)
                {
                    // 던지면 낼 동작이 없다. 칸이 확정을 맡았으므로 Enter로 넘기지 않는다.
                    const auto submit = [element] { return element->config().submit(ui_action_context { element->id() }); };
                    for (input_action& action : call_app(u8"The submit handler threw an exception.", submit))
                        dispatch(std::move(action));
                    // 보내고 칸을 비우는 동작이면 앱이 글을 바꾼다. 그 답이 오기 전에 시작한 조합을 버리지 않게 한다.
                    note_posted_edit();
                    return;
                }
                const text_input_action action { input_options().action };
                if (action == text_input_action::none)
                    return;
                if (action == text_input_action::next || action == text_input_action::previous)
                    post_ticketed_input(key_pressed_event { .key = key_code::tab, .shift = action == text_input_action::previous, .time = std::chrono::steady_clock::now() });
                else
                    post_enter();
            }

            [[nodiscard]] std::optional<rect_f> text_rect(const text_input_document& document, const std::size_t begin, const std::size_t end) const override
            {
                const text_location location { focused_text_location() };
                if (location.element == nullptr)
                    return std::nullopt;
                const text_measurer measure = [](const std::u8string_view text, const float pixel_size) {
                    const SkFont font { configured_ui_typeface(), pixel_size };
                    return measure_text(text, font);
                };
                std::optional<rect_f> span { location.element->text_span_bounds(text_span_query { document.text, document.caret, begin, end }, measure) };
                // 칸이 사는 tree의 원점(안전 영역이나 popup 자리)만큼 옮겨 표면 좌표로 낸다.
                if (span.has_value())
                {
                    span->x += location.origin_x;
                    span->y += location.origin_y;
                }
                return span;
            }

            void post_composition(text_composition_event event) override
            {
                if (environment_.policy == nullptr)
                    return;
                try
                {
                    dispatch(environment_.policy->make_text_composition_action(event));
                }
                catch (...)
                {
                    log_error(u8"The text composition policy threw an exception.");
                }
            }

            void retain_ime_target() override
            {
                const auto interaction { host_->acquire_interaction() };
                ime_surface_ = interaction.focused_surface;
                ime_input_ = interaction.focused_input;
            }

            // 붙들어 둔 이전 칸이 지금 tree에서 읽기 전용인가다. 칸이 없으면 값이 없다.
            [[nodiscard]] std::optional<bool> retained_input_locked() const
            {
                if (host_ == nullptr)
                    return std::nullopt;
                auto tree { host_->acquire_ui_tree() };
                if (ime_surface_.empty() == false)
                {
                    const auto* const overlay { find_overlay(ime_surface_) };
                    if (overlay == nullptr)
                        return std::nullopt;
                    tree = overlay->tree;
                }
                const auto* const input { tree != nullptr ? tree->find(ime_input_) : nullptr };
                const auto value { input != nullptr ? input->text_input() : std::nullopt };
                if (value.has_value() == false)
                    return std::nullopt;
                return value->read_only;
            }

            [[nodiscard]] bool retained_input_editable() const override
            {
                return retained_input_locked() == false;
            }

            [[nodiscard]] bool retained_input_read_only() const override
            {
                return retained_input_locked() == true;
            }

            [[nodiscard]] std::optional<std::uint64_t> post_focus_commit(text_edit_request request) override
            {
                if (host_ == nullptr || environment_.policy == nullptr)
                    return 0;
                try
                {
                    auto action { environment_.policy->make_text_edit_action(request) };
                    if (auto* message { std::get_if<app_message>(&action) })
                    {
                        const auto ticket { host_->post_app_message_ticketed(std::move(*message)) };
                        if (ticket == 0)
                            return std::nullopt;
                        return ticket;
                    }
                    dispatch(std::move(action));
                }
                catch (...)
                {
                    // 던진 확정은 다시 보내지 않고 기다릴 것이 없다고 답한다. 거절(`nullopt`)로 답하면 다음 맞춤마다
                    // 다시 불러, 계속 던지는 policy 앞에서 초점 이동이 끝나지 않는다.
                    log_error(u8"The text edit policy threw an exception.");
                }
                return 0;
            }

            [[nodiscard]] bool awaiting_focus_commit(const std::uint64_t ticket) const override
            {
                return retained_input_editable() && host_->acquired_tree_ticket() < ticket;
            }

            void post_edit(text_edit_request request) override
            {
                if (environment_.policy != nullptr)
                    dispatch_text_edit(request);
            }

            [[nodiscard]] std::uint64_t posted_ticket() const override
            {
                return host_ != nullptr ? host_->posted_app_message_ticket() : 0;
            }

            // `committed_document`가 집은 tree의 표다. popup의 tree는 frame의 목록에서 온다.
            [[nodiscard]] std::uint64_t handled_ticket() const override
            {
                if (host_ == nullptr)
                    return 0;
                return host_->acquire_interaction().focused_surface.empty() ? host_->acquired_tree_ticket() : overlay_frame_ticket_;
            }

            [[nodiscard]] int run()
            {
                if (start() == false)
                    return 1;

                while (app_->destroyRequested == 0)
                {
                    int events { 0 };
                    android_poll_source* source { nullptr };
                    const int identifier { ALooper_pollOnce(poll_timeout(), nullptr, &events, reinterpret_cast<void**>(&source)) };
                    if (identifier == LOOPER_ID_MAIN || identifier == LOOPER_ID_INPUT)
                    {
                        if (source != nullptr)
                            source->process(app_, source);
                    }
                    else if (identifier == LOOPER_ID_USER)
                    {
                        drain_wake();
                        // 키가 낸 클립보드 요청은 그 키의 알림보다 먼저 큐에 있다. 요청을 처리한 뒤에 알려야 붙여넣은 글까지 기다린다.
                        const std::uint64_t reported { reported_input_.load(std::memory_order_acquire) };
                        execute_host_commands();
                        if (ime_ != nullptr)
                            ime_->note_input_report(reported);
                        dirty_ = true;
                    }

                    update_overlays();
                    process_file_dialog();
                    process_focus_request();
                    process_input();
                    process_text_input();

                    if (update_deadline_.has_value() && std::chrono::steady_clock::now() >= *update_deadline_)
                        dirty_ = true;
                    // 물은 뒤 1초가 지나도록 초점을 잃지 않았으면 시스템이 대화상자 없이 답한 것이다 (이미 거절해
                    // "다시 묻지 않음"인 권한 등).
                    if (const auto recheck { permissions_->asks.answer_deadline() }; recheck.has_value() && std::chrono::steady_clock::now() >= *recheck)
                        refresh_permissions(true);
                    if (dirty_ && can_render())
                        render();
                    deliver_runtime_failure();
                }

                stop();
                return exit_code_;
            }

        private:
            // 프로세스 값의 주인이 된다. 앞 application이 남긴 값은 처음 값으로 돌린다.
            void claim_process_state() const
            {
                const std::lock_guard lock { process_state_mutex };
                process_state_owner = this;
                text_input_wake_fd.store(-1);
                popups_visible.store(false);
                back_claimed.store(false);
                volume_keys_claimed.store(false);
            }

            // 아직 주인이면 프로세스 값을 거둔다. 뒤에 선 application이 있으면 그 값을 건드리지 않는다.
            void release_process_state() const
            {
                const std::lock_guard lock { process_state_mutex };
                if (process_state_owner != this)
                    return;
                process_state_owner = nullptr;
                text_input_wake_fd.store(-1);
                // 다음 Activity가 볼륨 키를 처음부터 시스템에 두고 시작한다.
                volume_keys_claimed.store(false);
                set_font_fallback(nullptr);
                set_system_accent(std::nullopt);
            }

            // 주인일 때만 프로세스 값을 쓴다.
            template<typename value_type>
            void publish_process_value(std::atomic<value_type>& target, const value_type value) const
            {
                const std::lock_guard lock { process_state_mutex };
                if (process_state_owner == this)
                    target.store(value);
            }

            [[nodiscard]] bool start()
            {
                if (environment_.driver == nullptr)
                {
                    log_error(u8"run_application needs a logic driver.");
                    return false;
                }

                // 글꼴 registry가 첫 조회 때 한 번 읽는다. 무엇보다 먼저 넣는다.
                //  - 시스템 언어를 바꾸면 프로세스는 남고 Activity만 다시 선다. 앞 Activity에서
                //    읽어 둔 언어와 그 언어로 고른 대체 글꼴을 거둔다.
                set_user_language(read_language(app_->config));
                refresh_user_ui_language();
                // 휴대폰·태블릿이다. 창 caption이 없고 맨 위는 앱 바의 자리다.
                // logic thread가 첫 frame을 짓기 전에 정한다.
                set_ui_platform({
                    .form_factor = ui_form_factor::mobile,
                    .window_caption = false,
                    .capabilities = { .screen_orientation = true, .system_bars = true, .volume_keys = true, .haptics = true, .notifications = true, .webviews = false, .screen_capture = false, .topmost = false, .fullscreen = false },
                });
                system_.prefers_light = read_prefers_light(app_->activity);
                scale_ = read_scale(app_->config);
                claim_process_state();
                set_font_fallback(&font_resolver_);

                // 클립보드와 시스템 테마는 JNI로 다룬다. glue는 이 thread를 JVM에 붙이지 않으므로 여기서
                // 붙인다. 시스템 accent는 logic thread가 첫 frame을 짓기 전에 세운다.
                JavaVM* const vm { app_->activity->vm };
                if (vm->GetEnv(reinterpret_cast<void**>(&jni_), JNI_VERSION_1_6) == JNI_EDETACHED)
                {
                    jni_attached_ = vm->AttachCurrentThread(&jni_, nullptr) == JNI_OK;
                    if (jni_attached_ == false)
                        jni_ = nullptr;
                }
                refresh_system_theme();
                refresh_system_settings();
                // 창이 서기 전이라 알림은 `post_metrics`가 막는다. 첫 창의 metrics가 이 값을 싣는다.
                refresh_reduce_motion();
                input_.set_dead_key_combiner([this](const char32_t accent, const char32_t character) {
                    if (jni_ == nullptr)
                        return char32_t {};
                    const jclass klass { jni_->FindClass("android/view/KeyCharacterMap") };
                    char32_t combined {};
                    if (klass != nullptr && jni_->ExceptionCheck() == false)
                    {
                        const jmethodID method { jni_->GetStaticMethodID(klass, "getDeadChar", "(II)I") };
                        if (method != nullptr && jni_->ExceptionCheck() == false)
                            combined = static_cast<char32_t>(jni_->CallStaticIntMethod(klass, method, static_cast<jint>(accent), static_cast<jint>(character)));
                    }
                    if (jni_->ExceptionCheck())
                    {
                        jni_->ExceptionClear();
                        combined = {};
                    }
                    if (klass != nullptr)
                        jni_->DeleteLocalRef(klass);
                    return combined;
                });

                // UI thread를 깨우는 길이다. 다른 thread가 eventfd에 쓰면 looper가 깨어
                // 그 큐를 비운다. Win32의 PostMessageW에 해당한다.
                wake_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
                if (wake_fd_ < 0 || ALooper_addFd(app_->looper, wake_fd_, LOOPER_ID_USER, ALOOPER_EVENT_INPUT, nullptr, nullptr) != 1)
                {
                    log_error(u8"Failed to set up the UI thread wake signal.");
                    return false;
                }

                const int wake_fd { wake_fd_ };
                const auto signal = [wake_fd]() noexcept {
                    const std::uint64_t one { 1 };
                    return write(wake_fd, &one, sizeof(one)) == static_cast<ssize_t>(sizeof(one));
                };
                app_host::config host_config {};
                host_config.wake.snapshot = signal;
                host_config.wake.ui_command = [signal] { static_cast<void>(signal()); };
                host_config.wake.app_ui_command = [signal] { static_cast<void>(signal()); };
                host_config.wake.clipboard = [signal] { static_cast<void>(signal()); };
                // 화면을 남기지는 못한다. 요청을 받아 실패로 답한다 (`refuse_capture`).
                host_config.wake.capture = [signal] { static_cast<void>(signal()); };
                // 표를 단 키와 글자를 input thread가 처리했다. 처리는 표의 차례대로라 마지막 표만 남긴다.
                host_config.wake.key_report = [this, signal](const std::uint64_t ticket, const bool) {
                    reported_input_.store(ticket, std::memory_order_release);
                    static_cast<void>(signal());
                };
                apply_interaction_preferences(host_config.interaction, config_.interaction);
                host_config.interaction.double_click_time = system_input_.double_tap_time;
                // 앱이 준 값 그대로다. 시스템 값은 host를 세운 뒤 그 위에 덮는다 (`cover_touch_settings`).
                host_config.interaction.touch = config_.touch;
                host_config.interaction.text_edit_menu = true;
                // 권한이다. 상태는 이 thread가 갱신하고(시작·초점을 되찾음·물은 뒤 1초), 앱은 아무 thread에서 읽는다.
                target_sdk_ = jni_ != nullptr ? read_target_sdk(*jni_, app_->activity->javaGameActivity) : 0;
                refresh_permissions(false);
                host_config.permission = [permissions = permissions_](const app_permission permission) { return permissions->state(permission).load(); };
                host_config.request_permission = [permissions = permissions_, target_sdk = target_sdk_, signal](const app_permission permission) {
                    // 필요 없거나 이미 받은 것은 줄에 세우지 않는다. 거짓을 받은 앱은 답을 기다리지 않는다.
                    if (permissions->name_to_ask(permission, target_sdk) == nullptr)
                        return false;
                    const auto ask { [&permissions, target_sdk](const app_permission next) { return permissions->ask(next, target_sdk); } };
                    if (permissions->asks.request(permission, std::chrono::steady_clock::now(), ask) == false)
                        return false;
                    // 이 thread의 대기 시간을 다시 계산하게 깨운다 (`poll_timeout`의 다시 보기).
                    static_cast<void>(signal());
                    return true;
                };
                // 햅틱은 View의 일이라 메인 thread로 넘긴다. 다리는 thread를 가리지 않는다.
                host_config.haptic = [api_level = android_get_device_api_level()](const haptic_feedback feedback) {
                    const int constant { haptic_feedback_constant(feedback, api_level) };
                    static_cast<void>(post_to_main_thread([constant](JNIEnv& env, const jobject activity) { perform_haptic_feedback(env, activity, constant); }));
                };
                if (app_message message { observe_appearance() }; message.empty() == false)
                    host_config.initial_messages.push_back(std::move(message));
                host_ = std::make_unique<app_host>(std::move(host_config), *environment_.driver, environment_.policy);
                cover_touch_settings();

                // IME다. 상태를 넘기고 키보드를 띄우는 일만 GameActivity에 맡긴다.
                ime_ = std::make_unique<ime_session>(*this,
                    ime_session::platform {
                        .set_state = [this](const ime_state& state) { set_ime_state(state); },
                        .show_keyboard =
                            [this](const bool show, const bool secret) {
                                if (show)
                                {
                                    // 한 줄 칸이다. 가로 화면에서 키보드가 칸을 가린 전체 화면 편집기로 바뀌지
                                    // 않게 하고, 확정 단추는 칸의 동작으로 보낸다 (APP_CMD_EDITOR_ACTION). IME 연결을
                                    // 다시 세워야 값이 적용된다.
                                    // 암호 칸은 암호 키보드다. 추천 줄에 글을 띄우지 않고 쓴 글을 배우지 않는다.
                                    configure_keyboard(secret);
                                    GameActivity_showSoftInput(app_->activity, 0);
                                }
                                else
                                    GameActivity_hideSoftInput(app_->activity, 0);
                            },
                        .submit = [this] { submit_text(); },
                        .configure = [this](const text_input_options&) { configure_keyboard(committed_document().secret); },
                        .over_limit = [this](const text_input_target target) { report_text_input_limit(target); },
                        .restart = [this] { GameActivity_restartInput(app_->activity); },
                    });
                glue_text_input_ = app_->activity->callbacks->onTextInputEvent;
                glue_text_input_handler.store(glue_text_input_);
                publish_process_value(text_input_wake_fd, wake_fd_);
                app_->activity->callbacks->onTextInputEvent = &on_text_input_event;

                app_->userData = this;
                app_->onAppCmd = &application::on_app_command;
                android_app_set_key_event_filter(app_, &key_event_filter);
                android_app_set_motion_event_filter(app_, &motion_event_filter);
                // 휠 값은 켠 축만 GameActivity가 옮겨 준다.
                GameActivityPointerAxes_enableAxis(AMOTION_EVENT_AXIS_VSCROLL);
                GameActivityPointerAxes_enableAxis(AMOTION_EVENT_AXIS_HSCROLL);
                // 펜의 압력·기울기도 켠 축만 온다 (ink-input-design.md). 켜기는 프로세스 전체 설정이다.
                GameActivityPointerAxes_enableAxis(AMOTION_EVENT_AXIS_PRESSURE);
                GameActivityPointerAxes_enableAxis(AMOTION_EVENT_AXIS_TILT);
                GameActivityPointerAxes_enableAxis(AMOTION_EVENT_AXIS_ORIENTATION);

                // 루프보다 앞이고 `run_application`이 곧바로 부르는 자리라 거두지 않는다. 시작하지 못한 까닭을 앱의 `android_main`이 받는다.
                if (environment_.delegate != nullptr)
                    environment_.delegate->on_started(*host_);
                return true;
            }

            void stop()
            {
                const auto started { std::chrono::steady_clock::now() };
                host_->shutdown();
                // 종료 저장이 던졌을 수 있다. 앱은 이미 정리에 들어갔으므로 진단만 남긴다.
                if (host_->faulted() && failures_.worker_failure_seen() == false)
                    log_error(host_->fault_message());
                const auto elapsed { std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started) };
                __android_log_print(ANDROID_LOG_INFO, log_tag, "shutdown finished in %lld ms", static_cast<long long>(elapsed.count()));
            }

            static void on_app_command(android_app* const app, const std::int32_t command)
            {
                if (auto* const self { static_cast<application*>(app->userData) }; self != nullptr)
                    self->handle_command(command);
            }

            void handle_command(const std::int32_t command)
            {
                switch (command)
                {
                case APP_CMD_INIT_WINDOW:
                    create_renderer();
                    refresh_metrics();
                    restore_system_bars();
                    break;
                case APP_CMD_TERM_WINDOW:
                    // 창이 사라지면 그 위의 접촉은 뗌 없이 끝난다. 조합 중이면 확정하고 키보드를
                    // 내린다. 창이 다시 생기면 초점 칸을 IME에 다시 붙인다.
                    close_edit_menu();
                    post_events(input_.cancel_all(std::chrono::steady_clock::now()));
                    ime_->detach();
                    // glue는 이 알림이 끝날 때까지 창을 쥐고 있다가 놓는다.
                    // 그 안에서 렌더러를 버려야 놓인 창을 붙잡은 채로 남지 않는다.
                    renderer_.reset();
                    update_deadline_.reset();
                    reveal_pending_ = false;
                    follow_ime_focus_ = false;
                    // 장치는 남긴다. 창이 다시 생기면 스왑체인만 새로 선다. 그릴 표면이 없는
                    // 동안 GPU 메모리는 돌려준다.
                    if (vulkan_ != nullptr)
                        vulkan_->release_resources();
                    lost_window_width_ = window_width_;
                    lost_window_height_ = window_height_;
                    window_width_ = 0;
                    window_height_ = 0;
                    break;
                case APP_CMD_WINDOW_RESIZED:
                case APP_CMD_CONTENT_RECT_CHANGED:
                case APP_CMD_WINDOW_INSETS_CHANGED:
                    refresh_metrics();
                    break;
                case APP_CMD_CONFIG_CHANGED:
                    // 회전·밀도·어두운 모드는 Activity를 다시 만들지 않고 여기로 온다
                    // (매니페스트의 configChanges). glue가 구성을 이미 새로 읽어 두었다.
                    system_.prefers_light = read_prefers_light(app_->activity);
                    scale_ = read_scale(app_->config);
                    refresh_system_theme();
                    refresh_system_settings();
                    refresh_reduce_motion();
                    post_appearance();
                    refresh_metrics();
                    break;
                case APP_CMD_SOFTWARE_KB_VIS_CHANGED:
                    // 사용자가 내린 키보드다 (뒤로 가기, 키보드의 내리기 단추). 같은 칸을 다시
                    // 누르면 다시 띄운다.
                    ime_->set_keyboard_visible(app_->softwareKeyboardVisible);
                    if (app_->softwareKeyboardVisible == false)
                    {
                        reveal_pending_ = false;
                        follow_ime_focus_ = false;
                    }
                    break;
                case APP_CMD_EDITOR_ACTION:
                    // 키보드의 완료 단추는 Enter다 (기본 단추 실행, 한 줄 칸의 확정).
                    //  - IME는 조합을 확정한 **뒤** 완료 동작을 보내지만, 확정은 깨우기 fd로, 완료는
                    //    명령 pipe로 와서 looper가 완료를 먼저 꺼낼 수 있다. 확정을 먼저 초안으로
                    //    보내야 앱이 마지막 글자가 빠진 글로 제출·검색하지 않는다. 편집은 곧바로
                    //    logic으로 가고 Enter는 입력 thread를 거치므로 이 순서가 그대로 이어진다.
                    process_text_input();
                    submit_text();
                    break;
                case APP_CMD_WINDOW_REDRAW_NEEDED:
                    dirty_ = true;
                    if (can_render())
                        render();
                    break;
                case APP_CMD_START:
                    visible_ = true;
                    update_volume_keys();
                    post_lifecycle(app_lifecycle::foreground);
                    break;
                case APP_CMD_STOP:
                    // 보이지 않는 동안 볼륨 키는 시스템의 것이다. 돌아오면 앱의 요청대로 다시 받는다.
                    visible_ = false;
                    update_volume_keys();
                    post_lifecycle(app_lifecycle::background);
                    break;
                case APP_CMD_RESUME:
                    // 대비 설정은 구성 변경으로 오지 않는다. 설정 앱에서 돌아올 때 다시 읽는다.
                    refresh_system_theme();
                    refresh_system_settings();
                    // 애니메이션 배율도 구성 변경으로 오지 않는다 (`Configuration`에는 글자 배율만 있다).
                    refresh_reduce_motion();
                    post_appearance();
                    post_metrics();
                    restore_system_bars();
                    // 설정 앱에서 권한을 바꾸고 돌아왔을 수 있다. 묻는 중이었으면 답은 초점을 되찾을 때 알린다.
                    refresh_permissions(false);
                    dirty_ = true;
                    break;
                case APP_CMD_GAINED_FOCUS:
                    // 알림 창·다른 앱에 다녀오면 시스템이 숨긴 막대를 다시 보일 수 있다.
                    restore_system_bars();
                    permissions_->asks.set_focused(true, std::chrono::steady_clock::now());
                    // 분할 화면처럼 재개 상태인 채 초점만 오가면 `APP_CMD_RESUME`이 오지 않는다.
                    refresh_reduce_motion();
                    post_appearance();
                    // 권한 대화상자에서 돌아왔다. 묻는 중이었으면 지금 상태가 답이다.
                    refresh_permissions(true);
                    // 알림을 눌러 뜬 Activity면 그 id를 낸다. 초점이 오기 전에는 사건이 앱에 가지 않는다. 한 Activity에 한 번 읽는다.
                    if (launch_notification_read_ == false)
                    {
                        launch_notification_read_ = true;
                        take_launch_notification();
                    }
                    // inbox가 차서 되돌려 둔 사건도 여기서 다시 낸다 (결정 8).
                    deliver_notification_events();
                    dirty_ = true;
                    break;
                case APP_CMD_LOST_FOCUS:
                    // 다른 창(알림 창, 다른 앱, 권한 대화상자)으로 초점이 갔다.
                    permissions_->asks.set_focused(false, std::chrono::steady_clock::now());
                    static_cast<void>(dismiss_popups(popup_dismiss_reason::activation_changed));
                    break;
                default:
                    break;
                }
            }

            void create_renderer()
            {
                if (app_->window == nullptr || render_failed_)
                    return;
                ANativeWindow* const window { app_->window };
                renderer_factories factories {};
                factories.gpu_name = u8"Vulkan";
                // 한 번 물러선 Activity는 Vulkan을 다시 시도하지 않는다. 생성 함수가 없으면
                // `automatic`은 처음부터 CPU다 (물러선 것으로 기록된다).
                if (gpu_abandoned_ == false)
                    factories.create_gpu = [this, window] { return create_gpu_renderer(window); };
                factories.create_cpu = [window] { return create_cpu_skia_renderer(window); };
                // 생성 시점 실패는 위의 생성 함수가 낸다 (`create_gpu_renderer`).
                const renderer_fault_injection fault { .at_creation = false, .after_frames = config_.simulate_gpu_loss_after_frames };
                std::u8string error {};
                renderer_ = renderer_host::create(config_.renderer, fault, std::move(factories), error);
                if (renderer_ == nullptr)
                {
                    queue_render_failure(std::move(error));
                    return;
                }

                const renderer_backend backend { renderer_->backend() };
                const std::u8string_view name { renderer_backend_name(backend) };
                const bool vulkan { backend == renderer_backend::vulkan };
                __android_log_print(ANDROID_LOG_INFO, log_tag, "renderer %.*s%s%s%s", static_cast<int>(name.size()), reinterpret_cast<const char*>(name.data()), vulkan ? " on " : "",
                    vulkan ? vulkan_->name() : "", renderer_->used_fallback() ? " (fallback)" : "");
                settle_gpu_state();
            }

            // Vulkan 렌더러를 만든다. 장치는 처음 한 번만 세우고 창마다 다시 쓴다.
            [[nodiscard]] renderer_factory_result create_gpu_renderer(ANativeWindow* const window)
            {
                renderer_factory_result result {};
                if (config_.simulate_gpu_failure)
                    result.error = u8"The smoke test injected a Vulkan creation failure.";
                else
                {
                    if (vulkan_ == nullptr)
                    {
                        vulkan_ = vulkan_device::create(result.error);
                        if (vulkan_ != nullptr)
                            __android_log_print(ANDROID_LOG_INFO, log_tag, "vulkan device created: %s", vulkan_->name());
                    }
                    if (vulkan_ != nullptr)
                        result = create_vulkan_skia_renderer(*vulkan_, window);
                }
                // `automatic`의 물러섬은 이 이유를 버리므로 여기서 남긴다.
                if (result.renderer == nullptr)
                    log_error(u8"Vulkan renderer: " + result.error);
                return result;
            }

            // CPU로 물러섰으면 그 Activity에서는 Vulkan을 다시 쓰지 않고 장치를 놓는다.
            // 물러선 렌더러는 이미 사라졌으므로(`renderer_host::switch_to_cpu`) 장치를 빌려 쓰는
            // 것이 남아 있지 않다.
            void settle_gpu_state()
            {
                if (renderer_ == nullptr || renderer_->backend() != renderer_backend::cpu || renderer_->used_fallback() == false)
                    return;
                if (gpu_abandoned_ == false)
                    __android_log_print(ANDROID_LOG_WARN, log_tag, "renderer fell back to cpu for the rest of this activity");
                gpu_abandoned_ = true;
                vulkan_.reset();
            }

            // 창 크기·안전 영역·배율을 다시 읽어 렌더러와 앱에 알린다.
            void refresh_metrics()
            {
                // 이전 내용 크기는 창 크기를 다시 읽기 **전에** 잰다. 뒤에 재면 안전 영역은 그대로이고 창만 바뀐
                // 크기 변경(화면 분할의 비율 조절)이 "바뀌지 않음"으로 보여 popup이 닫히지도 다시 자리 잡지도 않는다.
                const int previous_window_width { window_width_ };
                const int previous_window_height { window_height_ };
                const edge_insets previous_insets { insets_ };
                const int previous_width { content_width() };
                const int previous_height { content_height() };
                if (app_->window != nullptr)
                {
                    window_width_ = ANativeWindow_getWidth(app_->window);
                    window_height_ = ANativeWindow_getHeight(app_->window);
                }
                insets_ = read_safe_insets(app_->activity, applied_device_.system_bars == system_bars_mode::immersive, applied_device_.draw_under_cutout);
                // 내용 크기가 바뀌면 popup은 새 크기로 다시 자리 잡는다. 닫는 계기는 창 자체가 바뀐
                // 때(회전, 화면 나누기)뿐이다. 키보드는 창이 아니라 안전 영역만 줄인다 — popup 안 검색
                // 칸을 누르면 키보드가 뜨는데, 그것으로 popup이 닫히면 칠 수가 없다.
                if (content_width() != previous_width || content_height() != previous_height)
                {
                    // 창이 사라졌다 다시 생긴 것(홈에서 돌아옴, 화면을 켬)은 사라지기 전 크기와 견준다. 같으면 크기 변경이
                    // 아니고, 뒤에 있는 동안 크기가 바뀌었으면(자유형 창으로 돌아옴) 크기 변경이다.
                    const int before_width { previous_window_width > 0 ? previous_window_width : lost_window_width_ };
                    const int before_height { previous_window_height > 0 ? previous_window_height : lost_window_height_ };
                    const bool window_existed { before_width > 0 && before_height > 0 };
                    if (window_existed && (window_width_ != before_width || window_height_ != before_height))
                        static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_resized));
                    overlay_frame_.reset();
                }
                else if (insets_.left != previous_insets.left || insets_.top != previous_insets.top)
                    place_overlays();
                // 키보드가 올라와 아래가 줄었다. 줄어든 크기로 다시 지은 frame이 오면 초점 칸을
                // 다시 드러내 달라고 보낸다 (`render`).
                if (insets_.bottom > previous_insets.bottom && ime_ != nullptr && ime_->target().has_value())
                    reveal_pending_ = true;
                else if (insets_.bottom < previous_insets.bottom)
                {
                    reveal_pending_ = false;
                    follow_ime_focus_ = false;
                }
                // 표면과 안전 영역이 바뀔 때만 한 줄 남긴다. 기기마다 다른 막대·컷아웃 배치를
                // logcat에서 바로 맞대 보는 자리다.
                __android_log_print(ANDROID_LOG_INFO, log_tag, "surface %dx%d, safe insets %d,%d,%d,%d, scale %.2f", window_width_, window_height_, insets_.left, insets_.top, insets_.right,
                    insets_.bottom, static_cast<double>(scale_));
                if (renderer_ != nullptr)
                {
                    std::u8string error {};
                    // 여기서는 앱에 알리지 않는다. 곧바로 이어지는 그리기가 새 크기로 다시 맞춰 보고, 그것도 안 되면 그때 알린다.
                    if (renderer_->resize(window_width_, window_height_, error) == false)
                        log_error(error);
                    settle_gpu_state();
                }
                dirty_ = true;
                post_metrics();
            }

            [[nodiscard]] int content_width() const noexcept
            {
                return std::max(1, window_width_ - insets_.left - insets_.right);
            }

            [[nodiscard]] int content_height() const noexcept
            {
                return std::max(1, window_height_ - insets_.top - insets_.bottom);
            }

            // 앱에 안전 영역의 크기와 배율을 알린다. 같은 값이면 다시 알리지 않는다.
            void post_metrics()
            {
                if (environment_.delegate == nullptr || window_width_ <= 0 || window_height_ <= 0)
                    return;
                const float width { static_cast<float>(content_width()) };
                const float height { static_cast<float>(content_height()) };
                // 안전 영역 밖의 거리다. 크기가 같아도 이것이 바뀌면 다시 알린다 (막대를 숨김, 돌림).
                const luil::edge_insets outside { static_cast<float>(insets_.left), static_cast<float>(insets_.top), static_cast<float>(insets_.right), static_cast<float>(insets_.bottom) };
                if (width == reported_width_ && height == reported_height_ && scale_ == reported_scale_ && outside == reported_outside_ && system_.reduce_motion == reported_reduce_motion_)
                    return;
                reported_width_ = width;
                reported_height_ = height;
                reported_scale_ = scale_;
                reported_outside_ = outside;
                reported_reduce_motion_ = system_.reduce_motion;
                window_metrics metrics { make_window_metrics(width, height, scale_) };
                metrics.outside = outside;
                metrics.text_scale = scaled_font_size(12.0f) / 12.0f;
                metrics.reduce_motion = system_.reduce_motion;
                const auto make = [&] { return environment_.delegate->make_metrics_message(metrics); };
                if (app_message message { call_app(u8"The window metrics delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message(std::move(message));
            }

            void refresh_system_settings()
            {
                if (jni_ == nullptr)
                    return;
                const jobject context { app_->activity->javaGameActivity };
                if (auto sizes { read_system_font_sizes(*jni_, context, scale_) }; sizes.has_value() && *sizes != system_font_sizes_)
                {
                    system_font_sizes_ = std::move(*sizes);
                    static_cast<void>(set_system_font_sizes(system_font_sizes_));
                    reported_width_ = -1.0f;
                    dirty_ = true;
                }
                if (const auto settings { read_system_input_settings(*jni_, context, scale_) }; settings.has_value())
                    system_input_ = *settings;
                cover_touch_settings();
            }

            // 시스템의 길게 누름 시간과 이동 허용 거리를 앱이 준 터치 설정 위에 덮는다. 앱이 실행 중 바꾼 설정은 남는다.
            void cover_touch_settings()
            {
                if (host_ == nullptr || config_.use_system_touch_settings == false)
                    return;
                // 앱이 설정을 바꾸는 thread에서도 불리므로 값을 복사해 쥔다.
                host_->set_touch_config_overlay([settings = system_input_](const touch_gesture_config& app) { return apply_system_input_settings(app, settings); });
            }

            // 시스템의 애니메이션 배율이 0인지 다시 읽는다. 달라졌으면 다시 그리고 앱에 알린다.
            //  - 크기·배율과 달리 어느 구성 변경으로도 오지 않아, 시작과 보이게 된 때(재개·초점)에 묻는다.
            //  - 변경 관찰(`ContentObserver`)은 Java 클래스가 필요해 쓰지 않는다 (Java 0줄 방침).
            void refresh_reduce_motion()
            {
                if (jni_ == nullptr)
                    return;
                const bool reduced { read_reduce_motion(*jni_, app_->activity->javaGameActivity) };
                if (reduced == system_.reduce_motion)
                    return;
                system_.reduce_motion = reduced;
                dirty_ = true;
                post_metrics();
            }

            // 시스템의 동적 색과 대비 설정을 읽는다. accent는 앱이 테마 목록에 보일 수 있게 프로세스에 세운다.
            void refresh_system_theme()
            {
                if (jni_ == nullptr)
                    return;
                system_.accent = read_dynamic_accent(*jni_, app_->activity->javaGameActivity);
                system_.high_contrast = read_high_contrast(*jni_, app_->activity->javaGameActivity);
            }

            [[nodiscard]] app_message observe_appearance()
            {
                system_.contrast_colors = default_high_contrast_colors(system_.prefers_light);
                try
                {
                    return appearance_observer_.observe(system_, environment_.delegate);
                }
                catch (...)
                {
                    log_error(u8"The system appearance delegate threw an exception.");
                    return {};
                }
            }

            void post_appearance()
            {
                if (app_message message { observe_appearance() }; host_ != nullptr && message.empty() == false)
                    host_->post_app_message(std::move(message));
            }

            // 상태 표시줄·내비게이션 막대의 아이콘을 그린 바탕에 맞춘다. 바뀔 때만 메인 thread에 넘긴다.
            void update_system_bars(const color_theme theme)
            {
                const bool light { theme == color_theme::light || (theme == color_theme::high_contrast && system_.prefers_light) };
                if (system_bars_light_.has_value() && *system_bars_light_ == light)
                    return;
                if (post_to_main_thread([light](JNIEnv& env, const jobject activity) { apply_system_bar_icons(env, activity, light); }))
                    system_bars_light_ = light;
            }

            // 앱이 실은 뒤로 가기 동작을 낸다. 없으면 Activity를 끝낸다.
            //  - 앱의 함수가 던지면 아무 일도 하지 않는다. 받겠다고 한 뒤로 가기를 기본 동작으로 넘기면 화면이 닫힌다.
            void navigate_back()
            {
                if (overlay_frame_ != nullptr && overlay_frame_->back != nullptr)
                {
                    dispatch(call_app(u8"The back action threw an exception.", [this] { return overlay_frame_->back(); }));
                    return;
                }
                finish();
            }

            void post_lifecycle(const app_lifecycle lifecycle)
            {
                if (environment_.delegate == nullptr)
                    return;
                const auto make = [&] { return environment_.delegate->make_lifecycle_message(lifecycle); };
                if (app_message message { call_app(u8"The lifecycle delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
            }

            void finish()
            {
                if (finishing_)
                    return;
                finishing_ = true;
                GameActivity_finish(app_->activity);
            }

            // --- 실행 중 실패 (`app_delegate::on_runtime_failure`) ---

            // 쌓인 실패 하나를 앱에 내고, 끝내는 실패면 Activity를 끝낸다. 루프(`run`)만 부른다.
            //  - 명령 처리(`handle_command`) 안에서는 부르지 않는다. 창을 거두는 명령처럼 glue가 끝나기를 기다리는 것이 있어, 앱의
            //    훅이 도는 만큼 Java 메인 thread가 선다.
            //  - 닫기는 이 루프가 처리하므로 훅이 도는 동안 온 닫기는 저절로 훅 뒤로 미뤄진다.
            void deliver_runtime_failure()
            {
                if (host_->faulted() && failures_.worker_failure_seen() == false)
                    failures_.push_worker_failure(host_->fault_message());
                const auto notify = [this](const runtime_failure& failure) {
                    return environment_.delegate != nullptr && environment_.delegate->on_runtime_failure(*host_, failure);
                };
                if (failures_.deliver(notify, [this](const runtime_failure& failure) { tell_user(failure); }) == false)
                    return;
                exit_code_ = 1;
                finish();
            }

            // 앱이 받지 않은 끝내는 실패를 Toast로 알린다. 다른 host의 알림 상자처럼 실패의 글을 그대로 보인다.
            //  - 상자는 답을 기다리는 동안 그리지 못하는 화면을 붙들어 두어야 한다. Toast는 Activity가 끝나도 시스템이 보인다.
            //  - Toast는 looper가 있는 thread의 것이라 메인 thread에 넘긴다. 이어지는 `finish`도 같은 메인 looper가 받는다. 한 차례에
            //    함께 깨어 `finish`가 먼저 돌아도 Activity는 `onDestroy`까지 Context로 남고, 다리는 그때까지 이 일을 버리지 않는다.
            //  - Activity가 이미 졌으면 다리도 없다. 진단은 쌓을 때 남겼다.
            void tell_user(const runtime_failure& failure) const
            {
                if (app_->destroyRequested != 0)
                    return;
                static_cast<void>(post_to_main_thread([message = failure.message](JNIEnv& env, const jobject activity) { show_long_toast(env, activity, message); }));
            }

            // 표면이 하나라 그리지 못하면 앱을 계속 돌릴 수 없다. 이 뒤로는 그리지 않는다.
            void queue_render_failure(std::u8string error)
            {
                render_failed_ = true;
                failures_.push({ .kind = runtime_failure_kind::render_failed, .message = std::move(error), .fatal = true });
            }

            // 화면 남기기와 녹화는 지원하지 않는다. 요청을 버리지 않고 실패로 답해 앱이 까닭을 알게 한다.
            void refuse_capture(const capture_command& command)
            {
                runtime_failure failure { .kind = runtime_failure_kind::capture_failed, .message = u8"Screen capture and recording are not supported on Android." };
                if (const auto* const shot { std::get_if<capture_request>(&command) }; shot != nullptr)
                {
                    failure.path = shot->path;
                    failure.surface = shot->surface;
                }
                else if (const auto* const record { std::get_if<record_request>(&command) }; record != nullptr)
                {
                    // 멈추는 요청의 경로는 빈다. 시작한 적 없는 녹화다.
                    if (record->command == record_command::start)
                        failure.path = record->path;
                    failure.surface = record->surface;
                }
                failures_.push(std::move(failure));
            }

            [[nodiscard]] bool can_render() const noexcept
            {
                return renderer_ != nullptr && render_failed_ == false;
            }

            // 권한의 상태를 다시 읽는다. `deliver`이고 묻는 것의 답이 났으면 앱에 알리고 줄의 다음 것을 묻는다.
            void refresh_permissions(const bool deliver)
            {
                const int api_level { android_get_device_api_level() };
                for (const app_permission permission : { app_permission::local_network, app_permission::notifications })
                {
                    const char* const name { android_permission_name(permission, api_level, target_sdk_) };
                    permission_state state { permission_state::not_required };
                    if (name != nullptr)
                        state = jni_ != nullptr && has_permission(*jni_, app_->activity->javaGameActivity, name) ? permission_state::granted : permission_state::denied;
                    permissions_->state(permission).store(state);
                }
                if (deliver == false)
                    return;
                const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
                const std::optional<app_permission> answered { permissions_->asks.answered(now) };
                if (answered.has_value() == false)
                    return;
                post_permission_answer(*answered);
                const auto ask { [this](const app_permission next) { return permissions_->ask(next, target_sdk_); } };
                for (const app_permission skipped : permissions_->asks.advance(now, ask))
                    post_permission_answer(skipped);
            }

            void post_permission_answer(const app_permission permission)
            {
                if (environment_.delegate == nullptr || host_ == nullptr)
                    return;
                const permission_state state { permissions_->state(permission).load() };
                const auto make = [&] { return environment_.delegate->make_permission_message(permission, state); };
                if (app_message message { call_app(u8"The permission delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message(std::move(message));
            }

            // 이 Activity를 세운 intent에 알림 id가 실렸으면 `launched` 눌림으로 대기열에 넣는다 (os-notification-design.md 결정 5).
            //  - 최근 앱에서 다시 연 것(`FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY`)은 옛 intent를 다시 받은 것이라 내지 않는다.
            //  - 읽은 extra는 지운다. Activity가 같은 intent로 다시 서도 같은 프로세스에서 두 번 내지 않는다.
            void take_launch_notification()
            {
                if (jni_ == nullptr || app_->activity == nullptr)
                    return;
                JNIEnv& env { *jni_ };
                const jni_local_frame frame { env };
                if (frame.pushed() == false)
                    return;
                const jobject activity { app_->activity->javaGameActivity };
                const jclass activity_type { env.GetObjectClass(activity) };
                const jmethodID get_intent { env.GetMethodID(activity_type, "getIntent", "()Landroid/content/Intent;") };
                if (jni_failed(env) || get_intent == nullptr)
                    return;
                const jobject intent { env.CallObjectMethod(activity, get_intent) };
                if (jni_failed(env) || intent == nullptr)
                    return;
                const jclass intent_type { env.GetObjectClass(intent) };
                const jmethodID get_extra { env.GetMethodID(intent_type, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;") };
                if (jni_failed(env) || get_extra == nullptr)
                    return;
                const jmethodID remove_extra { env.GetMethodID(intent_type, "removeExtra", "(Ljava/lang/String;)V") };
                if (jni_failed(env) || remove_extra == nullptr)
                    return;
                const jmethodID get_flags { env.GetMethodID(intent_type, "getFlags", "()I") };
                if (jni_failed(env) || get_flags == nullptr)
                    return;
                const jstring name { env.NewStringUTF(notification_extra_name) };
                if (jni_failed(env) || name == nullptr)
                    return;
                const auto value { static_cast<jstring>(env.CallObjectMethod(intent, get_extra, name)) };
                if (jni_failed(env) || value == nullptr)
                    return;
                const jint flags { env.CallIntMethod(intent, get_flags) };
                const bool from_history { jni_failed(env) == false && (flags & intent_flag_launched_from_history) != 0 };
                const char* const characters { env.GetStringUTFChars(value, nullptr) };
                // 글을 얻지 못하면 `OutOfMemoryError`가 남는다. 아래의 `removeExtra` 호출 전에 거둔다.
                if (characters == nullptr)
                    static_cast<void>(jni_failed(env));
                std::u8string id {};
                if (characters != nullptr)
                {
                    id = utf8_from_modified_utf8(characters);
                    env.ReleaseStringUTFChars(value, characters);
                }
                env.CallVoidMethod(intent, remove_extra, name);
                static_cast<void>(jni_failed(env));
                if (from_history || notification_id_valid(id) == false)
                    return;
                notification_event event { notification_event_kind::activated, std::move(id) };
                event.launched = true;
                notifications_.push(std::move(event));
            }

            // 대기열의 알림 사건을 앱에 낸다. 게시하지 못한 사건은 되돌려 다음 초점에서 다시 낸다.
            void deliver_notification_events()
            {
                if (host_ == nullptr || environment_.delegate == nullptr)
                    return;
                const auto make = [this](const notification_event& event) { return environment_.delegate->make_notification_message(event); };
                const auto post = [this](app_message message) { return host_->post_app_message_ticketed(std::move(message)); };
                const notification_delivery delivery { luil::deliver_notification_events(notifications_, make, post) };
                if (delivery.failed_calls > 0)
                    log_error(u8"The notification delegate threw an exception.");
            }

            [[nodiscard]] int poll_timeout() const
            {
                // 알릴 실패가 남았으면 다음 이벤트를 기다리지 않는다.
                if (failures_.pending())
                    return 0;
                // 물은 권한을 다시 볼 때까지만 잔다.
                if (const auto recheck { permissions_->asks.answer_deadline() }; recheck.has_value())
                {
                    const auto remaining { std::chrono::duration_cast<std::chrono::milliseconds>(*recheck - std::chrono::steady_clock::now()) };
                    const int limit { static_cast<int>(std::clamp<std::chrono::milliseconds::rep>(remaining.count(), 0, 1000)) };
                    const int rest { poll_timeout_without_permissions() };
                    return rest < 0 ? limit : std::min(rest, limit);
                }
                return poll_timeout_without_permissions();
            }

            [[nodiscard]] int poll_timeout_without_permissions() const
            {
                if (can_render() == false)
                    return -1;
                if (dirty_)
                    return 0;
                // 그림의 예고, 초점 요청의 기한, IME 확정을 기다리는 끝 가운데 이른 쪽까지만 잔다.
                std::optional<std::chrono::steady_clock::time_point> wake { update_deadline_ };
                if (const auto deadline { focus_tracker_.deadline() }; deadline.has_value())
                    wake = wake.has_value() ? std::min(*wake, *deadline) : *deadline;
                if (const auto deadline { ime_ != nullptr ? ime_->focus_wait_deadline() : std::nullopt }; deadline.has_value())
                    wake = wake.has_value() ? std::min(*wake, *deadline) : *deadline;
                if (wake.has_value() == false)
                    return -1;
                const auto remaining { std::chrono::duration_cast<std::chrono::milliseconds>(*wake - std::chrono::steady_clock::now()) };
                return static_cast<int>(std::clamp<std::chrono::milliseconds::rep>(remaining.count(), 0, 60'000));
            }

            void drain_wake() const
            {
                std::uint64_t count { 0 };
                while (read(wake_fd_, &count, sizeof(count)) == static_cast<ssize_t>(sizeof(count)))
                {
                }
            }

            // input thread가 큐에 넣은 명령을 UI thread에서 실행한다.
            void execute_host_commands()
            {
                for (const ui_command command : host_->take_ui_commands())
                {
                    // 창 하나가 화면을 덮으므로 최소화·최대화·전체 화면은 뜻이 없다.
                    // 닫기와 끝내기는 Activity를 끝낸다 (창이 하나라 둘이 같다).
                    if (command == ui_command::window_close || command == ui_command::application_exit)
                        finish();
                    else if (command == ui_command::text_edit_menu)
                        open_edit_menu();
                    else if (command == ui_command::window_toggle_fullscreen)
                        warn_fullscreen_command();
                }
                for (const app_ui_command& command : host_->take_app_ui_commands())
                    execute_app_command(command);
                for (const clipboard_request& request : host_->take_clipboard_requests())
                    execute_clipboard(request);
                for (const capture_command& command : host_->take_capture_requests())
                    refuse_capture(command);
            }

            // 앱의 명령 하나를 낸다. 던진 명령만 버리고 함께 꺼낸 나머지는 이어진다.
            void execute_app_command(const app_ui_command& command)
            {
                if (environment_.delegate != nullptr)
                    call_app(u8"The app UI command delegate threw an exception.", [&] { environment_.delegate->execute_app_ui_command(*host_, command); });
            }

            // 전체 화면 전환이 없다. 단추가 듣지 않는 까닭을 한 번 남긴다.
            void warn_fullscreen_command()
            {
                if (warned_fullscreen_command_)
                    return;
                warned_fullscreen_command_ = true;
                log_error(u8"ui_command::window_toggle_fullscreen is not supported on Android and is ignored.");
            }

            // glue가 모아 둔 입력을 luil 입력 이벤트로 옮겨 input thread에 보낸다.
            void process_input()
            {
                android_input_buffer* const inputs { android_app_swap_input_buffers(app_) };
                if (inputs == nullptr)
                    return;
                // tree는 안전 영역에서 그려지므로 창 좌표에서 그 원점을 뺀다.
                const surface_mapping mapping { static_cast<float>(insets_.left), static_cast<float>(insets_.top), scale_ };
                for (std::uint64_t index { 0 }; index < inputs->motionEventsCount; ++index)
                    post_events(input_.translate(copy_motion(inputs->motionEvents[index]), mapping));
                for (std::uint64_t index { 0 }; index < inputs->keyEventsCount; ++index)
                {
                    const GameActivityKeyEvent& key { inputs->keyEvents[index] };
                    // 뒤로 가기는 popup이 떠 있거나 앱이 받겠다고 했을 때만 여기로 온다
                    // (`key_event_filter`). 떼는 순간(취소한 뗌은 뺀다) Esc처럼 popup을 닫고, 닫을 popup이 없으면 앱의
                    // 뒤로 가기 동작을, 그것도 없으면 뒤로 가기의 기본 동작을 한다.
                    if (key.keyCode == AKEYCODE_BACK)
                    {
                        if (back_key_released(key.action, key.flags) && dismiss_popups(popup_dismiss_reason::escape_key) == false)
                            navigate_back();
                        continue;
                    }
                    // Esc가 popup을 닫았으면 키를 삼킨다 (Win32와 같다).
                    if (key.keyCode == AKEYCODE_ESCAPE && key.action == AKEY_EVENT_ACTION_DOWN && dismiss_popups(popup_dismiss_reason::escape_key))
                        continue;
                    // 키 잡기 칸이 초점을 가졌거나 메뉴 막대가 선 동안은 글자 키도 키로 보낸다 (`ui_element::set_key_capture`,
                    // `interaction_snapshot::menu_keys`).
                    const interaction_snapshot interaction { host_->acquire_interaction() };
                    input_.set_key_capture(interaction.key_capture || interaction.menu_keys);
                    post_events(input_.translate(copy_key(key)));
                }
                android_app_clear_motion_events(inputs);
                android_app_clear_key_events(inputs);
            }

            void post_events(std::vector<raw_input_event> events)
            {
                // 앱은 새 frame 없이도 터치 설정을 바꾼다. popup의 흘리기가 옛 설정으로 서지 않게 보내기 전에 맞춘다.
                router_.follow_touch_config(host_->touch_config_in_effect());
                for (raw_input_event& event : events)
                {
                    if (route_edit_menu(event))
                        continue;
                    // 겹쳐 그린 popup의 자리면 그 표면 id와 popup 좌표를 싣는다.
                    routed_input routed { router_.route(std::move(event)) };
                    // popup 밖의 누름·휠은 닫는 계기다. 누름·휠 자체는 그대로 간다 (Win32와 같다).
                    //  - 누름이 닫았으면 그 누름에 싣는다. 앱이 닫힌 frame을 누름보다 먼저 게시해도 controller가 여는 요소를
                    //    다시 열지 않는다 (menu-focus-fixes-design.md의 X-4).
                    const bool closed_popup { routed.pressed_outside && dismiss_popups(popup_dismiss_reason::pointer_press_outside) };
                    if (routed.wheel_outside)
                        static_cast<void>(dismiss_popups(popup_dismiss_reason::wheel_scrolled));
                    if (routed.scroll.has_value())
                        scroll_overlay(*routed.scroll);
                    for (raw_input_event& value : routed.events)
                    {
                        if (auto* const pressed { std::get_if<pointer_pressed_event>(&value) }; pressed != nullptr)
                            pressed->closed_popup = closed_popup;
                        // 조합 중의 누름은 조합을 먼저 확정한다 (Windows 표면과 같다). 확정 글이 앱 inbox에 먼저
                        // 들어가야 누름·탭이 낸 caret 이동과 끌기 선택이 그 글 위에 선다 — 미루면 caret 이동이
                        // 조합 표시에 가려지고, 조합이 끝날 때의 replace_all이 caret을 조합 끝으로 되돌린다.
                        if (std::holds_alternative<pointer_pressed_event>(value) && ime_ != nullptr && ime_->composing())
                            ime_->commit_composition();
                        // 키보드를 내린 뒤 초점을 가진 텍스트 칸을 다시 누르면 키보드를 다시 띄운다.
                        if (const auto* const released { std::get_if<pointer_released_event>(&value) }; released != nullptr && released->device != pointer_device::mouse)
                            request_keyboard_at(released->surface, released->x, released->y);
                        post_ticketed_input(std::move(value));
                    }
                }
            }

            // 글을 바꿀 수 있는 입력(키, 글자)에 표를 달아 보내고 IME에도 알린다. 그 답이 돌아오기 전에 시작한 조합을 앱이 바꾼
            // 글로 보고 버리지 않는다. 다른 입력은 그대로 보낸다.
            void post_ticketed_input(raw_input_event event)
            {
                std::uint64_t ticket { 0 };
                if (auto* const key { std::get_if<key_pressed_event>(&event) }; key != nullptr)
                    ticket = key->report_ticket = ++last_input_ticket_;
                else if (auto* const character { std::get_if<character_typed_event>(&event) }; character != nullptr)
                    ticket = character->report_ticket = ++last_input_ticket_;
                host_->post_raw_input(std::move(event));
                if (ime_ != nullptr)
                    ime_->note_key(ticket);
            }

            // 글을 바꾸는 메시지를 앱에 곧바로 보낸 뒤다.
            void note_posted_edit()
            {
                if (ime_ != nullptr)
                    ime_->note_posted_edit();
            }

            void close_edit_menu()
            {
                edit_menu_.reset();
                publish_process_value(popups_visible, overlays_.empty() == false);
                dirty_ = true;
            }

            void open_edit_menu()
            {
                const interaction_snapshot interaction { host_->acquire_interaction() };
                // 한 번만 묻는다. 물을 때마다 앱의 정책을 불러, 다시 물은 답은 던져서 비거나 달라질 수 있다.
                const std::optional<text_input_target> target { focused_text_target() };
                if (target.has_value() == false)
                    return;
                // 조합 중이면 먼저 확정한다. 그 뒤 전체 선택을 같은 앱 inbox에 넣는다.
                if (ime_->composing())
                {
                    ime_->commit_composition();
                    if (environment_.policy != nullptr)
                        dispatch_text_edit(text_edit_request { .target = *target, .command = text::text_edit_command::select_all });
                    note_posted_edit();
                }
                edit_menu_ = edit_menu_state { .target = interaction.focused_input, .surface = interaction.focused_surface };
                update_edit_menu();
                dirty_ = true;
            }

            void update_edit_menu()
            {
                if (edit_menu_.has_value() == false)
                    return;
                const interaction_snapshot interaction { host_->acquire_interaction() };
                const text_location location { focused_text_location() };
                const auto value { location.element != nullptr ? location.element->text_input() : std::nullopt };
                if (interaction.focused_input != edit_menu_->target || interaction.focused_surface != edit_menu_->surface || value.has_value() == false || location.element->focusable() == false)
                {
                    close_edit_menu();
                    return;
                }
                // 편집 칸을 그리는 스타일이다. 읽는 차례도 그리기와 같다 (`frame_style`): tree, `ui_frame::style`, 비면 내장.
                std::shared_ptr<const ui_style> style { location.tree->style() };
                if (style == nullptr)
                    if (const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() }; frame != nullptr)
                        style = frame->style;
                const int width { std::min(content_width(), static_cast<int>(std::ceil(288.0f * scale_))) };
                const int height { std::min(content_height(), static_cast<int>(std::ceil(text_edit_menu_height(text_edit_menu_has_link(*value), style.get()) * scale_))) };
                const std::string os_language { user_ui_language() };
                edit_menu_->tree = make_text_edit_menu(*value, text_edit_menu_strings(std::u8string { os_language.begin(), os_language.end() }), static_cast<float>(width), static_cast<float>(height), scale_, std::move(style));
                const rect_f anchor { location.element->bounds() };
                const int left { static_cast<int>(std::lround(location.origin_x + anchor.x + (anchor.width - static_cast<float>(width)) / 2.0f)) };
                const int below { static_cast<int>(std::lround(location.origin_y + anchor.y + anchor.height + 4.0f * scale_)) };
                const int above { static_cast<int>(std::lround(location.origin_y + anchor.y - static_cast<float>(height) - 4.0f * scale_)) };
                edit_menu_->bounds = { std::clamp(left, insets_.left, insets_.left + content_width() - width),
                    std::clamp(below + height <= insets_.top + content_height() ? below : above, insets_.top, insets_.top + content_height() - height), width, height
                };
                publish_process_value(popups_visible, true);
            }

            void execute_edit_menu(const std::u8string& key)
            {
                const auto target { focused_text_target() };
                const text_location location { focused_text_location() };
                const auto value { location.element != nullptr ? location.element->text_input() : std::nullopt };
                if (target.has_value() == false || value.has_value() == false || value->composing || environment_.policy == nullptr)
                    return;
                if (key == u8"copy" || key == u8"cut")
                {
                    if (value->secret || value->caret == value->anchor || jni_ == nullptr)
                        return;
                    const auto copy { copy_text_selection(*target, *value, key == u8"cut") };
                    if (copy.text.empty() || copy_text_to_clipboard(*jni_, app_->activity->javaGameActivity, copy.text) == false)
                        return;
                    if (const auto edit { complete_text_copy(copy, true) })
                        dispatch_text_edit(*edit, u8"The cut policy threw an exception.");
                    note_posted_edit();
                }
                else if (key == u8"paste")
                    execute_clipboard(clipboard_paste_request { *target, value->multiline });
                else if (key == u8"all")
                {
                    dispatch_text_edit(text_edit_request { .target = *target, .command = text::text_edit_command::select_all });
                    note_posted_edit();
                    dirty_ = true;
                    return;
                }
                else if (key == u8"copy-link")
                {
                    if (value->link.empty() || jni_ == nullptr || copy_text_to_clipboard(*jni_, app_->activity->javaGameActivity, value->link) == false)
                        return;
                }
                else if (key == u8"open-link")
                {
                    if (value->link.empty() || value->activate_link == nullptr || *value->activate_link == nullptr)
                        return;
                    dispatch(call_app(u8"The link handler threw an exception.", [&value] { return (*value->activate_link)(value->link); }));
                }
                close_edit_menu();
            }

            // 메뉴는 텍스트 초점을 옮기지 않는다. 메뉴 안에서 새로 시작한 접촉만 잡는다.
            bool route_edit_menu(const raw_input_event& event)
            {
                if (edit_menu_.has_value() == false)
                    return false;
                update_edit_menu();
                if (edit_menu_.has_value() == false)
                    return false;
                const auto hit = [this](const float x, const float y) -> ui_element_id {
                    const pixel_rect bounds { edit_menu_->bounds };
                    const ui_element* const element { edit_menu_->tree->hit_test(x + static_cast<float>(insets_.left - bounds.x), y + static_cast<float>(insets_.top - bounds.y)) };
                    return element != nullptr && element->enabled() && element->id().kind == ui_element_kind::menu_item ? element->id() : ui_element_id {};
                };
                if (const auto* const press { std::get_if<pointer_pressed_event>(&event) }; press != nullptr)
                {
                    const pixel_rect bounds { edit_menu_->bounds };
                    const float x { press->x + static_cast<float>(insets_.left) };
                    const float y { press->y + static_cast<float>(insets_.top) };
                    if (x < bounds.x || y < bounds.y || x >= bounds.x + bounds.width || y >= bounds.y + bounds.height)
                    {
                        close_edit_menu();
                        return false;
                    }
                    edit_menu_->pressed = hit(press->x, press->y);
                    edit_menu_->capture = { { press->device, press->pointer_id } };
                    dirty_ = true;
                    return true;
                }
                if (const auto* const move { std::get_if<pointer_moved_event>(&event) }; move != nullptr && edit_menu_->capture == std::pair { move->device, move->pointer_id })
                {
                    if (hit(move->x, move->y) != edit_menu_->pressed)
                        edit_menu_->pressed = {};
                    dirty_ = true;
                    return true;
                }
                if (const auto* const release { std::get_if<pointer_released_event>(&event) }; release != nullptr && edit_menu_->capture == std::pair { release->device, release->pointer_id })
                {
                    const ui_element_id pressed { edit_menu_->pressed };
                    const bool activate { pressed != ui_element_id {} && hit(release->x, release->y) == pressed };
                    edit_menu_->capture.reset();
                    edit_menu_->pressed = {};
                    dirty_ = true;
                    if (activate)
                        execute_edit_menu(pressed.owner);
                    return true;
                }
                if (const auto* const cancel { std::get_if<pointer_cancelled_event>(&event) }; cancel != nullptr && edit_menu_->capture == std::pair { cancel->device, cancel->pointer_id })
                {
                    close_edit_menu();
                    return true;
                }
                if (std::holds_alternative<key_pressed_event>(event) || std::holds_alternative<character_typed_event>(event) || std::holds_alternative<mouse_wheel_event>(event))
                    close_edit_menu();
                return false;
            }

            void process_file_dialog()
            {
                if (host_ == nullptr)
                    return;
                const auto frame { host_->acquire_frame() };
                if (frame == nullptr)
                    return;
                if (frame->file_dialog.has_value() == false)
                {
                    file_dialog_gate_.idle();
                    return;
                }
                // id 없는 요청은 Win32와 같이 실패로 답한다 (file_dialog_gate.h).
                auto result { file_dialog_gate_.rejection(*frame->file_dialog) };
                if (result.has_value() == false)
                {
                    if (file_dialog_gate_.try_begin(frame->file_dialog->id) == false)
                        return;
                    result.emplace(frame->file_dialog->id, file_dialog_status::unsupported);
                }
                if (environment_.delegate != nullptr)
                {
                    // 던져도 아래에서 차례를 닫는다. 다음 대화상자의 요청을 받아야 한다.
                    const auto make = [&] { return environment_.delegate->make_file_dialog_message(*result); };
                    host_->post_file_dialog_message(call_app(u8"The file dialog delegate threw an exception.", make));
                }
                file_dialog_gate_.finish();
            }

            // 게시된 초점 요청을 받고, 대상이 섰으면 한 번 이행한다 (deferred-focus-design.md).
            //  - 창이 하나라 표면은 주 표면과 그 위의 popup뿐이다.
            //  - 활성화는 지원하지 않는다. Activity를 앞으로 세우는 것은 앱의 Java 쪽 일이고 luil은 Java 코드를
            //    싣지 않는다. 활성화만의 요청(대상이 빈 것)은 곧바로 이행한 것으로 알린다.
            void process_focus_request()
            {
                if (host_ == nullptr)
                    return;
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
                const std::optional<focus_request> published { frame != nullptr ? frame->focus : std::nullopt };
                const auto ready = [this, &frame](const focus_request& request) {
                    if (request.target == ui_element_id {})
                        return true;
                    const ui_tree* tree { nullptr };
                    if (request.surface.empty())
                        tree = frame != nullptr ? frame->tree.get() : nullptr;
                    else if (const overlay_entry* const overlay { find_overlay(request.surface) }; overlay != nullptr)
                        tree = overlay->tree.get();
                    if (tree == nullptr || focus_target_ready(*tree, request.target) == false)
                        return false;
                    const auto interaction { host_->acquire_interaction() };
                    return ime_ == nullptr
                        || (interaction.focused_input == request.target && interaction.focused_surface == request.surface)
                        || ime_->prepare_focus_change()
                    ;
                };
                const focus_request_tracker::step step { focus_tracker_.advance(published, now, ready) };
                if (step.fulfil.has_value() && step.fulfil->target != ui_element_id {})
                    host_->post_raw_input(access_focus_event { step.fulfil->target, step.fulfil->surface, now });
                if (frame != nullptr && frame->focus_report != nullptr)
                    for (const focus_request_tracker::report& report : step.reports)
                    {
                        const auto make = [&] { return frame->focus_report(report.id, report.outcome); };
                        if (app_message message { call_app(u8"The focus report factory threw an exception.", make) }; message.empty() == false)
                            host_->post_app_message(std::move(message));
                    }
            }

            // frame의 popup을 주 표면 위의 layer로 세운다. frame이 바뀔 때만 다시 세운다.
            //  - 자리는 앵커 기준 논리 픽셀이다. 앵커 사슬이 주 표면에서 끝나는 popup을 그린다 — 보조 창이
            //    없으니 다른 앵커는 붙을 곳이 없다.
            //  - 화면 밖으로 나가면 안으로 들인다. 앱 모델의 자리는 바꾸지 않는다.
            //  - 새 frame이 같은 popup을 실으면 닫자고 한 표식을 푼다 (Win32 `popup_surface::adopt`와 같다).
            void update_overlays()
            {
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                overlay_frame_ticket_ = host_->acquired_frame_ticket();
                if (frame == overlay_frame_ && frame != nullptr)
                    return;
                // router의 자리가 앞 frame의 tree를 가리킨다 (스타일은 자리가 함께 쥔다). 끝에서 자리를 다시 넘길 때까지 놓지 않는다.
                const std::shared_ptr<const ui_frame> previous_frame { std::exchange(overlay_frame_, frame) };
                auto previous { std::move(overlays_) };
                overlays_.clear();
                if (frame != nullptr)
                {
                    const float scale { scale_ };
                    const int limit_width { content_width() };
                    const int limit_height { content_height() };
                    std::vector<popup_placement> logical {};
                    for (const auto& popup : frame->popups)
                        logical.push_back({ popup.id, 0, 0, popup.tree != nullptr && popup.width > 0.0f ? 1 : 0, popup.height > 0.0f ? 1 : 0, popup.anchor });
                    const std::vector<std::u8string> roots { u8"" };
                    for (const auto index : order_popup_placements(logical, roots))
                    {
                        const ui_popup& popup { frame->popups[index] };
                        const int width { std::min(limit_width, static_cast<int>(std::lround(popup.width * scale))) };
                        const int full_height { static_cast<int>(std::lround(popup.height * scale)) };
                        const int height { std::min(limit_height, full_height) };
                        const float maximum { static_cast<float>(full_height - height) };
                        const auto old { std::ranges::find(previous, popup.id, &overlay_entry::id) };
                        const float offset { old != previous.end() ? std::clamp(old->scroll_y, 0.0f, maximum) : 0.0f };
                        const std::optional<rect_f> reported_bounds { popup.placed != nullptr && old != previous.end() && old->anchor == popup.anchor
                            ? old->reported_bounds : std::nullopt
                        };
                        overlays_.push_back(overlay_entry {
                            popup.id, popup.tree, { 0, 0, width, height }, popup.border, popup.dismiss, false, popup.anchor
                            , static_cast<int>(std::lround(popup.x * scale)), static_cast<int>(std::lround(popup.y * scale)), offset, maximum
                            , old != previous.end() ? old->followed : std::nullopt, popup.placed, reported_bounds
                        });
                        overlay_entry& added { overlays_.back() };
                        if (old != previous.end() && old->anchor == popup.anchor)
                            added.metrics = std::move(old->metrics);
                        added.metrics.adopt(popup.metrics);
                        added.measured = popup_metrics { static_cast<float>(width), static_cast<float>(height), static_cast<float>(std::lround(popup.width * scale)),
                            static_cast<float>(full_height), scale
                        };
                    }
                    if (frame->windows.empty() == false && warned_windows_ == false)
                    {
                        warned_windows_ = true;
                        log_error(u8"Secondary windows (ui_frame::windows) are not supported on Android and are ignored.");
                    }
                    if (frame->docked_surfaces.empty() == false && warned_docked_ == false)
                    {
                        warned_docked_ = true;
                        log_error(u8"Docked surfaces (ui_frame::docked_surfaces) are not supported on Android and are ignored.");
                    }
                    if ((frame->fullscreen.value_or(false) || frame->topmost.value_or(false)) && warned_window_state_ == false)
                    {
                        warned_window_state_ = true;
                        log_error(u8"ui_frame::fullscreen and ui_frame::topmost are not supported on Android and are ignored.");
                    }
                    report_webviews(*frame);
                }
                for (auto& old : previous)
                    if (old.anchor.empty() == false && std::none_of(overlays_.begin(), overlays_.end(), [&old](const auto& entry) { return entry.id == old.anchor; }))
                        static_cast<void>(dismiss_popup(old, popup_dismiss_reason::anchor_closed));
                place_overlays();
                publish_process_value(popups_visible, overlays_.empty() == false || edit_menu_.has_value());
                publish_process_value(back_claimed, frame != nullptr && frame->back != nullptr);
                apply_device_request(frame != nullptr ? frame->device : device_request {});
                dirty_ = true;
            }

            // 웹뷰 host가 없다. 실린 웹뷰마다 `creation_failed`를 한 번 알려 앱이 대신할 길을 타게 한다. frame이 바뀔 때마다
            // 불러 목록에서 빠진 것을 잊는다.
            void report_webviews(const ui_frame& frame)
            {
                std::vector<unhosted_webview> rows {};
                rows.reserve(frame.webviews.size());
                for (const ui_webview& want : frame.webviews)
                    rows.push_back(unhosted_webview { &want });
                for (auto& [source, event] : report_unhosted_webviews(unhosted_webviews_, rows, u8"Web views are not supported on Android."))
                {
                    log_error(u8"A web view (ui_frame::webviews) was not created. Web views are not supported on Android.");
                    if (source->on_event == nullptr)
                        continue;
                    try
                    {
                        if (app_message message { source->on_event(std::move(event)) }; message.empty() == false)
                            host_->post_app_message(std::move(message));
                    }
                    catch (...)
                    {
                        log_error(u8"The webview event handler threw an exception.");
                    }
                }
            }

            void place_overlays()
            {
                const int limit_width { content_width() };
                const int limit_height { content_height() };
                std::vector<overlay_area> areas {};
                areas.reserve(overlays_.size());
                for (overlay_entry& entry : overlays_)
                {
                    const overlay_entry* const parent { entry.anchor.empty() ? nullptr : find_overlay(entry.anchor) };
                    const int origin_x { parent != nullptr ? parent->bounds.x - insets_.left : 0 };
                    const float origin_y { parent != nullptr ? parent->content_origin_y() - static_cast<float>(insets_.top) : 0.0f };
                    int desired_x { origin_x + entry.anchor_x };
                    if (parent != nullptr && desired_x + entry.bounds.width > limit_width)
                        desired_x = origin_x - entry.bounds.width;
                    const int x { std::clamp(desired_x, 0, limit_width - entry.bounds.width) };
                    const int y { std::clamp(static_cast<int>(std::lround(origin_y + static_cast<float>(entry.anchor_y))), 0, limit_height - entry.bounds.height) };
                    entry.bounds.x = insets_.left + x;
                    entry.bounds.y = insets_.top + y;
                    areas.push_back(overlay_area {
                        entry.id, { static_cast<float>(x), static_cast<float>(y), static_cast<float>(entry.bounds.width), static_cast<float>(entry.bounds.height) }
                        , entry.scroll_y, entry.max_scroll_y, entry.tree.get(), scale_, overlay_frame_ != nullptr ? overlay_frame_->style : nullptr
                    });
                    if (entry.placed != nullptr)
                    {
                        // 자식 popup의 기준은 부모의 보이는 판이 아니라 스크롤을 적용한 내용 원점이다.
                        const rect_f bounds { (x - origin_x) / scale_, (y - origin_y) / scale_, entry.bounds.width / scale_, entry.bounds.height / scale_ };
                        if (entry.reported_bounds != bounds)
                        {
                            entry.reported_bounds = bounds;
                            const auto make = [&] { return entry.placed(bounds); };
                            if (app_message message { call_app(u8"The popup placement factory threw an exception.", make) }; message.empty() == false)
                                host_->post_app_message(std::move(message));
                        }
                    }
                    if (host_ != nullptr)
                    {
                        const auto make = [&entry] { return entry.metrics.take(entry.measured); };
                        if (app_message message { call_app(u8"The popup metrics factory threw an exception.", make) }; message.empty() == false)
                            host_->post_app_message(std::move(message));
                    }
                }
                router_.set_areas(std::move(areas));
            }

            void scroll_overlay(const overlay_scroll& scroll)
            {
                const auto entry { std::ranges::find(overlays_, scroll.surface, &overlay_entry::id) };
                if (entry == overlays_.end() || entry->scroll_y == scroll.offset)
                    return;
                entry->scroll_y = scroll.offset;
                // 자식 popup은 부모 tree를 앵커로 삼으므로 부모의 새 내용 원점을 따라간다.
                place_overlays();
                dirty_ = true;
            }

            void reveal_overlay_focus(const interaction_snapshot& interaction, const bool ime_reveal)
            {
                bool moved { false };
                for (overlay_entry& entry : overlays_)
                {
                    if (entry.max_scroll_y <= 0.0f)
                        continue;
                    const auto local { interaction_for_surface(interaction, entry.id) };
                    const bool show_text { follow_ime_focus_ && local.focused_input != ui_element_id {} };
                    ui_element_id target { show_text ? local.focused_input : local.menu_highlight };
                    if (target == ui_element_id {} && local.focus_visible)
                        target = local.focused;
                    const ui_element* const element { entry.tree->find(target) };
                    const auto bounds { element != nullptr ? entry.tree->visible_bounds(*element) : std::nullopt };
                    if (target == ui_element_id {} || bounds.has_value() == false)
                    {
                        entry.followed.reset();
                        continue;
                    }
                    const overlay_entry::followed_focus next { target, bounds->y, bounds->height, entry.bounds.height };
                    if ((ime_reveal == false || show_text == false) && entry.followed == next)
                        continue;
                    entry.followed = next;
                    const float height { static_cast<float>(entry.bounds.height) };
                    if (target == local.hovered && show_text == false && bounds->y < entry.scroll_y + height && bounds->y + bounds->height > entry.scroll_y)
                        continue;
                    const float offset { overlay_scroll_to_show(entry.scroll_y, entry.max_scroll_y, height, *bounds) };
                    if (offset != entry.scroll_y)
                    {
                        entry.scroll_y = offset;
                        moved = true;
                    }
                }
                if (moved)
                    place_overlays();
            }

            // 앱이 기기에 바라는 것 중 바뀐 것만 플랫폼에 옮긴다 (device-request-design.md).
            //  - "시스템을 따름"에서 시작한다. 앱이 아무것도 싣지 않으면 매니페스트가 정한 방향을 건드리지 않는다.
            void apply_device_request(const device_request& request)
            {
                if (request.orientation != applied_device_.orientation)
                {
                    // 매니페스트의 방향은 메인 thread에서 처음 바꿀 때 읽어 둔다. 메인 thread의 일은 차례로
                    // 돌아 그 칸을 엇갈려 쓰지 않는다.
                    if (post_to_main_thread(
                            [request = request.orientation, original = original_orientation_](JNIEnv& env, const jobject activity) { apply_screen_orientation(env, activity, request, *original); }))
                        applied_device_.orientation = request.orientation;
                }
                // 막대와 컷아웃은 안전 영역의 셈에도 든다. 바뀌면 다시 재어 앱에 알린다. 숨긴 막대는 요청한
                // 순간부터 세지 않고, 다시 보인 막대는 시스템이 알려 오는 대로 센다.
                bool remeasure { false };
                if (request.system_bars != applied_device_.system_bars)
                {
                    if (post_to_main_thread([mode = request.system_bars](JNIEnv& env, const jobject activity) { apply_system_bars(env, activity, mode); }))
                    {
                        applied_device_.system_bars = request.system_bars;
                        remeasure = true;
                    }
                }
                if (request.draw_under_cutout != applied_device_.draw_under_cutout)
                {
                    applied_device_.draw_under_cutout = request.draw_under_cutout;
                    remeasure = true;
                }
                if (remeasure)
                    refresh_metrics();
                if (request.volume_keys != applied_device_.volume_keys)
                {
                    applied_device_.volume_keys = request.volume_keys;
                    update_volume_keys();
                }
            }

            // 키 필터가 볼륨 키를 앱에 줄지를 정한다. 앱이 받겠다고 했고 보이는 동안만이다.
            void update_volume_keys() const
            {
                publish_process_value(volume_keys_claimed, applied_device_.volume_keys && visible_);
            }

            // 몰입 모드를 다시 건다. 시스템이 다시 보인 막대를 앱의 요청대로 되돌린다.
            void restore_system_bars()
            {
                if (applied_device_.system_bars == system_bars_mode::immersive)
                    static_cast<void>(post_to_main_thread([](JNIEnv& env, const jobject activity) { apply_system_bars(env, activity, system_bars_mode::immersive); }));
            }

            [[nodiscard]] const overlay_entry* find_overlay(const std::u8string& id) const
            {
                const auto found { std::ranges::find_if(overlays_, [&id](const overlay_entry& entry) { return entry.id == id; }) };
                return found != overlays_.end() ? &*found : nullptr;
            }

            // 닫힘 계기 하나를 popup 하나에 묻고 낸 동작을 배분한다. popup이 이 계기를 썼으면 참이다 (`popup_dismiss_answer::handled`).
            bool dismiss_popup(overlay_entry& entry, const popup_dismiss_reason reason)
            {
                popup_dismiss_answer answer { ask_popup_dismiss(entry.dismiss, entry.requested, reason, [] { log_error(u8"The popup dismiss factory threw an exception."); }) };
                if (answer.action.has_value())
                    dispatch(std::move(*answer.action));
                return answer.handled;
            }

            // 닫힘 계기 하나를 popup들에 묻는다. 하나라도 그 계기를 썼으면 참이다.
            bool dismiss_popups(const popup_dismiss_reason reason)
            {
                bool dismissed { edit_menu_.has_value() };
                if (edit_menu_.has_value())
                {
                    close_edit_menu();
                    if (reason == popup_dismiss_reason::escape_key)
                        return true;
                }
                if (reason == popup_dismiss_reason::escape_key)
                    for (auto position { overlays_.rbegin() }; position != overlays_.rend(); ++position)
                        if (position->anchor.empty() == false)
                            return dismiss_popup(*position, reason);
                for (overlay_entry& entry : overlays_)
                    if (dismiss_popup(entry, reason))
                        dismissed = true;
                return dismissed;
            }

            void post_enter()
            {
                post_ticketed_input(key_pressed_event { key_code::enter, false, false, false, false, std::chrono::steady_clock::now() });
            }

            void request_keyboard_at(const std::u8string& surface, const float x, const float y)
            {
                if (ime_ == nullptr || ime_->target().has_value() == false || host_->acquire_interaction().focused_surface != surface)
                    return;
                const text_location location { focused_text_location() };
                if (location.element != nullptr && location.tree->hit_test(x, y) == location.element)
                    ime_->request_keyboard();
            }

            // IME가 고친 상태를 받고, 앱의 초점·글이 바뀌었으면 IME에 넘긴다.
            void process_text_input()
            {
                // TERM_WINDOW에서 떼어 낸 IME를 표면 없는 동안 다시 붙이지 않는다.
                if (renderer_ == nullptr)
                {
                    app_->textInputState = 0;
                    return;
                }
                // 표시는 glue가 Java thread에서 세운다. 읽는 쪽은 이 thread 하나다.
                if (app_->textInputState != 0)
                {
                    app_->textInputState = 0;
                    GameActivity_getTextInputState(
                        app_->activity, [](void* const context, const GameTextInputState* const state) { static_cast<application*>(context)->accept_ime_state(*state); }, this);
                }
                ime_->synchronize();
            }

            // IME 입력을 받지 못하는 칸을 로그에 남기고 앱에 알린다.
            void report_text_input_limit(const text_input_target target)
            {
                __android_log_print(ANDROID_LOG_WARN, log_tag, "the text field is over the %zu byte limit of the keyboard connection; keyboard input is not applied", ime_text_limit);
                if (environment_.delegate == nullptr)
                    return;
                const auto make = [&] { return environment_.delegate->make_text_input_limit_message(target); };
                if (app_message message { call_app(u8"The text input limit delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message(std::move(message));
            }

            void accept_ime_state(const GameTextInputState& state)
            {
                // 상한을 넘는 길이는 버퍼에 다 담기지 못한 상태일 수 있다. 그 길이만큼 읽지 않는다.
                if (state.text_length > static_cast<std::int32_t>(ime_text_limit))
                {
                    ime_->reject_oversized();
                    return;
                }
                ime_state value {};
                // Java의 글은 modified UTF-8로 온다.
                value.text = utf8_from_modified_utf8(std::string_view { state.text_UTF8, static_cast<std::size_t>(std::max(0, state.text_length)) });
                value.selection = { state.selection.start, state.selection.end };
                value.composing = { state.composingRegion.start, state.composingRegion.end };
                ime_->accept(value);
            }

            void set_ime_state(const ime_state& state)
            {
                const std::string text { modified_utf8_from_utf8(state.text) };
                GameTextInputState value {};
                value.text_UTF8 = text.c_str();
                value.text_length = static_cast<std::int32_t>(text.size());
                value.selection = { state.selection.start, state.selection.end };
                value.composingRegion = { state.composing.start, state.composing.end };
                GameActivity_setTextInputState(app_->activity, &value);
            }

            // 초점을 가진 텍스트 칸과 그것이 사는 tree, 그 tree의 표면 원점이다 (물리 픽셀).
            struct text_location
            {
                std::shared_ptr<const ui_tree> tree {};
                const ui_element* element { nullptr };
                float origin_x { 0.0f };
                float origin_y { 0.0f };
            };

            [[nodiscard]] text_location focused_text_location() const
            {
                text_location location {};
                if (host_ == nullptr || focused_text_target().has_value() == false)
                    return location;
                const interaction_snapshot interaction { host_->acquire_interaction() };
                if (interaction.focused_surface.empty())
                {
                    location.tree = host_->acquire_ui_tree();
                    location.origin_x = static_cast<float>(insets_.left);
                    location.origin_y = static_cast<float>(insets_.top);
                }
                else if (const overlay_entry* const overlay { find_overlay(interaction.focused_surface) }; overlay != nullptr)
                {
                    location.tree = overlay->tree;
                    location.origin_x = static_cast<float>(overlay->bounds.x);
                    location.origin_y = overlay->content_origin_y();
                }
                if (location.tree != nullptr)
                    location.element = location.tree->find(interaction.focused_input);
                return location;
            }

            void dispatch(input_action action)
            {
                if (auto* const message { std::get_if<app_message>(&action) }; message != nullptr && message->empty() == false)
                    host_->post_app_message(std::move(*message));
                else if (const auto* const command { std::get_if<ui_command>(&action) }; command != nullptr && (*command == ui_command::window_close || *command == ui_command::application_exit))
                    finish();
                else if (command != nullptr && *command == ui_command::window_toggle_fullscreen)
                    warn_fullscreen_command();
                else if (const auto* const command { std::get_if<app_ui_command>(&action) }; command != nullptr)
                    execute_app_command(*command);
                else if (const auto* const copy { std::get_if<clipboard_copy_request>(&action) }; copy != nullptr)
                    execute_clipboard(*copy);
                else if (const auto* const paste { std::get_if<clipboard_paste_request>(&action) }; paste != nullptr)
                    execute_clipboard(*paste);
                else if (auto* const files { std::get_if<clipboard_files_copy_request>(&action) }; files != nullptr)
                    execute_clipboard(std::move(*files));
                else if (const auto* const read { std::get_if<clipboard_files_paste_request>(&action) }; read != nullptr)
                    execute_clipboard(*read);
                else if (const auto* const haptic { std::get_if<haptic_request>(&action) }; haptic != nullptr)
                    host_->perform_haptic(haptic->feedback);
                else if (const auto* const shot { std::get_if<capture_request>(&action) }; shot != nullptr)
                    refuse_capture(*shot);
                else if (const auto* const record { std::get_if<record_request>(&action) }; record != nullptr)
                    refuse_capture(*record);
            }

            // 앱의 편집 policy를 불러 배분한다. policy는 noexcept가 아니고, 여기서 새는 예외는 `android_main`을 지나
            // 프로세스를 죽인다. Win32 host도 같은 훅의 예외를 거두고 진단만 남긴다.
            void dispatch_text_edit(const text_edit_request& request, const std::u8string& failure = u8"The text edit policy threw an exception.")
            {
                try
                {
                    dispatch(environment_.policy->make_text_edit_action(request));
                }
                catch (...)
                {
                    log_error(failure);
                }
            }

            // 클립보드 요청이다. 붙여넣기는 그 칸의 insert 편집으로 앱에 보낸다 (Win32와 같다).
            void execute_clipboard(const clipboard_request& request)
            {
                // 파일 목록 클립보드는 다루지 않는다 (file-clipboard-design.md). 넣기는 아무 일도 없고, 읽기는 "지원 안 함"과
                // 빈 목록으로 답한다 — 앱이 답을 기다리다 멈추지 않게 한다.
                if (std::holds_alternative<clipboard_files_copy_request>(request))
                    return;
                if (const auto* const read { std::get_if<clipboard_files_paste_request>(&request) }; read != nullptr)
                {
                    if (environment_.delegate == nullptr)
                        return;
                    file_clipboard_content content {};
                    content.supported = false;
                    content.tag = read->tag;
                    try
                    {
                        if (app_message message { environment_.delegate->make_file_clipboard_message(content) }; message.empty() == false)
                            host_->post_app_message_holding(std::move(message), {});
                    }
                    catch (...)
                    {
                        log_error(u8"The file clipboard delegate threw an exception.");
                    }
                    return;
                }
                // 글과 그림을 함께 읽는다 (image-clipboard-design.md). 그림이 없어도, JNI가 없어도 답은 간다.
                if (const auto* const read { std::get_if<clipboard_data_paste_request>(&request) }; read != nullptr)
                {
                    if (environment_.delegate == nullptr)
                        return;
                    clipboard_data data { jni_ != nullptr ? read_clipboard_data(*jni_, app_->activity->javaGameActivity, read->max_units) : clipboard_data {} };
                    data.tag = read->tag;
                    try
                    {
                        if (app_message message { environment_.delegate->make_clipboard_data_message(data) }; message.empty() == false)
                            host_->post_app_message_holding(std::move(message), {});
                    }
                    catch (...)
                    {
                        log_error(u8"The clipboard data delegate threw an exception.");
                    }
                    return;
                }
                if (jni_ == nullptr)
                    return;
                const jobject context { app_->activity->javaGameActivity };
                if (const auto* const copy { std::get_if<clipboard_copy_request>(&request) }; copy != nullptr)
                {
                    if (copy_text_to_clipboard(*jni_, context, copy->text) == false)
                    {
                        log_error(u8"Failed to copy the text to the clipboard.");
                        return;
                    }
                    try
                    {
                        if (const auto edit { complete_text_copy(*copy, true) }; edit && environment_.policy != nullptr)
                        {
                            dispatch(environment_.policy->make_text_edit_action(*edit));
                            note_posted_edit();
                        }
                    }
                    catch (...)
                    {
                        log_error(u8"The cut policy threw an exception.");
                    }
                    return;
                }
                // 그림은 넣지 못한다 (결정 7, Java 0줄). 글과 HTML 칸만 넣고 그림은 버린다 — `clipboard_image_copy`가 거짓이라 앱이 그림
                // 복사를 감출 수 있다. HTML이 비면 글만 넣는다 (rich-edit-exchange-design.md).
                if (const auto* const data { std::get_if<clipboard_data_copy_request>(&request) }; data != nullptr)
                {
                    if (data->text.empty() == false && copy_rich_text_to_clipboard(*jni_, context, data->text, data->html) == false)
                        log_error(u8"Failed to copy the text to the clipboard.");
                    return;
                }
                const auto* const paste { std::get_if<clipboard_paste_request>(&request) };
                if (paste == nullptr || environment_.policy == nullptr)
                    return;
                std::size_t max_units { default_max_paste_units };
                try
                {
                    max_units = paste->max_units.has_value() ? *paste->max_units : environment_.policy->paste_limit_of(paste->target);
                }
                catch (...)
                {
                    log_error(u8"The text edit policy threw an exception.");
                    return;
                }
                // 한 줄 칸에는 첫 줄만 넣고, 상한도 그 줄의 길이로 본다.
                std::size_t rejected_units { 0 };
                std::optional<std::u8string> text { read_text_from_clipboard(*jni_, context, paste->multiline, max_units, &rejected_units) };
                if (rejected_units != 0)
                {
                    reject_paste({ paste->target, paste->multiline, rejected_units, max_units });
                    return;
                }
                if (text.has_value() == false || text->empty())
                    return;
                text_edit_request edit {};
                edit.target = paste->target;
                edit.command = text::text_edit_command::insert;
                edit.text = std::move(*text);
                // 앱의 policy가 던질 수 있다. 붙여넣기 하나가 실패했다고 프로세스를 끝내지 않는다.
                try
                {
                    dispatch(environment_.policy->make_text_edit_action(edit));
                    note_posted_edit();
                }
                catch (...)
                {
                    log_error(u8"The text edit policy threw an exception.");
                }
            }

            // 상한을 넘은 글은 일부만 넣지 않는다. 넣지 않은 까닭은 앱이 알린다.
            void reject_paste(const clipboard_paste_rejection& rejection)
            {
                if (environment_.delegate == nullptr)
                    return;
                try
                {
                    if (app_message message { environment_.delegate->make_paste_rejected_message(rejection) }; message.empty() == false)
                        host_->post_app_message_holding(std::move(message), {});
                }
                catch (...)
                {
                    log_error(u8"The clipboard paste delegate threw an exception.");
                }
            }

            void render()
            {
                frame_state state {};
                state.width = content_width();
                state.height = content_height();
                state.origin_x = insets_.left;
                state.origin_y = insets_.top;
                state.dpi_scale = scale_;
                state.reduce_motion = system_.reduce_motion;

                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                const interaction_snapshot interaction { host_->acquire_interaction() };
                state.interaction = interaction_for_surface(interaction, std::u8string {});
                // popup은 주 표면 위의 layer다. 표면마다 자기 상호작용만 남겨 그린다.
                update_overlays();
                const std::shared_ptr<const ui_tree> tree { host_->acquire_ui_tree() };
                state.tree = tree.get();
                // 키보드가 올라온 뒤 줄어든 크기로 지은 frame까지 기다려 내부 스크롤과 popup을 함께 들인다.
                const bool ime_reveal { reveal_pending_ && tree != nullptr && tree->root() != nullptr
                    && std::abs(tree->root()->bounds().height - static_cast<float>(content_height())) < 1.0f
                };
                if (ime_reveal)
                {
                    reveal_pending_ = false;
                    follow_ime_focus_ = true;
                    host_->post_raw_input(focus_reveal_event { interaction.focused_surface });
                }
                reveal_overlay_focus(interaction, ime_reveal);
                std::vector<overlay_layer> layers {};
                layers.reserve(overlays_.size());
                for (const overlay_entry& entry : overlays_)
                    layers.push_back(overlay_layer { entry.tree.get(), entry.bounds, entry.border, interaction_for_surface(interaction, entry.id), entry.scroll_y });
                update_edit_menu();
                if (edit_menu_.has_value())
                {
                    interaction_snapshot menu_interaction {};
                    menu_interaction.pressed = edit_menu_->pressed;
                    layers.push_back(overlay_layer { edit_menu_->tree.get(), edit_menu_->bounds, true, std::move(menu_interaction) });
                }
                state.overlays = layers;
                const appearance_settings appearance { frame != nullptr ? frame->appearance : appearance_settings {} };
                // 고대비는 시스템 대비 설정이 높음일 때다. Android는 시스템 고대비 색을 주지 않아 밝은
                // 모드에 맞춘 기본 색을 쓴다.
                state.theme = resolve_color_theme(appearance.theme, system_.high_contrast, system_.prefers_light);
                state.high_contrast = system_.contrast_colors;
                update_system_bars(state.theme);
                state.accent_id = appearance.accent_id;
                state.style = frame != nullptr ? frame->style.get() : nullptr;
                state.inspector = frame != nullptr ? &frame->inspector : nullptr;
                // 한 줄 도우미는 문맥 인자가 없어 스타일의 줄바꿈 처리를 프로세스 값으로 건다 (실린 것이 없으면 내장값).
                set_single_line_break(frame_style(state).text.line_break);

                const font_settings fonts { frame != nullptr ? frame->fonts : font_settings {} };
                set_configured_fonts(fonts.ui_family, fonts.code_family);
                const sk_sp<SkTypeface> code { configured_code_typeface() };
                state.code_typeface = code.get();
                state.fonts = &font_resolver_;

                std::u8string error {};
                if (renderer_->render(state, error) == false)
                {
                    // 시스템이 표면을 거두는 중이면 창 크기를 읽지 못한다. 그리지 못한 것이 아니라 그릴 표면이 사라진 것이고, 곧
                    // `APP_CMD_TERM_WINDOW`가 온다. 새 창이 서면 다시 그린다 (Vulkan 렌더러가 잃은 표면을 넘기는 것과 같다).
                    if (app_->window == nullptr || ANativeWindow_getWidth(app_->window) < 0)
                        log_error(error);
                    else
                        queue_render_failure(std::move(error));
                }
                else if (error.empty() == false)
                {
                    // CPU로 물러서며 그린 frame이다. 물러선 이유가 여기 남는다.
                    log_error(error);
                }
                settle_gpu_state();
                dirty_ = false;

                // 시간이 흘러야 바뀌는 그림(애니메이션·tooltip 지연)의 다음 시각이다.
                const auto now { std::chrono::steady_clock::now() };
                const update_context update { .now = now, .reduce_motion = system_.reduce_motion };
                update_deadline_ = tree != nullptr ? tree->next_update(update, state.interaction) : std::nullopt;
                for (const overlay_layer& layer : layers)
                    if (layer.tree != nullptr)
                        if (const auto next { layer.tree->next_update(update, layer.interaction) }; next.has_value())
                            if (update_deadline_.has_value() == false || *next < *update_deadline_)
                                update_deadline_ = next;
                if (update_deadline_.has_value() && *update_deadline_ <= now)
                    update_deadline_ = now + continuous_repaint_interval;
            }

            android_app* app_;
            application_config config_;
            application_environment environment_;
            int wake_fd_ { -1 };
            // input thread가 마지막으로 처리한 입력의 표다 (`wake::key_report`). input thread가 쓰고 이 thread가 읽는다.
            std::atomic<std::uint64_t> reported_input_ { 0 };
            // 마지막으로 단 입력의 표다.
            std::uint64_t last_input_ticket_ { 0 };
            // 이 Activity의 IME 알림에 glue가 단 처리기다. 우리 것으로 바꾸기 전 값이라 끝날 때 되돌린다.
            void (*glue_text_input_)(GameActivity*, const GameTextInputState*) { nullptr };
            std::unique_ptr<app_host> host_ {};
            std::unique_ptr<renderer_host> renderer_ {};
            input_translator input_ {};
            std::vector<overlay_entry> overlays_ {};
            struct edit_menu_state
            {
                ui_element_id target {};
                std::u8string surface {};
                std::shared_ptr<const ui_tree> tree {};
                pixel_rect bounds {};
                ui_element_id pressed {};
                std::optional<std::pair<pointer_device, std::uint32_t>> capture {};
            };
            std::optional<edit_menu_state> edit_menu_ {};
            // layer를 세운 frame이다. 바뀌면 다시 세운다.
            std::shared_ptr<const ui_frame> overlay_frame_ {};
            // 그 frame을 짓기 전에 앱이 처리한 메시지의 표다.
            std::uint64_t overlay_frame_ticket_ { 0 };
            file_dialog_gate file_dialog_gate_ {};
            // 대상이 설 때까지 들고 있는 초점 요청이다 (`process_focus_request`).
            focus_request_tracker focus_tracker_ {};
            overlay_input_router router_ {};
            bool warned_windows_ { false };
            bool warned_docked_ { false };
            bool warned_window_state_ { false };
            bool warned_fullscreen_command_ { false };
            // 실패를 알린 웹뷰다 (`report_webviews`).
            std::vector<webview_placement> unhosted_webviews_ {};
            std::u8string ime_surface_ {};
            ui_element_id ime_input_ {};
            std::unique_ptr<ime_session> ime_ {};
            // 키보드가 올라와 줄어든 frame이 오면 초점 칸을 드러내 달라고 보낸다.
            bool reveal_pending_ { false };
            // 키보드가 보이는 동안 내부 스크롤이 뒤늦게 옮긴 초점 칸도 따라간다.
            bool follow_ime_focus_ { false };
            // 이 thread의 JNI 환경이다. 우리가 붙였으면 끝날 때 뗀다.
            JNIEnv* jni_ { nullptr };
            bool jni_attached_ { false };
            // Activity 하나의 Vulkan 장치다. 창이 사라져도 남고, CPU로 물러서면 놓는다.
            std::unique_ptr<vulkan_device> vulkan_ {};
            // CPU로 물러선 뒤다. 다시 생긴 창도 CPU로 그린다.
            bool gpu_abandoned_ { false };
            registry_font_resolver font_resolver_ {};
            int window_width_ { 0 };
            int window_height_ { 0 };
            // 마지막으로 사라진 창의 크기다. 다시 생긴 창이 크기 변경인지 견주는 데 쓴다 (`refresh_metrics`).
            int lost_window_width_ { 0 };
            int lost_window_height_ { 0 };
            edge_insets insets_ {};
            float scale_ { 1.0f };
            system_input_settings system_input_ {};
            std::vector<float> system_font_sizes_ {};
            system_appearance system_ {};
            system_appearance_observer appearance_observer_ {};
            // 마지막으로 맞춘 막대 아이콘이다 (밝은 바탕이면 참).
            std::optional<bool> system_bars_light_ {};
            // 마지막으로 플랫폼에 옮긴 기기 요청이다.
            device_request applied_device_ {};
            // Activity가 처음 가졌던 방향 요청이다. 메인 thread의 일만 읽고 쓴다.
            std::shared_ptr<std::optional<int>> original_orientation_ { std::make_shared<std::optional<int>>() };
            bool dirty_ { false };
            bool finishing_ { false };
            // `run`의 답이다. 끝내는 실패를 앱에 냈으면 1이다.
            int exit_code_ { 0 };
            // 앱에 알릴 실행 중 실패다.
            runtime_failure_queue failures_ { &log_error };
            // 그리지 못해 앱을 끝내는 중이다. 렌더러는 남기되 더 부르지 않는다.
            bool render_failed_ { false };
            // Activity가 보이는 중이다 (`APP_CMD_START`부터 `APP_CMD_STOP`까지).
            bool visible_ { false };
            // 권한의 상태와 묻기 줄이다. 앱 host의 조회·묻기(아무 thread)와 이 thread(갱신)가 함께 든다.
            struct permission_book
            {
                std::atomic<permission_state> local_network { permission_state::not_required };
                std::atomic<permission_state> notifications { permission_state::not_required };
                permission_queue asks {};

                [[nodiscard]] std::atomic<permission_state>& state(const app_permission permission) noexcept
                {
                    switch (permission)
                    {
                    case app_permission::local_network:
                        return local_network;
                    case app_permission::notifications:
                        return notifications;
                    }
                    return local_network;
                }

                // 물어야 하는 권한의 Android 이름이다. 필요 없거나 이미 받았으면 nullptr다.
                [[nodiscard]] const char* name_to_ask(const app_permission permission, const int target_sdk) noexcept
                {
                    if (state(permission).load() == permission_state::granted)
                        return nullptr;
                    return android_permission_name(permission, android_get_device_api_level(), target_sdk);
                }

                // 메인 thread에 묻기를 넘긴다. 묻지 않아도 되거나 넘기지 못하면 거짓이다.
                [[nodiscard]] bool ask(const app_permission permission, const int target_sdk)
                {
                    const char* const name { name_to_ask(permission, target_sdk) };
                    return name != nullptr && post_to_main_thread([name](JNIEnv& env, const jobject activity) { request_permission(env, activity, name); });
                }
            };
            std::shared_ptr<permission_book> permissions_ { std::make_shared<permission_book>() };
            // 앱에 내지 못한 OS 알림 사건이다. 지금은 콜드 스타트의 눌림 하나뿐이다 (os-notification-design.md 결정 8).
            notification_queue notifications_ {};
            // 이 Activity를 세운 intent의 알림 id를 읽었다.
            bool launch_notification_read_ { false };
            int target_sdk_ { 0 };
            std::optional<std::chrono::steady_clock::time_point> update_deadline_ {};
            // 마지막으로 앱에 알린 크기와 배율이다.
            float reported_width_ { -1.0f };
            float reported_height_ { -1.0f };
            float reported_scale_ { -1.0f };
            luil::edge_insets reported_outside_ {};
            bool reported_reduce_motion_ { false };
        };
    }

    void apply_debug_properties(application_config& config)
    {
        const std::string renderer { read_property("debug.luil.renderer") };
        if (const auto mode { parse_renderer_mode(std::u8string_view { reinterpret_cast<const char8_t*>(renderer.data()), renderer.size() }) }; mode.has_value())
            config.renderer = *mode;
        if (const std::string failure { read_property("debug.luil.simulate_gpu_failure") }; failure.empty() == false)
            config.simulate_gpu_failure = failure == "1" || failure == "true";
        const std::string loss { read_property("debug.luil.simulate_gpu_loss_after_frames") };
        if (int frames { 0 }; std::from_chars(loss.data(), loss.data() + loss.size(), frames).ec == std::errc {} && frames >= 0)
            config.simulate_gpu_loss_after_frames = frames;
    }

    int run_application(android_app* const app, const application_config& config, const application_environment& environment)
    {
        // Skia의 첫 사용보다 앞이어야 한다 (skia_setup.h). 이 줄보다 앞에 아무것도 두지 않는다.
        prepare_skia();
        if (app == nullptr)
            return 1;
        // 프로세스에 Activity는 하나다. 둘째는 프로세스 값을 건드리기 전에 끝낸다.
        if (consume_duplicate_activity(app->activity))
        {
            log_error(u8"A second Activity was started while one is running. Finishing it; declare android:launchMode=\"singleTask\" on the activity.");
            finish_before_start(*app);
            return 1;
        }
        // JNI를 쓰는 층(HTTP client)이 Activity 없이 JavaVM을 얻는 자리다. 앱이 `on_started`에서
        // client를 세울 수 있도록 무엇보다 먼저 적는다.
        set_java_vm(app->activity->vm);
        // 비밀 저장소가 암호문을 두는 앱 내부 폴더다 (secret-store-design.md).
        set_files_directory(app->activity->internalDataPath);
        application instance { app, config, environment };
        return instance.run();
    }
}
