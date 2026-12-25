#include "luil/app/platform_services.h"
#include "host/document_saves.h"

#include "win32/atomic_file.h"
#include "win32/command_line.h"
#include "win32/executable_path.h"
#include "win32/instance_message.h"
#include "win32/owned_handle.h"
#include "win32/utf8.h"
#include "win32/win32_error.h"
#include "win32/win32_locale.h"

#include <windows.h>

#include <aclapi.h>
#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <limits>
#include <utility>
#include <vector>

// 플랫폼 도구의 Windows 쪽이다 (platform-services-design.md).
namespace luil {
    namespace {
        [[nodiscard]] platform_result success() noexcept
        {
            return { platform_status::ok, {}, std::nullopt };
        }

        [[nodiscard]] platform_result failure(std::u8string message)
        {
            return { platform_status::failed, std::move(message), std::nullopt };
        }

        [[nodiscard]] platform_result last_error(const std::u8string_view what)
        {
            return failure(win32::make_last_error(what));
        }

        [[nodiscard]] std::optional<std::wstring> wide(const std::u8string_view text)
        {
            return win32::utf8_to_utf16(text).value;
        }

        using win32::owned_handle;

        // 창 속성 이름을 가진 최상위 창을 찾는 상태다 (`find_marked_window`).
        struct mark_search
        {
            const wchar_t* property { nullptr };
            HWND found { nullptr };
        };

        BOOL CALLBACK pick_marked_window(const HWND window, const LPARAM parameter)
        {
            auto* const search { reinterpret_cast<mark_search*>(parameter) };
            if (GetPropW(window, search->property) == nullptr)
                return TRUE;
            search->found = window;
            return FALSE;
        }

        // 표식이 선 첫 최상위 창이다. 숨은 창도 훑는다. 없으면 nullptr다.
        [[nodiscard]] HWND find_marked_window(const std::wstring& property) noexcept
        {
            mark_search search { property.c_str(), nullptr };
            EnumWindows(&pick_marked_window, reinterpret_cast<LPARAM>(&search));
            return search.found;
        }

        // 대상의 속성(숨김·시스템·보관·색인 제외)과 생성 시각을 다 쓴 임시 파일에 옮긴다. 옮기지 못해도 저장은 한다.
        void carry_basic_information(const HANDLE temporary, const wchar_t* const target) noexcept
        {
            WIN32_FILE_ATTRIBUTE_DATA existing {};
            if (GetFileAttributesExW(target, GetFileExInfoStandard, &existing) == FALSE)
                return;
            // 0인 시각은 바꾸지 않는다는 뜻이다.
            FILE_BASIC_INFO information {};
            information.CreationTime.LowPart = existing.ftCreationTime.dwLowDateTime;
            information.CreationTime.HighPart = static_cast<LONG>(existing.ftCreationTime.dwHighDateTime);
            // 읽기 전용은 옮기지 않는다. 교체에 실패한 임시 파일을 지우지 못한다 (읽기 전용 대상은 교체도 되지 않는다).
            information.FileAttributes = existing.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED);
            static_cast<void>(SetFileInformationByHandle(temporary, FileBasicInfo, &information, sizeof(information)));
        }

        // 물려받지 않고 그 파일에 따로 준 접근 규칙이 있는가.
        [[nodiscard]] bool has_explicit_rule(ACL& rules) noexcept
        {
            for (DWORD index { 0 }; index < rules.AceCount; ++index)
            {
                void* rule { nullptr };
                if (GetAce(&rules, index, &rule) != FALSE && (static_cast<const ACE_HEADER*>(rule)->AceFlags & INHERITED_ACE) == 0)
                    return true;
            }
            return false;
        }

        // 대상에 따로 준 접근 규칙이나 상속을 끊은 표시가 있으면 임시 파일에 옮긴다. 옮기지 못해도 저장은 한다.
        //  - 물려받은 규칙뿐이면 손대지 않는다. 같은 폴더의 임시 파일이 같은 규칙을 물려받는다.
        //  - 내용을 쓰기 전에, 임시 파일을 아무와도 나누지 않는 핸들로 쥔 동안 부른다. 좁혀 둔 파일의 새 내용이
        //    폴더의 규칙으로 읽히는 틈이 없다. 이미 연 핸들의 쓰기는 좁은 규칙에 막히지 않는다.
        void carry_access_rules(const wchar_t* const temporary, const wchar_t* const target) noexcept
        {
            ACL* rules { nullptr };
            PSECURITY_DESCRIPTOR descriptor { nullptr };
            if (GetNamedSecurityInfoW(target, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &rules, nullptr, &descriptor) != ERROR_SUCCESS)
                return;
            SECURITY_DESCRIPTOR_CONTROL control {};
            DWORD revision { 0 };
            if (rules != nullptr && GetSecurityDescriptorControl(descriptor, &control, &revision) != FALSE)
            {
                const bool detached { (control & SE_DACL_PROTECTED) != 0 };
                if (detached || has_explicit_rule(*rules))
                {
                    const SECURITY_INFORMATION information { DACL_SECURITY_INFORMATION | (detached ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION) };
                    // API는 이름을 고치지 않지만 형이 `LPWSTR`이다.
                    static_cast<void>(SetNamedSecurityInfoW(const_cast<wchar_t*>(temporary), SE_FILE_OBJECT, information, nullptr, nullptr, rules, nullptr));
                }
            }
            LocalFree(descriptor);
        }

