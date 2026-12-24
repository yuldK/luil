// luil mobile demo의 iOS 진입점이다. 페이지와 delegate의 몸은 Android 진입점(android_main.cpp)과 같다.
//
// main thread가 luil의 UI thread다. run_application은 UIApplicationMain을 불러 돌아오지 않는다. 그래서 driver·policy·
// delegate는 프로세스가 끝날 때까지 사는 정적 객체다.

#include "mobile_demo/app.h"
#include "mobile_demo/basics_page.h"
#include "mobile_demo/device_page.h"
#include "mobile_demo/files_page.h"

#include "luil/app/notification.h"
#include "luil/app/platform_services.h"
#include "luil/ios/ios_app.h"

#include <stdio.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace mobile_demo {
    save_outcome publish_sample(const std::u8string& path, const std::u8string_view text, const bool replace)
    {
        const std::filesystem::path destination { path };
        std::error_code error {};
        const auto status { std::filesystem::symlink_status(destination, error) };
        if (std::filesystem::is_regular_file(status))
        {
            if (replace == false)
                return save_outcome::exists;
        }
        else if (status.type() != std::filesystem::file_type::not_found)
            return save_outcome::failed;

        const std::span bytes { reinterpret_cast<const std::uint8_t*>(text.data()), text.size() };
        if (replace)
            return luil::replace_file_atomically(path, bytes).ok() ? save_outcome::saved : save_outcome::failed;

        // 처음 살필 때 없었어도 선택 도중 다른 앱이 파일을 만들 수 있다.
        // 옆에 다 쓴 뒤에만 이름을 걸고, 그 사이 생긴 파일은 교체를 다시 묻는다.
        auto temporary { (destination.parent_path() / ".luil-save-XXXXXX").string() };
        const int file { ::mkstemp(temporary.data()) };
        if (file < 0)
            return save_outcome::failed;
        struct cleanup
        {
            const std::string& path;
            bool active { true };
            ~cleanup()
            {
                if (active)
                    ::unlink(path.c_str());
            }
        };
        cleanup discard { temporary };
        if (::close(file) != 0 || luil::replace_file_atomically(std::filesystem::path { temporary }.u8string(), bytes).ok() == false)
            return save_outcome::failed;
        if (::renamex_np(temporary.c_str(), destination.c_str(), RENAME_EXCL) != 0)
            return errno == EEXIST ? save_outcome::exists : save_outcome::failed;
        discard.active = false;
        return save_outcome::saved;
    }
}

namespace {
    // 화면 크기·배율·폭 등급과 로컬 네트워크 권한을 앱에 알리고, SMB client와 파일 감시자를 세운다. 그 밖의 훅은 기본값이다.
    class mobile_delegate final : public luil::app_delegate
    {
    public:
        // 파일 감시 페이지와 테마 페이지의 파일 감시 묶음이 볼 앱 전용 폴더다 (앱 컨테이너의 `Library/Application Support`).
        explicit mobile_delegate(std::filesystem::path files_directory)
            : files_directory_ { std::move(files_directory) }
        {
        }
        // 시작할 때 권한의 지금 상태를 알리고, SMB가 있는 구성이면 client를 세워 logic에 넘긴다. 답은 client의 배달
        // thread에서 앱 메시지가 된다. client는 logic이 `stop_workers`에서 멈추고, delegate가 host보다 오래 살며 쥔다.
        void on_started(luil::app_host& host) override
        {
            host.post_app_message(luil::app_message { mobile_demo::local_network_intent { host.permission(luil::app_permission::local_network) } });
            host.post_app_message(luil::app_message { mobile_demo::notification_permission_intent { host.permission(luil::app_permission::notifications) } });
            luil::net::smb_client_config config {};
            config.deliver = [&host](luil::net::smb_response response) { host.post_app_message_holding(luil::app_message { mobile_demo::smb_result_intent { std::move(response) } }, {}); };
            std::u8string error {};
            smb_ = luil::net::smb_client::create(std::move(config), error);
            if (smb_ != nullptr)
                host.post_app_message(luil::app_message { mobile_demo::smb_client_intent { smb_.get() } });
            // 파일 감시자는 logic이 `stop_workers`에서 멈춘다.
            if (files_directory_.empty() == false)
            {
                watcher_ = mobile_demo::start_files_watch(host, files_directory_ / "watch-demo");
            }
            // 서식 칸의 복사·붙여넣기 요청은 logic thread가 이 host에 넣는다.
            host.post_app_message(luil::app_message { mobile_demo::clipboard_host_intent { &host } });
            // 시스템 언어를 바꾸면 iOS가 앱을 다시 띄운다. 지역 설정만 바꾼 것은 앞으로 올 때 다시 읽는다.
            host.post_app_message(read_locale());
        }

