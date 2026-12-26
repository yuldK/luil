#include "luil/app/platform_services.h"
#include "host/document_saves.h"

#include "macos/file_name_match.h"
#include "macos/macos_text.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif

#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <copyfile.h>
#include <fcntl.h>
#include <pthread.h>
#if TARGET_OS_IPHONE == 0
#include <spawn.h>
#endif
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#if TARGET_OS_IPHONE == 0
extern char** environ;
#endif

// 플랫폼 도구의 macOS·iOS 쪽이다 (platform-services-design.md).
//  - iOS는 같은 파일을 쓰고 다른 것만 가른다: 파일 관리자에서 보이기와 프로그램 띄우기는 없다(샌드박스가 다른 프로세스를
//    띄우지 못하게 한다). 주소 열기는 UIApplication이다.
//  - 파일 바꾸기·잠금은 POSIX 호출이다. 바꾸기는 대상의 권한·속성과 심볼릭 링크를 지킨다. 우선순위는
//    QoS(`pthread_set_qos_class_self_np`)다.
//  - 주소 열기와 Finder에서 보이기는 NSWorkspace, 언어와 주의 첫날은 NSLocale·NSCalendar다.
//  - 단일 인스턴스와 인자 넘기기는 single_instance_macos.mm이다.
namespace luil {
    namespace {
#if TARGET_OS_IPHONE == 0
        // 기다리지 않고 띄운 자식이 끝나면 종료 상태를 거둔다. 동기 실행이나 앱이 직접 띄운 자식의 것은 가져가지 않는다.
        //  - 자식마다 프로세스 종료 알림(dispatch source)을 건다. 끝났을 때만 깨어나므로 오래 사는 프로그램을 띄워도
        //    그동안 도는 것이 없다. 앱보다 오래 사는 프로그램을 기다리느라 종료를 붙들지도 않는다.
        //  - 알림은 source의 queue에서 걸린다. 같은 직렬 queue의 그 뒤에 확인을 한 번 넣어, 걸리기 전에 이미 끝난 자식도 거둔다.
        class child_reaper
        {
        public:
            child_reaper()
                : queue_ { dispatch_queue_create("luil.child-reaper", DISPATCH_QUEUE_SERIAL) }
            {
            }

            void track(const pid_t child) const
            {
                dispatch_source_t const source { dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, static_cast<uintptr_t>(child), DISPATCH_PROC_EXIT, queue_) };
                // 알림을 걸지 못하면 거둘 길이 없다. 그 자식의 종료 상태는 앱이 끝날 때까지 남는다.
                if (source == nil)
                    return;
                const dispatch_block_t reap = ^{
                    const pid_t result { ::waitpid(child, nullptr, WNOHANG) };
                    // 다른 곳이 먼저 거뒀으면 ECHILD다. 아직 살아 있으면 종료 알림을 기다린다.
                    //  - source를 거두면 dispatch가 이 block을 놓아 source와 block이 서로 붙들던 고리가 풀린다.
                    if (result == child || (result < 0 && errno == ECHILD))
                        dispatch_source_cancel(source);
                };
                dispatch_source_set_event_handler(source, reap);
                dispatch_resume(source);
                dispatch_async(queue_, reap);
            }

        private:
            dispatch_queue_t queue_;
        };

        child_reaper& launched_children()
        {
            static child_reaper reaper {};
            return reaper;
        }
#endif

        [[nodiscard]] platform_result success() noexcept
        {
            return { platform_status::ok, {}, std::nullopt };
        }

        [[nodiscard]] platform_result unsupported(const std::u8string_view why)
        {
            return { platform_status::unsupported, std::u8string { why }, std::nullopt };
        }

        [[nodiscard]] platform_result errno_failure(const std::u8string_view what)
        {
            return { platform_status::failed, macos::errno_error(what), std::nullopt };
        }

        [[nodiscard]] bool write_all(const int file, std::span<const std::uint8_t> bytes)
        {
            while (bytes.empty() == false)
            {
                const ssize_t written { ::write(file, bytes.data(), bytes.size()) };
                if (written < 0 && errno == EINTR)
                    continue;
                if (written <= 0)
                    return false;
                bytes = bytes.subspan(static_cast<std::size_t>(written));
            }
            return true;
        }