        // 핸들을 닫은 임시 파일을 이름으로 지운다. 지우지 못하면 남긴다.
        //  - 대상에서 옮긴 규칙이 지우기를 막으면, 만든 계정이 소유자로서 갖는 규칙 바꾸기 권한으로 규칙을 통째로 바꾸고 다시
        //    지운다. 허용 규칙을 더하기만 하면 지우기를 거부하는 규칙에 진다. 옮긴 규칙이 소유자의 그 권한까지 뺐으면 남는다.
        //  - 새 규칙은 소유자의 지우기만 준다. 다시 지우지 못해도 내용이 더 읽히지 않는다.
        void discard_temporary(const wchar_t* const temporary) noexcept
        {
            if (DeleteFileW(temporary) != FALSE || GetLastError() != ERROR_ACCESS_DENIED)
                return;
            PSECURITY_DESCRIPTOR descriptor { nullptr };
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;SD;;;OW)", SDDL_REVISION_1, &descriptor, nullptr) == FALSE)
                return;
            const bool replaced { SetFileSecurityW(temporary, DACL_SECURITY_INFORMATION, descriptor) != FALSE };
            LocalFree(descriptor);
            if (replaced)
                static_cast<void>(DeleteFileW(temporary));
        }

        // 다 쓴 임시 파일의 이름을 대상 이름으로 바꾼다. 성공하면 `ERROR_SUCCESS`, 아니면 마지막 오류 번호다.
        //  - 이름 바꾸기 한 번이라 읽는 쪽은 옛 파일이나 새 파일을 본다. `ReplaceFileW`는 속성을 남기지만 바꾸는 사이에
        //    대상 이름이 없는 틈이 있어 쓰지 않는다.
        //  - 잠깐의 잠금은 `file_publish_attempts`까지 다시 시도한다. 읽기 전용 대상과 폴더는 기다려도 같아 바로 답한다.
        [[nodiscard]] DWORD publish_file(const wchar_t* const temporary, const wchar_t* const target, const win32::file_operations& operations) noexcept
        {
            DWORD delay { win32::file_publish_first_retry_ms };
            for (int attempt { 1 };; ++attempt)
            {
                if (operations.replace(temporary, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE)
                    return ERROR_SUCCESS;
                const DWORD code { GetLastError() };
                const bool transient { code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION || code == ERROR_ACCESS_DENIED };
                const DWORD attributes { GetFileAttributesW(target) };
                const bool fixed { attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)) != 0 };
                if (transient == false || fixed || attempt >= win32::file_publish_attempts)
                    return code;
                Sleep(delay);
                delay *= 2;
            }
        }

        // 다듬은 절대 경로다 (상대 경로는 이 프로세스의 지금 폴더 기준). 읽지 못하면 빈 값이다.
        [[nodiscard]] std::optional<std::wstring> full_path(const std::wstring& path)
        {
            std::wstring buffer(32768, L'\0');
            const DWORD length { GetFullPathNameW(path.c_str(), static_cast<DWORD>(buffer.size()), buffer.data(), nullptr) };
            if (length == 0 || length >= buffer.size())
                return std::nullopt;
            buffer.resize(length);
            return buffer;
        }

        [[nodiscard]] std::wstring system_directory()
        {
            std::wstring buffer(MAX_PATH, L'\0');
            const UINT length { GetSystemDirectoryW(buffer.data(), static_cast<UINT>(buffer.size())) };
            buffer.resize(length < buffer.size() ? length : 0u);
            return buffer;
        }

        // 맨 프로그램 이름을 찾는 폴더다: 실행 파일의 폴더, 시스템 폴더, Windows 폴더, `PATH`의 절대 경로.
        //  - `CreateProcessW`의 기본 순서는 지금 폴더를 시스템 폴더보다 먼저 본다. 문서를 열어 지금 폴더가 그 문서의
        //    폴더가 된 앱이 거기 놓인 실행 파일을 띄우게 되므로 직접 찾는다.
        [[nodiscard]] std::vector<std::wstring> program_search_directories()
        {
            std::vector<std::wstring> directories {};
            if (const std::wstring executable { win32::current_executable_path() }; executable.empty() == false)
                directories.push_back(std::filesystem::path { executable }.parent_path().wstring());
            if (std::wstring directory { system_directory() }; directory.empty() == false)
                directories.push_back(std::move(directory));
            std::wstring windows(MAX_PATH, L'\0');
            if (const UINT length { GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size())) }; length != 0 && length < windows.size())
            {
                windows.resize(length);
                directories.push_back(std::move(windows));
            }
            std::wstring variable(32768, L'\0');
            const DWORD length { GetEnvironmentVariableW(L"PATH", variable.data(), static_cast<DWORD>(variable.size())) };
            if (length != 0 && length < variable.size())
            {
                variable.resize(length);
                for (std::wstring& entry : win32::absolute_path_entries(variable))
                    directories.push_back(std::move(entry));
            }
            return directories;
        }

        // `cmd.exe`의 인자 하나를 잇는다 (`win32::make_batch_command_line`의 규칙).
        void append_batch_word(std::wstring& line, const std::wstring_view word, const bool quote)
        {
            if (quote)
                line.push_back(L'"');
            std::size_t backslashes { 0 };
            for (const wchar_t character : word)
            {
                if (character == L'\\')
                {
                    ++backslashes;
                }
                else
                {
                    // 따옴표 앞의 백슬래시는 배치 파일이 넘겨받는 프로그램을 위해 두 배로 하고 따옴표는 겹쳐 쓴다.
                    if (character == L'"')
                    {
                        line.append(backslashes, L'\\');
                        line.push_back(L'"');
                    }
                    // 뒤에 붙는 `character`까지 합치면 `%%cd:~,%`다. `%`는 따옴표 안에서도 펼쳐진다.
                    else if (character == L'%')
                    {
                        line += L"%%cd:~,";
                    }
                    backslashes = 0;
                }
                line.push_back(character);
            }
            if (quote)
            {
                line.append(backslashes, L'\\');
                line.push_back(L'"');
            }
        }

        [[nodiscard]] bool batch_word_needs_quotes(const std::wstring_view word) noexcept
        {
            constexpr std::wstring_view plain_punctuation { L"#$*+-./:?@\\_" };
            // 끝의 백슬래시는 배치 파일이 `"%~1"`처럼 감쌀 때 닫는 따옴표를 삼킨다.
            if (word.empty() || word.back() == L'\\')
                return true;
            return std::ranges::any_of(word, [plain_punctuation](const wchar_t character) {
                const bool alphanumeric { (character >= L'0' && character <= L'9') || (character >= L'A' && character <= L'Z') || (character >= L'a' && character <= L'z') };
                return alphanumeric == false && plain_punctuation.find(character) == std::wstring_view::npos;
            });
        }

        // 이 프로세스의 작업 폴더다. 읽지 못하면 오류 글을 `error`에 둔다.
        [[nodiscard]] std::optional<std::u8string> current_directory(std::u8string& error)
        {
            // 확장 길이 경로의 상한(32,767자)과 끝 NUL을 한 번에 담는다. 크기를 묻고 읽는 두 호출 사이에 폴더가 바뀌는 틈이 없다.
            std::wstring buffer(32768, L'\0');
            const DWORD length { GetCurrentDirectoryW(static_cast<DWORD>(buffer.size()), buffer.data()) };
            if (length == 0 || length >= buffer.size())
            {
                error = win32::make_last_error(u8"Failed to read the working directory");
                return std::nullopt;
            }
            buffer.resize(length);
            std::optional<std::u8string> directory { win32::utf16_to_utf8(buffer).value };
            if (directory.has_value() == false)
                error = u8"The working directory is not valid UTF-16.";
            return directory;
        }

        // 저장할 문서의 이름을 견주는 Windows의 규칙이다 (`detail::document_key_less`).
        //  - Windows의 파일 이름은 대소문자를 가리지 않고, 바꾸기는 디스크의 이름을 저장에 쓴 대소문자로 바꾼다. 가려 견주면 같은
        //    문서가 저장 앞뒤로 갈리므로 접어서 견준다. 접기는 파일 시스템처럼 서수이고 로캘을 타지 않는다.
        //  - 접은 글은 견줄 때만 쓴다. 쓰기는 앱이 준 경로 그대로 한다.
        //  - 폴더별로 대소문자를 가리게 한 폴더에서는 대소문자만 다른 두 문서가 한 문서로 선다.
        [[nodiscard]] bool document_name_less(const std::filesystem::path& left, const std::filesystem::path& right)
        {
            const auto& a { left.native() };
            const auto& b { right.native() };
            return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_LESS_THAN;
        }

        // 저장과 기록 지우기가 같은 규칙의 줄을 쓰도록 이 함수로만 부른다.
        [[nodiscard]] detail::document_saves& document_writes()
        {
            return detail::file_writes(&document_name_less);
        }
    }

    namespace win32 {
        std::wstring quote_argument(const std::wstring_view argument)
        {
            if (argument.empty() == false && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
                return std::wstring { argument };
            std::wstring quoted { L"\"" };
            std::size_t backslashes { 0 };
            for (const wchar_t character : argument)
            {
                if (character == L'\\')
                {
                    ++backslashes;
                    continue;
                }
                // 따옴표 앞의 백슬래시는 두 배로, 따옴표는 백슬래시 하나를 더 붙인다. 그 밖의 백슬래시는 그대로다.
                if (character == L'"')
                    quoted.append(backslashes * 2 + 1, L'\\');
                else
                    quoted.append(backslashes, L'\\');
                backslashes = 0;
                quoted.push_back(character);
            }
            // 닫는 따옴표 앞이라 끝의 백슬래시도 두 배다.
            quoted.append(backslashes * 2, L'\\');
            quoted.push_back(L'"');
            return quoted;
        }

        std::wstring make_command_line(const std::wstring_view program, const std::span<const std::wstring> arguments)
        {
            std::wstring line { quote_argument(program) };
            for (const std::wstring& argument : arguments)
            {
                line.push_back(L' ');
                line += quote_argument(argument);
            }
            return line;
        }

        bool batch_file_path(const std::wstring_view path) noexcept
        {
            if (path.size() < 4)
                return false;
            const wchar_t* const extension { path.data() + path.size() - 4 };
            return CompareStringOrdinal(extension, 4, L".bat", 4, TRUE) == CSTR_EQUAL || CompareStringOrdinal(extension, 4, L".cmd", 4, TRUE) == CSTR_EQUAL;
        }

        std::optional<std::wstring> make_batch_command_line(const std::wstring_view script, const std::span<const std::wstring> arguments)
        {
            constexpr std::wstring_view line_breakers { L"\r\n\0", 3 };
            if (script.empty() || script.find(L'"') != std::wstring_view::npos || script.find_first_of(line_breakers) != std::wstring_view::npos)
                return std::nullopt;
            // 바깥 따옴표 한 벌은 `/s /c`가 벗긴다. 안에 남는 것이 `cmd`가 읽는 명령이다.
            std::wstring line { L"cmd.exe /e:ON /v:OFF /d /s /c \"" };
            append_batch_word(line, script, true);
            for (const std::wstring& argument : arguments)
            {
                if (argument.find_first_of(line_breakers) != std::wstring::npos)
                    return std::nullopt;
                line.push_back(L' ');
                append_batch_word(line, argument, batch_word_needs_quotes(argument));
            }
            line.push_back(L'"');
            return line;
        }

        std::vector<std::wstring> absolute_path_entries(const std::wstring_view path_variable)
        {
            const auto separator = [](const wchar_t character) { return character == L'\\' || character == L'/'; };
            std::vector<std::wstring> entries {};
            std::wstring entry {};
            bool quoted { false };
            const auto finish = [&entries, &entry, separator]() {
                const bool drive { entry.size() >= 3 && entry[1] == L':' && separator(entry[2]) };
                const bool share { entry.size() >= 2 && separator(entry[0]) && separator(entry[1]) };
                if (drive || share)
                    entries.push_back(entry);
                entry.clear();
            };
            for (const wchar_t character : path_variable)
            {
                if (character == L'"')
                    quoted = !quoted;
                else if (character == L';' && quoted == false)
                    finish();
                else
                    entry.push_back(character);
            }
            finish();
            return entries;
        }

        std::optional<std::wstring> find_program(const std::wstring_view name, const std::span<const std::wstring> directories)
        {
            const bool has_extension { name.find(L'.') != std::wstring_view::npos };
            for (const std::wstring& directory : directories)
            {
                std::wstring candidate { directory };
                if (candidate.empty() == false && candidate.back() != L'\\' && candidate.back() != L'/')
                    candidate.push_back(L'\\');
                candidate += name;
                if (has_extension == false)
                    candidate += L".exe";
                const DWORD attributes { GetFileAttributesW(candidate.c_str()) };
                if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    return candidate;
            }
            return std::nullopt;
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

    platform_result replace_file_atomically(const std::u8string_view path, const std::span<const std::uint8_t> contents, const file_save_options options)
    {
        return document_writes().save(path, contents, options, [](const auto name, const auto bytes) {
            return win32::replace_file(name, bytes, {});
        });
    }

    platform_result win32::replace_file(const std::u8string_view path, const std::span<const std::uint8_t> contents, const file_operations& operations)
    {
        const std::optional<std::wstring> target { wide(path) };
        if (target.has_value() == false || target->empty())
            return failure(u8"The file path is empty or not valid UTF-8.");

        // PID가 재사용되어 이전 파일이 남았어도, 이번 호출이 직접 만든 파일만 지운다.
        static std::atomic<std::uint64_t> serial { 0 };
        const std::wstring prefix { *target + L"." + std::to_wstring(GetCurrentProcessId()) + L"." };
        struct pending_file
        {
            std::wstring name {};
            bool owned { false };
            ~pending_file()
            {
                if (owned)
                    discard_temporary(name.c_str());
            }
        };
        pending_file temporary {};

        {
            // 오류 글을 먼저 만들고 이 범위를 벗어난다. 이름으로 지우는 것은 핸들이 닫힌 뒤다.
            owned_handle file {};
            // 다 쓰지 못한 임시 파일은 닫기 전에 쥔 핸들로 지운다. 대상에서 옮긴 규칙이 지우기를 주지 않고 폴더도 자식
            // 지우기를 주지 않으면 이름으로는 지울 수 없지만, 핸들은 규칙을 옮기기 전에 지우기 권한을 받았다.
            struct unwritten_file
            {
                const owned_handle& file;
                bool discard { true };
                ~unwritten_file()
                {
                    if (discard == false || file.valid() == false)
                        return;
                    FILE_DISPOSITION_INFO disposition { TRUE };
                    static_cast<void>(SetFileInformationByHandle(file.get(), FileDispositionInfo, &disposition, sizeof(disposition)));
                }
            };
            unwritten_file unwritten { file };
            for (int attempt { 0 }; attempt < 128; ++attempt)
            {
                temporary.name = prefix + std::to_wstring(serial.fetch_add(1, std::memory_order_relaxed)) + L".tmp";
                file = owned_handle { CreateFileW(temporary.name.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr) };
                if (file.valid())
                {
                    temporary.owned = true;
                    break;
                }
                const DWORD code { GetLastError() };
                if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS)
                    continue;
                if (code == ERROR_PATH_NOT_FOUND)
                {
                    // 폴더가 있는데도 이 답이면 임시 파일의 접미사가 붙어 경로의 길이 한도를 넘은 것이다.
                    const std::size_t separator { target->find_last_of(L"\\/") };
                    if (separator == std::wstring::npos || GetFileAttributesW(target->substr(0, separator + 1).c_str()) != INVALID_FILE_ATTRIBUTES)
                        return failure(u8"The file path is too long for a temporary file next to it.");
                    return failure(u8"The folder of the file does not exist.");
                }
                return failure(make_hresult_error(u8"Failed to create the temporary file", HRESULT_FROM_WIN32(code)));
            }
            if (file.valid() == false)
                return failure(u8"Could not reserve a unique temporary file.");
            carry_access_rules(temporary.name.c_str(), target->c_str());
            std::size_t written_total { 0 };
            while (written_total < contents.size())
            {
                const DWORD chunk { static_cast<DWORD>(std::min<std::size_t>(contents.size() - written_total, 1u << 30u)) };
                DWORD written { 0 };
                if (operations.write(file.get(), contents.data() + written_total, chunk, &written, nullptr) == FALSE)
                    return last_error(u8"Failed to write the temporary file");
                if (written == 0)
                    return failure(u8"Writing the temporary file made no progress.");
                written_total += written;
            }
            if (operations.flush(file.get()) == FALSE)
                return last_error(u8"Failed to flush the temporary file");
            carry_basic_information(file.get(), target->c_str());
            unwritten.discard = false;
        }
        if (const DWORD code { publish_file(temporary.name.c_str(), target->c_str(), operations) }; code != ERROR_SUCCESS)
            return failure(win32::make_hresult_error(u8"Failed to replace the file", HRESULT_FROM_WIN32(code)));
        temporary.owned = false;
        return success();
    }

    struct single_instance::state
    {
        // 받은 이름 그대로다. 첫째의 주 창이 표식을 거는 이름이고 둘째가 첫째를 찾는 이름이다.
        std::u8string name {};
        owned_handle mutex {};
        bool primary { false };
        platform_result status {};
    };

    single_instance::single_instance(const std::u8string_view name)
        : state_ { std::make_unique<state>() }
    {
        state_->name = name;
        std::u8string full { u8"Local\\luil-instance:" };
        full += name;
        const std::optional<std::wstring> mutex_name { wide(full) };
        if (name.empty() || mutex_name.has_value() == false)
        {
            state_->status = failure(u8"The instance name is empty or not valid UTF-8.");
            return;
        }
        state_->mutex = owned_handle { CreateMutexW(nullptr, FALSE, mutex_name->c_str()) };
        if (state_->mutex.valid() == false)
        {
            state_->status = last_error(u8"Failed to create the instance mutex");
            return;
        }
        // 이미 있던 뮤텍스면 다른 인스턴스가 먼저 섰다. 핸들은 그래도 쥔다 — 놓으면 첫째가 끝난 뒤 다음 둘째가 첫째가 된다.
        state_->primary = GetLastError() != ERROR_ALREADY_EXISTS;
        state_->status = success();
    }

    single_instance::single_instance(single_instance&&) noexcept = default;
    single_instance& single_instance::operator=(single_instance&&) noexcept = default;
    single_instance::~single_instance() = default;

    bool single_instance::primary() const noexcept
    {
        return state_ != nullptr && state_->primary;
    }

    const platform_result& single_instance::status() const noexcept
    {
        // 옮겨 간 뒤의 빈 객체도 답한다.
        static const platform_result moved { platform_status::failed, u8"The instance guard was moved from.", std::nullopt };
        return state_ != nullptr ? state_->status : moved;
    }

    std::u8string_view single_instance::name() const noexcept
    {
        return state_ != nullptr ? std::u8string_view { state_->name } : std::u8string_view {};
    }

    platform_result single_instance::send_to_primary(const std::span<const std::u8string> arguments, const instance_send_options& options) const
    {
        if (state_ == nullptr)
            return failure(u8"The instance guard was moved from.");
        // 서지 못한 객체(빈 이름이나 뮤텍스 오류)는 보낼 곳도 모른다.
        if (state_->status.ok() == false)
            return state_->status;
        const std::optional<std::wstring> property { win32::instance_property_name(state_->name) };
        if (property.has_value() == false)
            return failure(u8"The instance name holds a NUL character or is longer than 241 UTF-16 code units.");
        std::u8string directory_error {};
        const std::optional<std::u8string> directory { current_directory(directory_error) };
        if (directory.has_value() == false)
            return failure(std::move(directory_error));
        const win32::instance_encode_result message { win32::encode_instance_message(arguments, *directory, options.activate) };
        if (message.ok() == false)
            return failure(std::u8string { win32::instance_message_error_text(message.error) });
        if (state_->primary)
            return { platform_status::not_found, {}, std::nullopt };

        using clock = std::chrono::steady_clock;
        const clock::time_point deadline { clock::now() + std::max(options.timeout, std::chrono::milliseconds::zero()) };
        // 다음 시도까지 쉰다. 시한이 지났으면 거짓이다. 첫 창이 아직 서지 않았을 수 있어 50 ms마다 다시 찾는다.
        const auto pause = [&deadline]() {
            const auto remaining { std::chrono::ceil<std::chrono::milliseconds>(deadline - clock::now()) };
            if (remaining <= std::chrono::milliseconds::zero())
                return false;
            Sleep(static_cast<DWORD>(std::min(remaining, std::chrono::milliseconds { 50 }).count()));
            return true;
        };

        COPYDATASTRUCT data {};
        data.dwData = win32::instance_message_tag;
        data.cbData = static_cast<DWORD>(message.units.size() * sizeof(wchar_t));
        data.lpData = const_cast<wchar_t*>(message.units.data());
        for (;;)
        {
            const HWND window { find_marked_window(*property) };
            if (window == nullptr)
            {
                if (pause() == false)
                    return { platform_status::not_found, {}, std::nullopt };
                continue;
            }
            // 첫째는 앞 창이 아니라 스스로 앞으로 서지 못한다. 사용자의 동작으로 뜬 이 프로세스가 그 권한을 미리 넘긴다.
            // 둘째가 사용자 동작으로 뜬 것이 아니면 OS가 거절하지만 그래도 보내고, 결과에 싣지 않는다.
            if (options.activate)
            {
                DWORD process { 0 };
                GetWindowThreadProcessId(window, &process);
                if (process != 0)
                    static_cast<void>(AllowSetForegroundWindow(process));
            }
            const long long remaining { std::chrono::ceil<std::chrono::milliseconds>(deadline - clock::now()).count() };
            // 0이나 음수는 "기다리지 않음"이 되므로 적어도 1 ms를 준다. 위쪽은 INFINITE(0xFFFFFFFF)를 피한다.
            const UINT wait { static_cast<UINT>(std::clamp<long long>(remaining, 1, std::numeric_limits<LONG>::max())) };
            DWORD_PTR answer { 0 };
            SetLastError(ERROR_SUCCESS);
            // 첫째가 응답하지 않으면 시한까지 기다린다. 그동안 부른 thread는 다른 메시지를 풀지 않는다.
            if (SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG | SMTO_BLOCK, wait, &answer) != 0)
                return answer != 0 ? success() : failure(u8"The first instance did not accept the arguments.");
            const DWORD error { GetLastError() };
            // 그 사이 창이 사라졌다. 새 첫 창이 설 수 있어 다시 찾는다.
            if (error == ERROR_INVALID_WINDOW_HANDLE)
            {
                if (pause() == false)
                    return { platform_status::not_found, {}, std::nullopt };
                continue;
            }
            if (error == ERROR_ACCESS_DENIED)
                return failure(u8"Access is denied. The first instance runs with a higher privilege than this process.");
            if (error == ERROR_TIMEOUT || error == ERROR_SUCCESS)
                return failure(u8"The first instance did not answer in time. It may still receive the arguments later.");
            return failure(win32::make_hresult_error(u8"Failed to send the arguments to the first instance", HRESULT_FROM_WIN32(error)));
        }
    }

    struct file_lock::state
    {
        owned_handle file {};
        bool locked { false };
        platform_result status {};
    };

    file_lock::file_lock(const std::u8string_view path)
        : state_ { std::make_unique<state>() }
    {
        const std::optional<std::wstring> target { wide(path) };
        if (target.has_value() == false || target->empty())
        {
            state_->status = failure(u8"The lock path is empty or not valid UTF-8.");
            return;
        }
        state_->file
            = owned_handle { CreateFileW(target->c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) };
        if (state_->file.valid() == false)
        {
            state_->status = last_error(u8"Failed to open the lock file");
            return;
        }
        OVERLAPPED whole {};
        if (LockFileEx(state_->file.get(), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, MAXDWORD, MAXDWORD, &whole) == FALSE)
        {
            // 다른 쪽이 쥐었다. 잠그지 못한 것도 답이다 — 오류가 아니라 `locked()`가 거짓이다.
            if (GetLastError() == ERROR_LOCK_VIOLATION)
                state_->status = success();
            else
                state_->status = last_error(u8"Failed to lock the file");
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
        const std::optional<std::wstring> target { wide(path) };
        if (target.has_value() == false || target->empty())
            return failure(u8"The path is empty or not valid UTF-8.");
        std::error_code error {};
        const std::filesystem::path absolute { std::filesystem::absolute(std::filesystem::path { *target }, error) };
        if (error || std::filesystem::exists(absolute, error) == false)
            return { platform_status::not_found, {}, std::nullopt };
        // 부르는 thread에서 COM을 연다. 이미 열려 있으면(다른 모델이어도) 그대로 쓴다.
        const HRESULT initialized { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE) };
        PIDLIST_ABSOLUTE item { nullptr };
        HRESULT result { SHParseDisplayName(absolute.c_str(), nullptr, &item, 0, nullptr) };
        if (SUCCEEDED(result))
        {
            result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            CoTaskMemFree(item);
        }
        if (SUCCEEDED(initialized))
            CoUninitialize();
        if (FAILED(result))
            return failure(win32::make_hresult_error(u8"Failed to show the file in the file manager", result));
        return success();
    }

    platform_result launch_program(const std::u8string_view program, const std::span<const std::u8string> arguments, const launch_options& options)
    {
        const std::optional<std::wstring> executable { wide(program) };
        if (executable.has_value() == false || executable->empty())
            return failure(u8"The program path is empty or not valid UTF-8.");
        std::vector<std::wstring> wide_arguments {};
        for (const std::u8string& argument : arguments)
        {
            std::optional<std::wstring> converted { wide(argument) };
            if (converted.has_value() == false)
                return failure(u8"An argument is not valid UTF-8.");
            wide_arguments.push_back(std::move(*converted));
        }
        std::optional<std::wstring> directory {};
        if (options.working_directory.empty() == false)
        {
            directory = wide(options.working_directory);
            if (directory.has_value() == false)
                return failure(u8"The working directory is not valid UTF-8.");
        }
        // 띄울 파일이다. 비어 있으면 `CreateProcessW`가 명령 줄의 첫 낱말(폴더를 적은 경로)을 읽는다.
        std::optional<std::wstring> application {};
        // 폴더 구분자도 드라이브 표시도 없으면 맨 이름이다. 지금 폴더를 빼고 직접 찾는다.
        if (executable->find_first_of(L"\\/:") == std::wstring::npos)
        {
            application = win32::find_program(*executable, program_search_directories());
            if (application.has_value() == false)
                return { platform_status::not_found, {}, std::nullopt };
        }
        // 배치 파일인지는 OS가 다듬은 경로로 본다 (`tool.bat.`도 `tool.bat`을 연다).
        const std::optional<std::wstring> target { full_path(application.has_value() ? *application : *executable) };
        if (target.has_value() == false)
            return failure(u8"Failed to resolve the program path.");
        // CreateProcessW는 명령 줄 버퍼를 고쳐 쓸 수 있어 쓰기 가능한 사본을 준다.
        std::wstring command_line {};
        if (win32::batch_file_path(*target))
        {
            // `cmd.exe`는 없는 파일도 띄운 뒤 종료 코드로만 알리므로 먼저 본다.
            if (GetFileAttributesW(target->c_str()) == INVALID_FILE_ATTRIBUTES)
                return { platform_status::not_found, {}, std::nullopt };
            std::optional<std::wstring> batch { win32::make_batch_command_line(*target, wide_arguments) };
            if (batch.has_value() == false)
                return failure(u8"A batch file argument holds a line break or a NUL character.");
            // `cmd.exe`가 읽는 명령 줄의 상한이다. 넘으면 `cmd`가 아무것도 돌리지 않고 끝난다.
            if (batch->size() > 8191)
                return failure(u8"The command line of the batch file is longer than 8191 characters.");
            command_line = std::move(*batch);
            // `%ComSpec%`나 맨 이름은 남이 바꿔 놓을 수 있어 시스템 폴더의 것을 쓴다.
            const std::wstring directory_of_cmd { system_directory() };
            if (directory_of_cmd.empty())
                return failure(u8"Failed to find the system directory.");
            application = directory_of_cmd + L"\\cmd.exe";
        }
        else
        {
            command_line = win32::make_command_line(*executable, wide_arguments);
        }
        STARTUPINFOW startup {};
        startup.cb = sizeof(startup);
        if (options.show_window == false)
        {
            startup.dwFlags = STARTF_USESHOWWINDOW;
            startup.wShowWindow = SW_HIDE;
        }
        PROCESS_INFORMATION process {};
        const DWORD flags { options.show_window ? 0u : static_cast<DWORD>(CREATE_NO_WINDOW) };
        if (CreateProcessW(application.has_value() ? application->c_str() : nullptr, command_line.data(), nullptr, nullptr, FALSE, flags | CREATE_UNICODE_ENVIRONMENT, nullptr
            , directory.has_value() ? directory->c_str() : nullptr, &startup, &process
            )
            == FALSE)
        {
            if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
                return { platform_status::not_found, {}, std::nullopt };
            return last_error(u8"Failed to start the program");
        }
        const owned_handle thread { process.hThread };
        const owned_handle child { process.hProcess };
        platform_result result { success() };
        if (options.wait)
        {
            DWORD code { 0 };
            if (WaitForSingleObject(child.get(), INFINITE) != WAIT_OBJECT_0 || GetExitCodeProcess(child.get(), &code) == FALSE)
                return last_error(u8"Failed to wait for the program");
            result.exit_code = static_cast<int>(code);
        }
        return result;
    }

    platform_result open_url(const std::u8string_view url, const open_url_options& options)
    {
        if (url_scheme_allowed(url, options.schemes) == false)
            return failure(u8"The URL has no allowed scheme or holds a character that a URL cannot carry.");
        const std::optional<std::wstring> target { wide(url) };
        if (target.has_value() == false)
            return failure(u8"The URL is not valid UTF-8.");
        // scheme 처리기가 COM으로 서는 shell 확장일 수 있어, ShellExecuteEx 문서대로 부르는 thread에서 apartment를 연다.
        // 이미 열려 있으면(다른 모델이어도) 그대로 쓴다.
        const HRESULT initialized { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE) };
        SHELLEXECUTEINFOW execute {};
        execute.cbSize = sizeof(execute);
        // NOASYNC: 메시지 루프가 없거나 곧 끝날 thread에서도 넘기기가 끝난 뒤 돌아온다.
        // FLAG_NO_UI: 처리기가 없을 때 shell이 대화 상자를 띄우지 않고 오류로 답하게 한다.
        execute.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        execute.lpVerb = L"open";
        execute.lpFile = target->c_str();
        execute.nShow = SW_SHOWNORMAL;
        const bool opened { ShellExecuteExW(&execute) != FALSE };
        const DWORD error { opened ? ERROR_SUCCESS : GetLastError() };
        if (SUCCEEDED(initialized))
            CoUninitialize();
        if (opened)
            return success();
        if (error == ERROR_NO_ASSOCIATION)
            return { platform_status::not_found, u8"No app is registered for the URL scheme.", std::nullopt };
        return failure(win32::make_hresult_error(u8"Failed to open the URL", HRESULT_FROM_WIN32(error)));
    }

    platform_result set_background_priority(const bool background)
    {
        if (SetThreadPriority(GetCurrentThread(), background ? THREAD_MODE_BACKGROUND_BEGIN : THREAD_MODE_BACKGROUND_END) != FALSE)
            return success();
        // 이미 그 모드면 할 일이 없다 — 되돌리기를 두 번 불러도 실패가 아니다.
        if (GetLastError() == ERROR_THREAD_MODE_ALREADY_BACKGROUND || GetLastError() == ERROR_THREAD_MODE_NOT_BACKGROUND)
            return success();
        return last_error(u8"Failed to change the thread priority");
    }

    struct blocking_io_canceller::state
    {
        owned_handle thread {};
        platform_result status {};
    };

    blocking_io_canceller::blocking_io_canceller()
        : state_ { std::make_unique<state>() }
    {
        // `GetCurrentThread`는 "부르는 thread"를 뜻하는 가짜 핸들이라, 다른 thread에서 쓸 진짜 핸들로 옮긴다.
        HANDLE thread { nullptr };
        if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread, THREAD_TERMINATE, FALSE, 0) == FALSE)
        {
            state_->status = last_error(u8"Failed to hold the thread for cancellation");
            return;
        }
        state_->thread = owned_handle { thread };
        state_->status = success();
    }

    blocking_io_canceller::blocking_io_canceller(blocking_io_canceller&&) noexcept = default;
    blocking_io_canceller& blocking_io_canceller::operator=(blocking_io_canceller&&) noexcept = default;
    blocking_io_canceller::~blocking_io_canceller() = default;

    platform_result blocking_io_canceller::cancel() const
    {
        if (state_ == nullptr || state_->thread.valid() == false)
            return state_ != nullptr ? state_->status : failure(u8"The canceller holds no thread.");
        if (CancelSynchronousIo(state_->thread.get()) != FALSE)
            return success();
        if (GetLastError() == ERROR_NOT_FOUND)
            return { platform_status::not_found, {}, std::nullopt };
        return last_error(u8"Failed to cancel the blocked I/O");
    }

    std::optional<std::chrono::weekday> user_first_weekday()
    {
        // `LOCALE_RETURN_NUMBER`면 버퍼에 수가 들고 크기는 wchar_t 수로 센다. 사용자가 지역 설정에서 바꾼 값을 읽는다.
        DWORD value { 0 };
        if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&value), sizeof(value) / sizeof(wchar_t)) == 0)
            return std::nullopt;
        return win32::weekday_from_locale_first_day(value);
    }

    std::vector<std::u8string> user_ui_languages()
    {
        // `GetUserDefaultLocaleName`은 지역 서식의 이름이라 표시 언어와 다를 수 있어 쓰지 않는다.
        ULONG count { 0 };
        ULONG size { 0 };
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) == FALSE || size == 0u)
            return {};
        std::wstring list(size, L'\0');
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, list.data(), &size) == FALSE)
            return {};
        return win32::language_tags_from_multi_string(list);
    }
}
