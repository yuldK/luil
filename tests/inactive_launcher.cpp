// 뒤에 적힌 명령을 비활성 시작 정보로 띄우고 끝 코드를 그대로 돌려준다.
//
//   luil_inactive_launcher <실행 파일> [인자...]
//   luil_inactive_launcher --report-startup    (이 실행기의 시험만 쓴다: 자기가 받은 시작 정보를 찍고 끝난다)
//
// 라이브러리의 주 창은 프로세스의 시작 정보(`STARTUPINFO`)에서 처음 표시 명령을 읽는다. `desktop` 레이블의 시험을 이것으로
// 감싸 띄우면 시험 창이 사용자가 쓰던 창의 초점을 가져가지 않는다. 시작 정보는 띄우는 쪽만 정할 수 있어 실행기가 따로 있다.

#include <windows.h>

#include <cstdio>
#include <string>

namespace {
    // 시험이 내는 끝 코드(실패 수, 건너뜀 4)와 헷갈리지 않는 값이다.
    constexpr int launch_failed { 125 };

    // 명령줄에서 자기 이름만 떼고 나머지를 글자 그대로 준다. 인자를 풀었다가 다시 이으면 시험 이름의 따옴표와 쉼표가 바뀔 수 있다.
    [[nodiscard]] const wchar_t* command_tail() noexcept
    {
        const wchar_t* at { GetCommandLineW() };
        bool quoted { false };
        for (; *at != L'\0' && (quoted || (*at != L' ' && *at != L'\t')); ++at)
            if (*at == L'"')
                quoted = quoted == false;
        while (*at == L' ' || *at == L'\t')
            ++at;
        return at;
    }

    int fail(const char* const step)
    {
        std::fprintf(stderr, "luil_inactive_launcher: %s failed (%lu)\n", step, GetLastError());
        return launch_failed;
    }
}

int main()
{
    std::wstring command { command_tail() };
    if (command.empty())
    {
        std::fprintf(stderr, "usage: luil_inactive_launcher <executable> [arguments...]\n");
        return launch_failed;
    }
    if (command == L"--report-startup")
    {
        STARTUPINFOW received {};
        received.cb = sizeof(received);
        GetStartupInfoW(&received);
        std::printf("show=%u flags=%lu\n", static_cast<unsigned int>(received.wShowWindow), received.dwFlags);
        return 0;
    }

    // 시간을 넘긴 시험을 ctest가 끝낼 때 죽는 것은 이 실행기다. 핸들이 닫히면 띄운 프로세스도 함께 끝나게 한다.
    const HANDLE job { CreateJobObjectW(nullptr, nullptr) };
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job == nullptr || SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) == FALSE)
        return fail("CreateJobObject");

    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    startup.wShowWindow = SW_SHOWNOACTIVATE;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process {};
    // 멈춘 채로 띄워 job에 넣은 뒤에 돌린다. 먼저 돌리면 job에 들기 전에 띄운 손자 프로세스가 남을 수 있다.
    if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &startup, &process) == FALSE)
        return fail("CreateProcess");
    if (AssignProcessToJobObject(job, process.hProcess) == FALSE)
    {
        const int result { fail("AssignProcessToJobObject") };
        TerminateProcess(process.hProcess, launch_failed);
        return result;
    }

    ResumeThread(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code { launch_failed };
    if (GetExitCodeProcess(process.hProcess, &code) == FALSE)
        return fail("GetExitCodeProcess");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(job);
    return static_cast<int>(code);
}