        // 기기 페이지의 "묻기"와 "알림 보내기", 기본 페이지의 클립보드 그림 붙여넣기다. 묻지 않았으면(필요 없음·이미 받음) 지금
        // 상태를 그대로 알린다.
        void execute_app_ui_command(luil::app_host& host, const luil::app_ui_command& command) override
        {
            // 답은 `make_clipboard_data_message`로 온다.
            if (command.command == mobile_demo::command_paste_clipboard_image)
            {
                host.post_clipboard_request(luil::clipboard_data_paste_request {});
                return;
            }
            if (command.command == mobile_demo::command_request_local_network)
            {
                if (host.request_permission(luil::app_permission::local_network) == false)
                    host.post_app_message(luil::app_message { mobile_demo::local_network_intent { host.permission(luil::app_permission::local_network) } });
                return;
            }
            if (command.command == mobile_demo::command_request_notifications)
            {
                if (host.request_permission(luil::app_permission::notifications) == false)
                    host.post_app_message(luil::app_message { mobile_demo::notification_permission_intent { host.permission(luil::app_permission::notifications) } });
                return;
            }
            if (command.command == mobile_demo::command_send_notification)
            {
                luil::notification value {};
                value.id = std::u8string { mobile_demo::device_notification_id };
                value.title = u8"luil 모바일 데모";
                value.body = u8"알림 창에 올린 알림입니다. 앱을 끈 뒤 누르면 이 id로 앱이 뜹니다.";
                host.post_app_message(luil::app_message { mobile_demo::notification_send_intent { luil::show_notification(value) } });
            }
        }

        // 앱이 뒤로 가면 SMB의 쉬는 연결을 닫는다. 돌아와서 망이 바뀌었어도 끊긴 연결을 다시 쓰지 않는다.
        //  - 앞으로 오면 지역 값을 다시 읽는다. 지역 설정에서 첫 요일을 바꾸고 돌아온 자리다.
        [[nodiscard]] luil::app_message make_lifecycle_message(const luil::app_lifecycle lifecycle) override
        {
            if (lifecycle == luil::app_lifecycle::foreground)
                return read_locale();
            if (lifecycle != luil::app_lifecycle::background)
                return {};
            return luil::app_message { mobile_demo::smb_close_idle_intent {} };
        }

        [[nodiscard]] luil::app_message make_permission_message(const luil::app_permission permission, const luil::permission_state state) override
        {
            if (permission == luil::app_permission::notifications)
                return luil::app_message { mobile_demo::notification_permission_intent { state, true } };
            if (permission != luil::app_permission::local_network)
                return {};
            return luil::app_message { mobile_demo::local_network_intent { state, true } };
        }

        // 앱을 띄우거나 앞으로 세운 눌림만 페이지에 알린다. 닫음은 페이지가 보이지 않는다.
        [[nodiscard]] luil::app_message make_notification_message(const luil::notification_event& event) override
        {
            if (event.kind != luil::notification_event_kind::activated)
                return {};
            return luil::app_message { mobile_demo::notification_launch_intent { event.id } };
        }

        [[nodiscard]] luil::app_message make_metrics_message(const luil::window_metrics& metrics) override
        {
            return mobile_demo::make_metrics_message(metrics);
        }

        [[nodiscard]] luil::app_message make_file_dialog_message(const luil::file_dialog_result& result) override
        {
            return luil::app_message { result };
        }

        // 클립보드의 글과 그림이다. 기본 페이지가 받아 logic thread에서 푼다. 서식 칸이 청한 답은 표식으로 가른다.
        [[nodiscard]] luil::app_message make_clipboard_data_message(const luil::clipboard_data& data) override
        {
            if (data.tag == demo::rich_text_clipboard_tag)
                return luil::app_message { demo::rich_text_clipboard_intent { data } };
            return luil::app_message { mobile_demo::clipboard_image_intent { data } };
        }

    private:
        // 지역 질의는 부를 때마다 OS에 묻는다. 페이지 대신 delegate가 읽어 메시지로 넣는다.
        [[nodiscard]] static luil::app_message read_locale()
        {
            return luil::app_message { mobile_demo::device_locale_intent { luil::user_first_weekday(), luil::user_ui_languages() } };
        }

        std::unique_ptr<luil::net::smb_client> smb_ {};
        std::filesystem::path files_directory_ {};
        std::unique_ptr<luil::file_watcher> watcher_ {};
    };

    // 앱 전용 저장소다. iOS는 앱마다 컨테이너를 주고 `HOME`이 그 뿌리다. 백업되지만 사용자에게 보이지 않는 자리에 둔다.
    [[nodiscard]] std::filesystem::path files_directory()
    {
        const char* const home { std::getenv("HOME") };
        if (home == nullptr || *home == '\0')
            return {};
        std::filesystem::path folder { std::filesystem::path { home } / "Library" / "Application Support" };
        std::error_code ignored {};
        std::filesystem::create_directories(folder, ignored);
        return folder;
    }
}

int main(const int argc, char** const argv)
{
    static mobile_demo::mobile_driver driver {};
    static mobile_demo::mobile_policy policy {};
    static mobile_delegate delegate { files_directory() };

    luil::ios::application_environment environment {};
    environment.driver = &driver;
    environment.policy = &policy;
    environment.delegate = &delegate;
    // 렌더러는 Metal이 먼저다. 실행 인자로 바꿔 띄울 수 있다 (apply_debug_arguments).
    luil::ios::application_config config {};
    luil::ios::apply_debug_arguments(config, argc, argv);
    return luil::ios::run_application(argc, argv, config, environment);
}