        // 심볼릭 링크를 따라 실제로 바꿀 경로를 찾는다. 링크 자리에 새 파일을 놓으면 링크가 보통 파일이 되고 원래 대상은
        // 옛 내용에 남는다.
        //  - 끊긴 링크는 링크가 가리키는 자리에 만든다 (링크를 열어 쓰는 것과 같다). 고리는 실패다.
        [[nodiscard]] std::optional<std::string> follow_links(std::string path)
        {
            for (int hop { 0 }; hop < 32; ++hop)
            {
                struct stat information {};
                if (::lstat(path.c_str(), &information) != 0 || S_ISLNK(information.st_mode) == false)
                    return path;
                char link[PATH_MAX] {};
                const ssize_t length { ::readlink(path.c_str(), link, sizeof(link)) };
                if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(link))
                    return std::nullopt;
                const std::string destination { link, static_cast<std::size_t>(length) };
                // 상대 링크는 링크가 든 폴더가 기준이다. `..`는 커널이 풀게 글자 그대로 잇는다.
                const std::size_t slash { path.rfind('/') };
                if (destination.front() == '/' || slash == std::string::npos)
                    path = destination;
                else
                    path = path.substr(0, slash + 1) + destination;
            }
            errno = ELOOP;
            return std::nullopt;
        }

        // 대상과 같은 폴더에 호출마다 새 이름으로 연다. `mkstemp`는 늘 0600이라 새 문서가 umask를 따르지 못한다.
        [[nodiscard]] int create_temporary(const std::string& target, const mode_t mode, std::string& temporary)
        {
            for (int attempt { 0 }; attempt < 16; ++attempt)
            {
                temporary = target + ".tmp." + std::to_string(::arc4random_uniform(1'000'000));
                const int file { ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode) };
                if (file >= 0 || errno != EEXIST)
                    return file;
            }
            return -1;
        }

        // 이름 바꾸기로 놓는 파일은 임시 파일의 권한과 속성을 갖는다. 바꾸기 전에 대상의 것을 옮겨, 저장할 때마다 다른
        // 사용자·도구의 접근이 끊기거나 실행 비트·확장 속성이 사라지지 않게 한다. 옮기지 못해도 저장은 한다.
        void carry_over_metadata(const std::string& target, const struct stat& existing, const int file) noexcept
        {
            // 확장 속성과 ACL이다. 권한을 좁히기 전에 옮긴다. `COPYFILE_STAT`는 옛 파일의 시각까지 옮겨 새 내용이 고치지 않은
            // 것처럼 보이므로 쓰지 않는다.
            if (const int source { ::open(target.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC) }; source >= 0)
            {
                static_cast<void>(::fcopyfile(source, file, nullptr, COPYFILE_ACL | COPYFILE_XATTR));
                ::close(source);
            }
            mode_t mode { static_cast<mode_t>(existing.st_mode & 0777) };
            // 남의 소유는 바꿀 권한이 없으면 지금 사용자가 갖는다. 그룹을 옮기지 못하면 그룹 권한을 다른 사용자의 것까지로
            // 좁힌다 — 옛 그룹에 준 권한이 다른 그룹에 열리지 않는다.
            if (::fchown(file, existing.st_uid, existing.st_gid) != 0 && ::fchown(file, static_cast<uid_t>(-1), existing.st_gid) != 0)
            {
                struct stat made {};
                if (::fstat(file, &made) != 0 || made.st_gid != existing.st_gid)
                    mode = static_cast<mode_t>((mode & ~070) | ((mode & 007) << 3));
            }
            static_cast<void>(::fchmod(file, mode));
            if ((existing.st_flags & UF_HIDDEN) != 0)
                static_cast<void>(::fchflags(file, UF_HIDDEN));
        }

        // 놓지 못한 임시 파일을 지운다.
        //  - 대상에서 옮긴 ACL이 삭제를 막으면 이름 바꾸기와 함께 `unlink`도 거절된다. ACL을 걷고 다시 지운다 (`chmod -N`과
        //    같은 길). 그러지 않으면 저장할 때마다 임시 파일이 하나씩 남는다.
        //  - iOS SDK에는 `chmodx_np`가 없어 같은 일을 Core Foundation의 파일 보안 속성으로 한다. ACL만 담아 보내므로 권한은 그대로다.
        //  - 걷지 못하면(ACL이 속성·보안 쓰기까지 막는다) 임시 파일이 남는다.
        void discard_temporary(const std::string& temporary) noexcept
        {
            if (::unlink(temporary.c_str()) == 0)
                return;
#if TARGET_OS_IPHONE == 0
            const filesec_t security { ::filesec_init() };
            if (security == nullptr)
                return;
            const bool cleared { ::filesec_set_property(security, FILESEC_ACL, _FILESEC_REMOVE_ACL) == 0 && ::chmodx_np(temporary.c_str(), security) == 0 };
            ::filesec_free(security);
#else
            const CFURLRef url { CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(temporary.data()), static_cast<CFIndex>(temporary.size()), false) };
            const CFFileSecurityRef security { CFFileSecurityCreate(kCFAllocatorDefault) };
            const bool ready { url != nullptr && security != nullptr && CFFileSecuritySetAccessControlList(security, kCFFileSecurityRemoveACL) != 0 };
            const bool cleared { ready && CFURLSetResourcePropertyForKey(url, kCFURLFileSecurityKey, security, nullptr) != 0 };
            if (security != nullptr)
                CFRelease(security);
            if (url != nullptr)
                CFRelease(url);
#endif
            if (cleared)
                static_cast<void>(::unlink(temporary.c_str()));
        }

        // APFS가 이름을 견주는 꼴이다. 조합형과 분해형은 늘 같고, 대소문자는 볼륨이 가리지 않을 때만 접는다.
        //  - `ß`와 `ss`처럼 길이가 달라지는 글자도 APFS가 같은 이름으로 여는 대로 접는다. 언어를 주지 않아 설정에 달리지 않는다.
        //  - UTF-8이 아니면 빈 값이다.
        [[nodiscard]] std::optional<std::string> folded_apfs_name(const std::string& name, const bool ignores_case)
        {
            // CFString은 글 맨 앞의 BOM을 떼지만 디스크의 이름에서는 글자다. 이름에 들 수 없는 `/`를 앞에 둔다.
            const std::string text { "/" + name };
            const CFStringRef whole { CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(text.data()), static_cast<CFIndex>(text.size()), kCFStringEncodingUTF8, false) };
            if (whole == nullptr)
                return std::nullopt;
            const CFMutableStringRef folded { CFStringCreateMutableCopy(kCFAllocatorDefault, 0, whole) };
            CFRelease(whole);
            if (folded == nullptr)
                return std::nullopt;
            CFStringNormalize(folded, kCFStringNormalizationFormD);
            if (ignores_case)
            {
                CFStringFold(folded, kCFCompareCaseInsensitive, nullptr);
                CFStringNormalize(folded, kCFStringNormalizationFormD);
            }
            std::string result(static_cast<std::size_t>(CFStringGetMaximumSizeForEncoding(CFStringGetLength(folded), kCFStringEncodingUTF8)) + 1, '\0');
            const bool read { CFStringGetCString(folded, result.data(), static_cast<CFIndex>(result.size()), kCFStringEncodingUTF8) != 0 };
            CFRelease(folded);
            if (read == false)
                return std::nullopt;
            result.resize(result.find('\0'));
            return result.substr(1);
        }

        // 그 폴더의 볼륨이 APFS인가다. 묻지 못하면 비어 있다.
        //  - 파일 복제를 지원하는지로 가린다. 형식의 이름을 주는 `statfs`는 iOS에서 까닭을 신고해야 하는 API라 쓰지 않는다.
        [[nodiscard]] std::optional<bool> folder_on_apfs(const std::string& folder)
        {
            const CFURLRef url { CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(folder.data()), static_cast<CFIndex>(folder.size()), true) };
            if (url == nullptr)
                return std::nullopt;
            CFBooleanRef clones { nullptr };
            const bool read { CFURLCopyResourcePropertyForKey(url, kCFURLVolumeSupportsFileCloningKey, &clones, nullptr) != 0 };
            CFRelease(url);
            if (read == false || clones == nullptr)
                return std::nullopt;
            const bool answer { CFBooleanGetValue(clones) != 0 };
            CFRelease(clones);
            return answer;
        }

        // 같은 문서를 가리는 열쇠에서 파일 이름을 볼륨의 규칙으로 접는다.
        //  - 폴더는 이미 디스크의 이름으로 풀려 있다. 아직 없는 문서의 이름만 부른 쪽이 적은 글 그대로다.
        //  - **다른 파일을 하나로 접지 않는 쪽이 앞선다.** 합치면 멀쩡한 저장을 낡은 판본으로 물리친다. APFS 밖의 파일 시스템은
        //    `ß`와 `ss`, `ā`와 `Ā` 같은 이름을 저마다 다르게 가리므로, 대소문자를 가리지 않으면 ASCII만 접는다.
        //  - 폴더에 묻지 못하면 그대로 둔다.
        [[nodiscard]] std::filesystem::path folded_document_key(const std::filesystem::path& key)
        {
            const std::filesystem::path folder { key.parent_path() };
            const std::optional<bool> apfs { folder_on_apfs(folder.native()) };
            if (apfs.has_value() == false)
                return key;
            const bool ignores_case { macos::folder_ignores_case(folder.c_str()) };
            std::string name { key.filename().native() };
            if (*apfs)
            {
                if (const std::optional<std::string> folded { folded_apfs_name(name, ignores_case) }; folded.has_value())
                    name = *folded;
            }
            else if (ignores_case)
            {
                for (char& unit : name)
                    if (unit >= 'A' && unit <= 'Z')
                        unit = static_cast<char>(unit - 'A' + 'a');
            }
            return folder / name;
        }

        [[nodiscard]] detail::document_saves& document_writes()
        {
            return detail::file_writes(nullptr, &folded_document_key);
        }
    }

    bool reset_file_save_revision(const std::u8string_view path)
    {
        return document_writes().reset(path);
    }

    platform_result replace_file_atomically(const std::u8string_view path, const std::span<const std::uint8_t> contents)
    {
        return replace_file_atomically(path, contents, {});
    }

    static platform_result write_document(std::u8string_view path, std::span<const std::uint8_t> contents);

    platform_result replace_file_atomically(const std::u8string_view path, const std::span<const std::uint8_t> contents, const file_save_options options)
    {
        return document_writes().save(path, contents, options, write_document);
    }

    static platform_result write_document(const std::u8string_view path, const std::span<const std::uint8_t> contents)
    {
        if (path.empty())
            return { platform_status::failed, u8"The file path is empty.", std::nullopt };
        const std::optional<std::string> resolved { follow_links(macos::narrow(path)) };
        if (resolved.has_value() == false)
            return errno_failure(u8"Failed to follow the symbolic link");
        const std::string& target { *resolved };
        struct stat existing {};
        const bool replacing { ::stat(target.c_str(), &existing) == 0 && S_ISREG(existing.st_mode) };
        std::string temporary {};
        // 있던 문서를 바꿀 때는 권한을 옮기기 전까지 소유자만 읽는다. 새 문서는 0666으로 열어 umask를 따르게 한다.
        const int file { create_temporary(target, static_cast<mode_t>(replacing ? 0600 : 0666), temporary) };
        if (file < 0)
            return errno == ENOENT ? platform_result { platform_status::failed, u8"The folder of the file does not exist.", std::nullopt } : errno_failure(u8"Failed to create the temporary file");
        bool written { write_all(file, contents) };
        if (written && replacing)
            carry_over_metadata(target, existing, file);
        // macOS의 fsync는 장치 캐시까지 내리지 않는다. 이름을 바꾸기 전에 F_FULLFSYNC로 내린다.
        written = written && (::fcntl(file, F_FULLFSYNC) == 0 || ::fsync(file) == 0);
        const platform_result failed_write { written ? success() : errno_failure(u8"Failed to write the temporary file") };
        const int closed { ::close(file) };
        if (closed != 0 && written)
        {
            const auto failure { errno_failure(u8"Failed to close the temporary file") };
            discard_temporary(temporary);
            return failure;
        }
        if (written == false)
        {
            discard_temporary(temporary);
            return failed_write;
        }
        if (::rename(temporary.c_str(), target.c_str()) != 0)
        {
            const platform_result result { errno_failure(u8"Failed to replace the file") };
            discard_temporary(temporary);
            return result;
        }
        return success();
    }

    struct file_lock::state
    {
        int file { -1 };
        bool locked { false };
        platform_result status {};

        state() = default;
        state(const state&) = delete;
        state& operator=(const state&) = delete;

        ~state()
        {
            if (file >= 0)
                ::close(file);
        }
    };

    file_lock::file_lock(const std::u8string_view path)
        : state_ { std::make_unique<state>() }
    {
        if (path.empty())
        {
            state_->status = { platform_status::failed, u8"The lock path is empty.", std::nullopt };
            return;
        }
        state_->file = ::open(macos::narrow(path).c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (state_->file < 0)
        {
            state_->status = errno_failure(u8"Failed to open the lock file");
            return;
        }
        if (::flock(state_->file, LOCK_EX | LOCK_NB) != 0)
        {
            state_->status = errno == EWOULDBLOCK ? success() : errno_failure(u8"Failed to lock the file");
            return;
        }
        state_->locked = true;
        state_->status = success();
    }

    file_lock::file_lock(file_lock&&) noexcept = default;
    file_lock& file_lock::operator=(file_lock&&) noexcept = default;
    file_lock::~file_lock() = default;

    bool file_lock::locked() const noexcept
    {
        return state_ != nullptr && state_->locked;
    }

    const platform_result& file_lock::status() const noexcept
    {
        static const platform_result moved { platform_status::failed, u8"The file lock was moved from.", std::nullopt };
        return state_ != nullptr ? state_->status : moved;
    }

    platform_result reveal_in_file_manager(const std::u8string_view path)
    {
        if (path.empty())
            return { platform_status::failed, u8"The path is empty.", std::nullopt };
#if TARGET_OS_IPHONE
        return unsupported(u8"iOS has no file manager that apps can open at a path.");
#else
        @autoreleasepool
        {
            NSString* const text { macos::make_ns_string(path) };
            if (text == nil)
                return { platform_status::failed, u8"The path is not valid UTF-8.", std::nullopt };
            if ([[NSFileManager defaultManager] fileExistsAtPath:text] == NO)
                return { platform_status::not_found, u8"The file does not exist.", std::nullopt };
            NSURL* const url { [NSURL fileURLWithPath:text] };
            [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ url ]];
        }
        return success();
#endif
    }

    platform_result launch_program(const std::u8string_view program, const std::span<const std::u8string> arguments, const launch_options& options)
    {
        if (program.empty())
            return { platform_status::failed, u8"The program path is empty.", std::nullopt };
#if TARGET_OS_IPHONE
        static_cast<void>(arguments);
        static_cast<void>(options);
        return unsupported(u8"iOS apps cannot start other programs.");
#else
        std::vector<std::string> owned {};
        owned.reserve(arguments.size() + 1);
        owned.push_back(macos::narrow(program));
        for (const std::u8string& argument : arguments)
            owned.push_back(macos::narrow(argument));
        std::vector<char*> argv {};
        argv.reserve(owned.size() + 1);
        for (std::string& argument : owned)
            argv.push_back(argument.data());
        argv.push_back(nullptr);

        // 거두는 쪽의 queue는 띄우기 전에 세워 둔다.
        const child_reaper* const reaper { options.wait ? nullptr : &launched_children() };
        posix_spawn_file_actions_t actions {};
        posix_spawn_file_actions_init(&actions);
        const std::string directory { macos::narrow(options.working_directory) };
        if (directory.empty() == false)
            posix_spawn_file_actions_addchdir_np(&actions, directory.c_str());
        pid_t child { 0 };
        const int spawned { ::posix_spawnp(&child, owned.front().c_str(), &actions, nullptr, argv.data(), environ) };
        posix_spawn_file_actions_destroy(&actions);
        if (spawned != 0)
        {
            // 작업 폴더의 chdir 실패도 ENOENT로 온다. 프로그램이 없는 것과 가른다 (Win32도 없는 작업 폴더는 `failed`다).
            if (spawned == ENOENT && directory.empty() == false)
            {
                struct stat info {};
                if (::stat(directory.c_str(), &info) != 0)
                    return { platform_status::failed, u8"The working directory does not exist.", std::nullopt };
            }
            errno = spawned;
            return spawned == ENOENT ? platform_result { platform_status::not_found, u8"The program was not found.", std::nullopt } : errno_failure(u8"Failed to start the program");
        }
        if (reaper != nullptr)
        {
            reaper->track(child);
            return success();
        }
        int status { 0 };
        while (::waitpid(child, &status, 0) < 0)
            if (errno != EINTR)
                return errno_failure(u8"Failed to wait for the program");
        platform_result result { success() };
        if (WIFEXITED(status))
            result.exit_code = WEXITSTATUS(status);
        return result;
#endif
    }

    platform_result open_url(const std::u8string_view url, const open_url_options& options)
    {
        if (url_scheme_allowed(url, options.schemes) == false)
            return { platform_status::failed, u8"The URL has no allowed scheme or holds a character that a URL cannot carry.", std::nullopt };
        @autoreleasepool
        {
            NSString* const text { macos::make_ns_string(url) };
            NSURL* const value { text != nil ? [NSURL URLWithString:text] : nil };
            if (value == nil)
                return { platform_status::failed, u8"The URL is not valid.", std::nullopt };
#if TARGET_OS_IPHONE
            // UIApplication은 메인 thread에서만 부른다. 열 앱이 있는지는 묻지 않는다 (Info.plist에 scheme을 적은 앱만 물을 수 있다).
            //  - 열지 못한 결과는 비동기로 와서 돌려주지 못한다. 시스템에 넘겼으면 `ok`이고, 열지 못한 것은 표준 오류에 남긴다.
            //  - 주소에는 사용자의 값이 담길 수 있어 scheme만 적는다.
            dispatch_async(dispatch_get_main_queue(), ^{
              [[UIApplication sharedApplication] openURL:value
                                                 options:@{}
                                       completionHandler:^(BOOL opened) {
                                         if (opened == NO)
                                             std::fprintf(stderr, "luil: the system did not open a URL of the scheme %s\n", value.scheme.UTF8String ?: "(none)");
                                       }];
            });
#else
            if ([[NSWorkspace sharedWorkspace] openURL:value] == NO)
                return { platform_status::not_found, u8"No app can open the URL.", std::nullopt };
#endif
        }
        return success();
    }

    platform_result set_background_priority(const bool background)
    {
        // QoS가 macOS의 thread 우선순위다. 배경은 utility, 되돌리면 기본이다.
        //  - pthread 계열이라 errno를 세우지 않고 오류 번호를 돌려준다.
        const int result { ::pthread_set_qos_class_self_np(background ? QOS_CLASS_UTILITY : QOS_CLASS_DEFAULT, 0) };
        if (result != 0)
        {
            errno = result;
            return errno_failure(u8"Failed to change the thread priority");
        }
        return success();
    }

    struct blocking_io_canceller::state
    {
    };

    blocking_io_canceller::blocking_io_canceller()
        : state_ { std::make_unique<state>() }
    {
    }

    blocking_io_canceller::blocking_io_canceller(blocking_io_canceller&&) noexcept = default;
    blocking_io_canceller& blocking_io_canceller::operator=(blocking_io_canceller&&) noexcept = default;
    blocking_io_canceller::~blocking_io_canceller() = default;

    platform_result blocking_io_canceller::cancel() const
    {
        return unsupported(u8"This platform has no call that cancels another thread's blocking I/O.");
    }

    std::optional<std::chrono::weekday> user_first_weekday()
    {
        @autoreleasepool
        {
            // NSCalendar는 일요일이 1이다. chrono의 weekday는 일요일이 0이다.
            //  - `currentCalendar`는 처음 읽은 설정에 머문다. 실행 중 바꾼 주의 첫날을 따르는 것은 autoupdating 쪽이다.
            const NSUInteger first { [[NSCalendar autoupdatingCurrentCalendar] firstWeekday] };
            if (first < 1 || first > 7)
                return std::nullopt;
            return std::chrono::weekday { static_cast<unsigned>(first - 1) };
        }
    }

    std::vector<std::u8string> user_ui_languages()
    {
        std::vector<std::u8string> languages {};
        @autoreleasepool
        {
            for (NSString* const language in [NSLocale preferredLanguages])
                if (std::u8string tag { macos::from_ns_string(language) }; tag.empty() == false)
                    languages.push_back(std::move(tag));
        }
        return languages;
    }
}
