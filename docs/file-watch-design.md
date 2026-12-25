# 파일 변경 감시

폴더 하나, 그 아래 전부, 또는 파일 하나의 변경을 OS 알림으로 받아 앱에 묶음으로 건넨다. Windows는 `ReadDirectoryChangesW`, Android는 NDK의 inotify다. 공개 형식은 새 헤더 `include/luil/app/file_watcher.h`의 `file_watcher`·`file_watcher_config`·`file_change_batch`다. thread 수명과 전달은 [`http_client`](http-client-design.md)와 같은 계약이다.

## 문제

앱이 폴더 감시를 직접 지으면 다음을 모두 맞춰야 한다.

- OS 원시(`ReadDirectoryChangesW`, inotify)를 thread에서 기다려야 하므로 thread를 세우고 막힌 기다림을 풀 정지 길을 따로 짓는다.
- 결과를 나르는 길은 `app_host::post_app_message`다. app inbox는 `reject_newest`라 포화하면 조용히 버린다([app_host.h](../include/luil/app/app_host.h), [messaging.md](concepts/messaging.md)). 원 이벤트를 하나씩 메시지로 만들면 폭주 한 번에 알림이 사라지고, 앱은 사라진 것도 모른다.
- 같은 파일의 저장 한 번이 이벤트 여럿이다. luil의 `replace_file_atomically`부터 임시 파일에 쓰고 이름을 바꾼다([platform-services-design.md](platform-services-design.md)). 합치는 규칙이 없으면 앱은 임시 파일을 읽으려 하거나 같은 파일을 여러 번 다시 읽는다.
- 두 OS의 뜻이 다르다. Windows는 이름 바꿈을 옛 이름·새 이름 두 항목으로, inotify는 cookie로 짝지은 두 이벤트로 준다. inotify는 하위 폴더를 따라가지 않는다. 넘침은 Windows가 빈 결과로, inotify가 `IN_Q_OVERFLOW`로 알린다. 앱마다 이 차이를 다시 맞춘다.
- 감시 thread가 `deliver` 도중에 앱 자원이 부서지면 use-after-free다. 정지가 종료 순서에 맞아야 한다.

## 공개 형식

`include/luil/app/file_watcher.h`, namespace `luil`. [platform_services.h](../include/luil/app/platform_services.h) 옆이다. `include/luil/app`은 core 검사 범위라([verify_core_portability.cmake](../cmake/verify_core_portability.cmake)) OS 헤더를 들이지 않는다.

```cpp
namespace luil {
    // 0은 "받아들이지 않았다"이다 (http_ticket과 같다).
    struct file_watch_ticket
    {
        std::uint64_t value { 0 };
        [[nodiscard]] explicit operator bool() const noexcept { return value != 0; }
        [[nodiscard]] bool operator==(const file_watch_ticket&) const noexcept = default;
    };

    enum class file_watch_scope
    {
        folder,  // 그 폴더의 바로 아래 항목
        subtree, // 그 아래 전부
        file,    // 파일 하나 (부모 폴더를 보고 이름으로 거른다)
    };

    enum class file_change_kind { created, removed, modified, renamed };

    struct file_change
    {
        file_change_kind kind { file_change_kind::modified };
        // 감시 경로 기준 상대 경로다. 구분자는 두 플랫폼 모두 '/'다.
        // file 감시는 부모 폴더 기준이라 그 파일의 이름이다.
        std::u8string path {};
        // renamed의 옛 이름이다. 나머지는 비었다.
        std::u8string old_path {};
    };

    enum class file_watch_end
    {
        none,    // 감시가 이어진다
        removed, // 앱이 remove했다
        lost,    // 대상이 사라졌거나 OS가 감시를 끊었다. error가 이유다
    };

    struct file_change_batch
    {
        file_watch_ticket ticket {};
        std::vector<file_change> changes {};
        // 한 경로는 묶음 안에서 한 번만 나온다 (path로든 old_path로든).
        // 넘쳤다. changes는 일부이거나 비었고, 앱은 그 범위를 다시 훑어야 한다.
        bool rescan { false };
        file_watch_end end { file_watch_end::none };
        std::u8string error {};
        // 앞서 deliver가 거절한 묶음을 다시 낸 것이다. 그 사이의 변경이 합쳐졌을 수 있다.
        bool retried { false };
    };

    struct file_watcher_config
    {
        // 감시 thread에서 불린다. 받았으면 참이다 (결정 1). 비어 있으면 받은 것으로 본다.
        std::function<bool(file_change_batch)> deliver {};
        // 마지막 변경 뒤 이만큼 조용하면 묶음을 낸다.
        std::chrono::milliseconds settle { 100 };
        // 변경이 그치지 않아도 첫 변경 뒤 이만큼이면 낸다.
        std::chrono::milliseconds max_delay { 1000 };
        // 감시 하나의 묶음에 담을 상한이다. 넘으면 비우고 rescan이다.
        std::size_t max_changes { 4096 };
        std::chrono::milliseconds stop_budget { 1000 };
        // add가 기다릴 상한이다. Windows만 지킨다 (결정 8).
        std::chrono::milliseconds add_timeout { 2000 };
    };

    class file_watcher
    {
    public:
        ~file_watcher(); // stop()을 부른다
        [[nodiscard]] static std::unique_ptr<file_watcher> create(file_watcher_config configuration, std::u8string& error);
        // 경로가 없거나(file이면 부모 폴더가 없거나) OS가 거절하면 빈 표이고 error에 적는다.
        [[nodiscard]] file_watch_ticket add(std::u8string_view path, file_watch_scope scope, std::u8string& error);
        // 모르는 표·끝난 표는 아무 일도 하지 않는다.
        void remove(file_watch_ticket ticket) noexcept;
        void stop() noexcept;
    private:
        struct engine;
        std::unique_ptr<engine> engine_ {};
    };
}
```

헤더는 이 위에 복사·이동 금지와 비공개 생성자(`http_client`와 같다), test가 쓰는 `file_change::operator==`를 더한다.

비공개 파일은 셋에 test 손잡이 header 하나다. 합치기·짝짓기·디바운스·넘침·거절된 묶음의 재전달은 OS를 모르는 순수 로직이라 core의 `src/host/file_watch_batch.h`·`.cpp`에 둔다(`file_watch_batch`와 `offer_file_change_batch`). OS 호출은 `src/win32/file_watcher_win32.cpp`와 `src/android/file_watcher_android.cpp`에 둔다. Windows의 작은 버퍼 test 손잡이 `win32::set_file_watch_buffer_bytes_for_tests`와 `win32::set_file_watch_open_hook_for_tests`만 `src/win32/file_watcher_win32.h`에 따로 둔다.

## 규칙

**thread와 전달.** 감시자는 thread 하나를 소유한다. [threading-model.md](concepts/threading-model.md)는 일반 worker를 앱 정책이라 했고 그 판단은 그대로다. 이것은 `http_client`처럼 OS API를 옳게 쓰는 데 필요한 부품이다. OS 알림은 막히는 기다림으로 오고, logic thread는 막힐 수 없다.

- 그 thread가 OS를 기다리고, 묶음을 짓고, `deliver`를 차례로 부른다. 앱은 `deliver`에서 `post_app_message_ticketed`로 넘기고 그 표가 0이 아닌지를 답한다.
- `deliver` 안에서 `add`·`remove`는 되고 `stop`은 안 된다. 자기 자신을 join한다. debug 빌드가 assert로 잡는다. 던지면 삼키고 거절로 본다.
- 묶음은 감시 표 하나에 하나다. 한 번에 여러 감시의 묶음이 나가면 표마다 따로 부른다.
- `add`는 OS 감시가 걸릴 때까지 기다린다(Windows는 `add_timeout`까지). 돌아온 뒤의 변경은 놓치지 않는다. `remove`는 기다리지 않고 감시 thread에 넘긴다.

**끝맺음.** 받은 표마다 `end != none`인 묶음이 정확히 하나 온다. `stop`이 먼저 오면 오지 않는다.

- `remove`는 그 표의 남은 변경을 담은 마지막 묶음(`removed`)을 낸다. 앱 상태 기계는 "표를 받았으면 끝 묶음을 기다린다" 한 줄이다. `http_client`의 `cancel`이 답을 지우지 않는 것과 같은 이유다.
- 감시 폴더(file이면 부모 폴더)가 지워지거나 옮겨지거나 OS가 감시를 끊으면 `lost`다. 그 뒤 그 표에는 묶음이 없다.
- Windows와 Android의 감시 thread가 실패(메모리 부족 등)로 끝나면 답을 기다리는 `add`를 모두 실패로 답하고 살아 있는 감시마다 `lost`를 한 번 낸다. `remove`한 감시의 끝 묶음을 앱이 거절해 다시 내기를 기다리던 중이면 때를 기다리지 않고 그 묶음(`removed`)을 한 번 더 낸다. 부른 thread가 답을 영영 기다리지 않고, 앱은 감시가 죽은 것을 안다. 그 뒤의 `add`는 실패한다.

**묶음 짓기.** 원 이벤트는 감시마다 모은다. 마지막 변경 뒤 `settle`이 지나거나 첫 변경 뒤 `max_delay`가 지나면 낸다. 같은 경로는 한 항목으로 합친다.

| 앞 | 뒤 | 결과 |
| --- | --- | --- |
| created | modified | created |
| created | removed | 없음 |
| modified | modified | modified |
| modified | removed | removed |
| removed | created | modified |
| created | created | created |
| created(A) | renamed A→B | created(B) |
| modified(A) | renamed A→B | renamed A→B |
| removed(B) | renamed A→B | renamed A→B |
| renamed A→B | modified(B) | renamed A→B |
| renamed A→B | renamed B→C | renamed A→C |
| renamed A→B | removed(B) | removed(A) |
| renamed A→B | created(A) | created(B), modified(A) |

- 묶음은 묶기 시작한 때와 지금 사이의 순 변화다. 한 경로는 묶음 안에서 한 번만 나온다(`path`로든 `old_path`로든). 그래서 마지막 줄(편집기가 원본을 백업 이름으로 옮기고 새 원본을 쓰는 저장)은 이름 바꿈이 아니라 두 항목으로 풀린다. 원본은 내용이 바뀌었고 백업 이름은 새로 생겼다. 제자리로 돌아온 이름 바꿈(A→B 뒤 B→A)은 modified(A)다. 생겼다 사라져 묶음이 비면 모은 자리와 묶기 시작한 때도 잊는다. 다음 변경은 `settle`과 `max_delay`를 처음부터 센다. 자리를 남기면 낼 것이 없어 묶음을 짓지 않으므로 순 변화 없는 변경만 이어지는 폴더에서 메모리가 끝없이 는다.
- 이름 바꿈의 짝은 Windows가 이어 오는 `FILE_ACTION_RENAMED_OLD_NAME`·`NEW_NAME`, inotify가 같은 cookie의 `IN_MOVED_FROM`·`IN_MOVED_TO`다. 묶음을 낼 때까지 짝이 없으면 옛 이름만은 removed, 새 이름만은 created다. 감시 밖으로 나가고 들어온 것이 이 길이다. 반쪽 사이에 다른 이벤트가 끼어도 짝이 아니다. 반쪽이 두 번의 읽기에 걸쳐 와도 된다.
- `file` 감시는 부모 폴더의 변경을 다 합친 **뒤에** 이름으로 거른다. 임시 이름의 created가 있어야 이름 바꾼 저장이 그 파일의 항목 하나가 된다. 그래서 `max_changes`는 부모 폴더 전체의 항목 수로 센다. 거른 뒤 남는 것이 없으면 묶음을 내지 않는다.
- `file` 감시의 이름은 그 파일 시스템이 여는 것처럼 견준다. 글자 그대로 견주면 앱이 읽고 쓰는 데 성공한 파일의 변경이 조용히 오지 않는다. 항목의 `path`는 디스크의 이름이라 `add`에 준 이름과 글자가 다를 수 있다.
  - Windows는 대소문자를 가리지 않는다 (NTFS의 대문자 표와 같은 서수 비교).
  - macOS·iOS는 조합형과 분해형을 같게 보고, 볼륨이 대소문자를 가리지 않으면(`pathconf(_PC_CASE_SENSITIVE)`) 대소문자도 가리지 않는다. 규칙은 [`file_name_match.h`](../src/macos/file_name_match.h)다.
  - Android는 바이트 그대로 견준다.
- `deliver`가 거짓이면 그 묶음을 버리지 않는다. 다음 묶음에 합쳐 `settle` 뒤에 다시 낸다. 합친 것이 `max_changes`를 넘으면 비우고 rescan이다. 끝 묶음도 같은 길로 다시 낸다. 다시 낸 묶음은 `retried`가 참이다. 쥔 것이 순 변화 없이 사라지면 다음 묶음은 거짓이다. 받는 쪽이 앞서 거절한 일을 이어 세는지 시간으로 짐작하지 않게 하는 칸이다.
- `retried`가 보는 범위는 감시마다 다르다. `file` 감시는 그 파일이다. 앱에 나가는 것은 이름이 맞는 항목뿐이라 거절한 것도 그것뿐이다. 그 항목이 사라지면 같은 폴더의 다른 이름이 묶음에 남아 있어도 다음 묶음은 거짓이다. 옛 이름으로 남은 이름 바꿈은 사라진 것이 아니다. `folder`·`subtree` 감시는 묶음 전체다. 항목마다 세지 않으므로 거절한 항목이 사라져도 그 사이에 모인 다른 항목이 남아 있으면 참이고, 모은 것이 모두 사라져야 거짓이다. rescan과 끝 묶음은 항목으로 가르지 않으므로 앞서 거절했으면 참이다.
- 앱이 거절을 이어 가는 동안에는 생겼다 사라진 항목의 빈 칸이 묶음을 받을 때까지 남는다(거절이 풀리면 비워진다). `max_changes`는 살아 있는 항목만 세어 이 칸을 막지 않으므로 칸 수는 거절이 이어진 시간에 묶인다.
- OS 넘침(Windows의 빈 결과나 `ERROR_NOTIFY_ENUM_DIR`, inotify의 `IN_Q_OVERFLOW`)은 그 감시의 rescan이다. 감시는 다시 걸린다. inotify의 큐는 감시자 하나에 하나라 어느 감시의 것이 빠졌는지 모른다. 그 감시자의 모든 감시에 rescan을 단다.

**종류의 뜻.** 두 플랫폼이 같은 뜻이 되게 맞춘다.

- `modified`는 "내용이 바뀌었을 수 있다"이다. 쓰기가 끝났다는 뜻이 아니다. Windows에는 닫힘 알림이 없다. Android는 `IN_MODIFY`와 `IN_CLOSE_WRITE`를 모두 받아 `modified` 하나로 합친다. `settle`이 유일한 완료 짐작이다.
- Windows 거름은 이름(파일·폴더)과 `LAST_WRITE`·`SIZE`다. 속성만 바뀐 것은 받지 않는다. inotify의 `IN_ATTRIB`도 받지 않는다. 시각만 바꾼 것(`touch`)은 Windows에서 `modified`로 올 수 있다.
- 폴더인지 파일인지는 싣지 않는다. Windows의 `FILE_NOTIFY_INFORMATION`에 그 값이 없다. 필요하면 앱이 본다.
- 폴더 하나를 옮기거나 지우면 그 아래 항목마다 알리지 않을 수 있다. 앱은 그 경로 아래 전부의 변경으로 본다.
- 처음 훑기는 하지 않는다. 앱은 `add`를 먼저 하고 그다음 읽는다. 거꾸로 하면 그 사이의 변경을 놓친다.

**경로.** 경로는 UTF-8이고 감시 경로 기준 상대 경로다. Windows의 `\`는 `/`로 바꾼다. UTF-8·UTF-16으로 옮길 수 없는 이름(Android의 바이트열, Windows의 짝 없는 surrogate)은 항목으로 내지 않고 그 감시에 rescan을 단다. Windows가 짧은 이름(8.3)으로 준 이름은 `GetLongPathNameW`로 늘린다. 지워진 파일은 늘릴 수 없어 그대로 둔다.

**정지.** `stop()`은 멱등이고 어느 thread에서든 부른다. 차례가 계약이다.

1. 새 `add`를 거절한다. Windows는 막힌 폴더 열기를 끊어, 기다리던 `add`가 실패로 곧 돌아온다.
2. thread를 깨워 멈추고 join한다. 이 뒤로 `deliver`는 없다. 아직 내지 않은 변경은 버린다.
3. 걸어 둔 OS 감시를 모두 풀고 `stop_budget` 안에서 OS가 버퍼를 놓기를 기다린다. 넘기면 버퍼를 일부러 남긴다(`http_client`와 같다).

표준 host 순서에서는 `logic_driver::stop_workers()`에서 `stop()`을 부른다. `deliver`가 쥔 자원보다 먼저다. `logic_driver::cancel()`에서 할 일은 없다. 감시자는 오래 끌 일감을 들지 않는다.

## 결정

**1. API 모양.** `create(config, error)`와 `bool deliver`다. `deliver`가 거짓이면 감시자가 그 묶음을 다음 묶음에 합쳐 다시 낸다. `http_client`처럼 `void`로 두면 inbox가 거절해도 감시자가 몰라 앱마다 다시 훑는 코드를 써야 하고, `app_host&`를 받으면 host 없는 test와 도구에서 못 쓴다. 대신 감시자가 거절된 묶음을 상한까지 쥔다.

**2. 전달 단위.** 원 이벤트를 하나씩 내지 않고 위 표대로 합친 묶음과 rescan 표식을 낸다. 변경을 보는 앱이 원하는 것은 "무엇을 다시 읽을까"이고, 원 이벤트는 폭주 때 inbox를 채운다. 그래서 최소 `settle`만큼 늦고 같은 경로의 중간 상태(created 뒤 removed)는 보이지 않는다.

**3. 범위와 기본값.** `add`가 `folder`·`subtree`·`file` 가운데 하나를 받고 기본값은 없다. 앱이 고르는 비용을 의식하게 하기 위해서다. Android의 `subtree`는 폴더마다 watch를 걸어 `max_user_watches`에 묶인다.

**4. 디바운스 값.** `settle` 100 ms, `max_delay` 1000 ms, `max_changes` 4096이 기본이다. `settle`은 편집기의 저장 한 번이 낸 여러 이벤트를 한 묶음에 모으려는 값이고, 쉬지 않고 쓰는 로그도 1초마다 보인다. 백신·색인기가 그 뒤에 건드리면 묶음이 하나 더 온다.

**5. Android 범위.** 앱 전용 저장소만 보장한다. 앱이 쓰는 설정과 자원이 거기에 있다. 공유 저장소는 받되 보장하지 않으므로 다른 앱의 변경을 놓칠 수 있다.

**6. 네트워크 공유·이동식 드라이브.** 변경 알림이 약한 경로는 보장하지 않고 폴링 대체를 두지 않는다. 폴링은 주기 정책이 따로 필요하다. 그 경로를 보는 앱은 스스로 폴링한다.

**7. 정지 예산.** `stop()`은 OS가 버퍼를 놓기를 `stop_budget`(기본 1초)까지만 기다린다. 다 놓을 때까지 기다리면 OS가 놓지 않을 때 종료가 멈춘다. 예산을 넘기면 버퍼를 일부러 남긴다. Windows는 끊은 폴더 열기가 돌아오는 것도 같은 예산 안에서만 기다린다. thread의 join에는 상한이 없다. 그 뒤로 `deliver`가 없다는 약속이 join에 달려 있다.

**8. `add`의 상한.** Windows의 `add`는 `add_timeout`(기본 2초)까지만 기다린다. 응답 없는 서버의 UNC 경로는 OS의 네트워크 시한까지 열리지 않고, `add`는 흔히 logic thread에서 불린다. 거기서 더 막히면 종료 신호를 3초 안에 처리하지 못해 정상 종료 대신 강제 종료에 이른다. 대신 잠든 디스크처럼 늦게 답하는 경로도 실패할 수 있다. 앱은 다시 부르거나 worker에서 상한을 늘려 부른다. 다른 플랫폼은 감시 thread가 직접 열고 상한 없이 기다린다.

오류 글은 `platform_result`처럼 개발자용 영문 진단이고 화면 글이 없다.

## 플랫폼

### Win32

- 감시마다 폴더 핸들 하나다. `CreateFileW(FILE_LIST_DIRECTORY, FILE_SHARE_READ | WRITE | DELETE, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED)`. `FILE_SHARE_DELETE`가 없으면 감시가 그 폴더의 삭제·이름 바꿈을 막는다.
- 겹친 I/O의 `ReadDirectoryChangesW`를 I/O 완료 포트 하나에 묶는다. thread는 `GetQueuedCompletionStatusEx`로 기다리고, 기다림의 시한은 가장 가까운 묶음 시각이다. 핸들 수에 64개 상한이 없다.
- `stop`과 `add`·`remove`는 `PostQueuedCompletionStatus`로 thread를 깨운다. 감시를 풀 때는 `CancelIoEx` 뒤 그 완료를 받고 나서 버퍼를 놓는다.
- **폴더는 감시 thread가 열지 않는다.** 경로를 보고(`GetFileAttributesW`) 폴더를 여는(`CreateFileW`) 호출은 동기이고 서버가 답하지 않으면 막힌다. 감시 thread에 두면 경로 하나가 다른 감시의 읽기와 `deliver`, `stop`까지 붙든다. 그래서 `add`마다 짧게 사는 여는 thread를 세운다. 감시 thread는 연 핸들을 받아 완료 포트에 묶고 첫 읽기를 거는 일만 한다.
  - 시한을 넘긴 `add`와 `stop`은 여는 thread의 동기 I/O를 `CancelSynchronousIo`로 끊는다. 끊기는 호출 하나에만 닿으므로 여는 쪽은 호출 사이마다 취소를 보고, `stop`은 돌아올 때까지 되풀이해 끊는다. 여는 동안에만 그 thread의 핸들을 내걸어 다른 I/O를 끊지 않는다.
  - 드라이버가 취소를 받지 않으면 `stop`은 `stop_budget`만 기다리고 간다. 남은 thread는 감시자가 아니라 나눠 쥔 상태(`open_board`)만 만지므로 감시자가 사라진 뒤에 돌아와도 된다.
  - 이미 건 폴더의 실제 경로(옮겨졌는지)와 짧은 이름을 늘리는 물음은 감시 thread에 남는다. 거는 데 성공한 서버가 나중에 끊기면 이 물음이 다른 감시를 늦출 수 있다. `stop`은 이 물음도 끊는다. `deliver` 안의 앱 I/O는 끊지 않는다.
- 버퍼는 감시마다 64 KB다. 네트워크 경로는 64 KB를 넘는 버퍼를 거절한다. 모든 경로를 같은 크기로 두어 갈래를 만들지 않는다.
- 감시 폴더가 지워지면 읽기가 오류로 끝난다. 그 오류를 `lost`로 바꾼다(`ERROR_ACCESS_DENIED`다. 지움이 대기 중인 폴더라 다시 걸기도 같은 오류로 실패한다). 핸들은 옮겨 간 폴더를 따라가므로, 묶음을 낼 때 `GetFinalPathNameByHandleW`를 처음 경로와 견주어 달라졌으면 `lost`다. 안의 변경이 없으면 늦게 안다.
- 핸들 소유는 `src/win32/owned_handle.h`, OS 오류 글은 `win32::make_last_error`를 쓴다(아래 비공개 helper). 경로 변환은 `src/win32/utf8.h`의 `utf8_to_utf16`·`utf16_to_utf8`이 맡는다.
- 한계: SMB 공유는 서버가 변경 알림을 주지 않으면 `add`가 실패하거나 알림이 오지 않는다. 다른 기계가 바꾼 것은 늦거나 빠질 수 있다. 이동식 드라이브는 열린 핸들 때문에 "안전하게 제거"가 막힐 수 있다. 앱이 감시를 내려야 한다.

### Android

- `inotify_init1(IN_NONBLOCK | IN_CLOEXEC)`과 정지용 `eventfd`를 `poll` 하나로 기다린다. 시한은 가장 가까운 묶음 시각이다. JNI도 Java도 쓰지 않는다. 감시 thread는 JVM에 붙지 않는다. Java 0줄 방침([android-design.md](android-design.md))과 부딪칠 것이 없다.
- 거는 표시는 `IN_CREATE | IN_DELETE | IN_MODIFY | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR`이다. 뿌리의 `IN_DELETE_SELF`·`IN_MOVE_SELF`·`IN_IGNORED`·`IN_UNMOUNT`는 `lost`다.
- `subtree`는 폴더마다 watch를 건다. 새 폴더(`IN_CREATE | IN_ISDIR`, 들어온 `IN_MOVED_TO | IN_ISDIR`)는 watch를 먼저 걸고 그 안을 훑어 이미 있는 항목을 created로 낸다. watch를 걸기 전에 생긴 파일이 이렇게 잡히고, 겹친 것은 created+created로 합쳐진다. 안에서 옮긴 폴더는 watch 표의 경로를 고친다. 밖으로 나간 폴더는 그 아래 watch를 푼다. 같은 읽기 안에 `IN_MOVED_TO` 짝이 오지 않은 폴더가 밖으로 나간 것이다.
- 생성 직후 이름이 바뀌어 처음 경로에 감시가 없을 수 있다. 이때는 이름 변경 쌍이 있어도 목적지에 새로 걸고 하위 폴더를 훑는다. `IN_Q_OVERFLOW`가 오면 이전 경로와 보류한 이름 변경 쌍을 버리고 살아 있는 모든 감시를 뿌리부터 다시 훑는다. 건 감시는 풀지 않는다. 풀면 감시마다 `IN_IGNORED`가 같은 큐에 쌓여 복구가 다음 넘침을 만든다. 이미 건 폴더는 같은 wd로 돌아와 경로만 고쳐지고, 다시 훑어도 나오지 않은 wd만 푼다. 앱에는 `rescan`을 알리고 복구에 실패한 감시는 `lost`로 마친다.
- 한 감시자 안에서 두 감시가 같은 폴더를 걸면 inotify는 같은 wd를 준다. wd마다 그것을 쓰는 감시를 세고 마지막 감시가 놓을 때만 푼다. 같은 폴더의 파일 둘을 `file`로 따로 거는 것이 흔한 모양이다.
- watch 수가 `max_user_watches`를 넘으면(`ENOSPC`) `add`는 빈 표와 오류다. 이미 선 `subtree`가 새 폴더에서 넘으면 그 감시는 `lost`다. 일부만 보는 감시를 조용히 두지 않는다.
- 앱 전용 저장소는 보장한다. 경로는 `android_app::activity->internalDataPath`(`GameActivity`)이고 `run_application`이 `set_files_directory`에 주는 값과 같다. 비공개 `android::files_directory()`는 앱이 부를 수 없고, 공개 접근자는 범위 밖이다. 앱은 자기 `android_main`이 받은 `android_app`에서 읽는다.
- 공유 저장소는 FUSE를 거쳐 다른 앱이 만든 변경이 오지 않을 수 있어 보장하지 않는다.
- JNI helper는 필요 없다. errno 글은 아래 비공개 helper의 `android::make_errno_error`를 쓴다.

### macOS

- 감시마다 FSEvents stream 하나다(`kFSEventStreamCreateFlagFileEvents | NoDefer | WatchRoot | UseCFTypes | UseExtendedData`, 지연 10 ms). 첫 이벤트는 곧바로 오고 이어지는 것만 10 ms씩 모인다. 묶음의 `settle`이 진짜 디바운스다. 소스는 [file_watcher_macos.mm](../src/macos/file_watcher_macos.mm)다.
- stream은 감시자의 직렬 dispatch queue에 건다. 콜백은 이벤트마다 그 경로를 `lstat`으로 보아 지금 있는지와 파일 번호(inode)를 실어 감시 thread에 넘긴다. 감시 thread는 조건 변수를 가장 가까운 묶음 시각까지 기다린다. 묶음 짓기와 `deliver`는 그 thread가 한다. `add`는 그 thread가 `FSEventStreamStart`를 마친 뒤 돌아온다.
- FSEvents는 늘 그 아래 전부를 본다. `folder`·`file`은 바로 아래 이름만 남긴다. 뿌리 자신의 이벤트는 버린다. 경로는 FSEvents가 주는 정식 경로(`/var` → `/private/var`)이므로 뿌리도 `F_GETPATH`로 같은 꼴로 바꿔 견준다.
- **표지가 쌓인다.** 같은 경로의 표지는 그 이름이 사는 동안 쌓여 온다(만든 파일을 고쳐도 `ItemCreated`, 이름을 바꿔 온 파일을 고쳐도 `ItemRenamed`가 붙는다). 그래서 표지만으로 종류를 정하지 않는다.
  - 내용·이름 표지(`ItemCreated`·`ItemRemoved`·`ItemRenamed`·`ItemModified`)가 하나도 없는 이벤트는 버린다. 속성만 바뀐 것을 받지 않는 다른 플랫폼과 같다. 새 파일의 첫 이벤트가 `XattrMod`만 들고 `ItemCreated`보다 먼저 올 때가 있어(여러 test가 함께 돌 때) 그것을 고침으로 내지 않는 자리이기도 하다.
  - 지금 없는 이름: `ItemRenamed`가 있으면 이름 바꿈의 옛 이름(`moved_from`, cookie는 파일 번호), 없으면 removed다.
  - 지금 있는 이름: 바로 앞이 같은 파일 번호의 옛 이름이면 새 이름(`moved_to`)이다. FSEvents는 옛 이름·새 이름을 이어 준다. 아니면 이 감시가 이미 본 이름은 modified(지우고 다시 만들었거나 덮어쓴 이름 바꿈도 순 변화는 고침이다), 처음 보는 이름은 `ItemCreated`나 `ItemRenamed`가 있으면 created, 없으면 modified다.
  - 본 이름은 감시마다 65536개까지 쥔다. 넘으면 잊고, 잊은 이름의 다음 고침은 created로 올 수 있다. 감시를 걸기 직전에 만든 파일도 표지가 남아 첫 고침이 created로 올 수 있다. 둘 다 "다시 읽어라"라 앱의 일은 같다.
  - 아주 짧게 생겼다 사라진 이름은 한 이벤트(`Created | Removed`)로 와 removed로 낸다. 감시 전부터 있던 파일의 지움을 놓치지 않으려고 이쪽을 고른다. 앱이 본 적 없는 이름의 removed가 올 수 있다.
- 이벤트는 fseventsd를 거쳐 와 바쁠 때 늦게 온다. `remove`는 끝 묶음을 짓기 전에 `FSEventStreamFlushSync`로 그때까지의 이벤트를 받아 처리한다. 끝 묶음에 `remove` 앞의 변경이 실린다.
- 같은 늦음 때문에 `kFSEventStreamEventIdSinceNow`여도 `add` 앞에 만든 것의 만듦이 `add` 뒤에 온다(여러 test가 함께 돌 때, 이벤트 번호도 시작 뒤의 것이다). 남으면 뒤의 이름 바꿈이 합치기 표대로 created로 바뀐다. `add`는 `FSEventStreamStart` 뒤 `FSEventStreamFlushSync`로 쌓인 것을 받아 버린다. 그래도 fseventsd의 밀린 몫은 더 늦게 올 수 있어, 지금 없는 이름의 만듦뿐인 이벤트와, 처음 보는 이름인데 ctime이 감시 직전보다 앞선 것도 버린다. ctime은 만듦·고침·이름 바꿈·복사가 새로 하고 앱이 되돌릴 수 없어, Finder 복사처럼 만든 때·고친 때를 옮겨 온 파일도 감시 뒤의 것으로 본다. 나노초가 0인 거친 시각(HFS+·FAT)은 2초를 두고 견준다.
- 뿌리가 지워지거나 옮겨지면(`RootChanged`, 뿌리 볼륨의 `Unmount`) `lost`다. `MustScanSubDirs`·`UserDropped`·`KernelDropped`는 그 감시의 rescan이다.
- `stop`은 thread를 join한 뒤 stream을 queue에서 멈추고(`Stop`·`Invalidate`·`Release`) queue가 그 일을 마치기를 `stop_budget` 안에서 기다린다. 콜백이 닿는 몫은 stream의 `info`가 함께 쥐어, 넘겨도 늦은 콜백이 부서진 감시자를 만지지 않는다.
- 한계: 넘침을 일으킬 test 손잡이가 없다. fseventsd가 사용자 공간에서 쌓아 test 크기의 폭주로는 넘치지 않는다. 네트워크 볼륨은 다른 기계의 변경이 오지 않는다.

### iOS

FSEvents가 iOS SDK에 없어 kqueue(`EVFILT_VNODE`)다. 폴더마다 이름 → 파일 번호 표를 두고 알림이 오면 다시 읽어 견준다. 폴더의 알림에는 안의 파일 내용이 실리지 않으므로 내용을 볼 파일은 따로 열어 걸고, 연 파일의 상한을 넘은 것은 주기마다 견준다. 소스와 자세한 규칙은 [file_watcher_ios.cpp](../src/ios/file_watcher_ios.cpp)다.

### 비공개 helper

- `src/win32/owned_handle.h`의 `owned_handle`은 `CloseHandle`로 닫는 핸들을 쥔다. 감시자는 폴더 핸들, 완료 포트, 여는 thread의 핸들에, `platform_services_win32.cpp`는 파일·잠금·프로세스에 쓴다.
- `src/android/errno_text.h`의 `android::make_errno_error(message)`는 `make_last_error`처럼 글만 만든다(`errno`는 부른 바로 뒤에 읽는다). 감시자는 이 글을 `std::u8string& error`에 쓰고, `platform_result` 래퍼(`errno_failure`)는 `platform_services_android.cpp`에 있다.

## 다른 기능과의 관계

파일을 다시 읽는 기능은 이 API만 쓰고 감시를 따로 짓지 않는다.

- **파일 하나.** `file_watch_scope::file`로 건다. 부모 폴더를 보므로 파일이 지워졌다 다시 생겨도 감시가 이어진다. 파일이 아직 없어도 걸린다.
- **다시 읽을 신호.** 그 파일 이름의 created·modified와, 새 이름이 그 파일인 renamed는 모두 "다시 읽어라"다. 옛 이름이 그 파일인 renamed와 removed는 "지금은 없다"다. rescan도 "다시 읽어라"다.
- **임시 파일 뒤 이름 바꾸기 저장.** `a.json.tmp`에 쓰고 `a.json`으로 바꾸는 저장은 합치기 표대로 `a.json`의 created·modified·renamed 가운데 하나로 온다(덮인 `a.json`의 지움 알림이 먼저 오면 removed+created라 modified다). `file` 감시는 임시 이름을 거르므로 앱은 임시 파일을 보지 않는다. `a.json`의 removed와 created가 따로 오지 않는다.
- **반쯤 쓴 파일.** `modified`는 쓰기 완료가 아니다. 읽다 해석에 실패하면 이전 값을 지키고 다음 묶음을 기다린다. 쓰는 쪽이 luil이면 `replace_file_atomically`를 쓴다.
- **순서.** `add`를 먼저 하고 처음 읽기를 한다.

## 확인

- [file_watch_batch_tests.cpp](../tests/file_watch_batch_tests.cpp)(core): OS를 모르는 몫을 시계 없이 잠근다. 시각은 test가 준다. 합치기 표, 이름 바꿈 짝짓기, `settle`·`max_delay`, `max_changes`를 넘은 rescan, 거절된 묶음의 재전달과 `retried`, 끝 묶음이 하나뿐인 것이다.
- [file_watcher_tests.cpp](../tests/file_watcher_tests.cpp): 실제 폴더와 OS 알림으로 세 범위의 변경, 임시 파일 저장이 한 항목인 것, `lost`, `remove`의 끝 묶음, `stop`이 예산 안에 끝나고 그 뒤 `deliver`가 없는 것을 잠근다.
  - Windows(`luil_tests`)는 버퍼를 줄이는 test 손잡이로 넘침을 일으킨다. 응답 없는 경로는 여는 thread를 막는 손잡이(`set_file_watch_open_hook_for_tests`)로 흉내 낸다. 막힌 열기가 있어도 다른 감시와 `add`가 이어지고, 시한과 `stop`이 그것을 끊고, 끊기지 않는 열기가 남아도 `stop`이 예산 안에 돌아오는지 본다.
  - macOS(`luil_macos_platform_tests`)는 넘침 손잡이가 없어 그 test가 빠지고, 쌓인 표지 아래에서도 고침이 modified로 오는지 본다.
  - iOS의 감시자는 kqueue가 Mac에도 있어 `luil_kqueue_watcher_tests`가 그 소스를 묶어 Mac에서 돌린다. `replace_file_atomically`는 여기서도 보지 않는다.
  - Android는 `file_watcher_android.cpp`가 JVM이 필요 없어 `luil_core_tests`에 묶여 기기 셸에서 돈다. 감시 thread를 `deliver`에 묶어 둔 채 `max_queued_events`보다 많은 이벤트를 쌓아 넘침을 일으킨다. `replace_file_atomically`는 `luil` 쪽이라 여기서는 보지 않는다.
- 데모의 files 페이지([데스크톱](../examples/demo/files_page.cpp), [모바일](../examples/mobile_demo/files_page.cpp))는 `files-watch-state`와 `files-watch-batch` label로 감시 상태와 마지막 묶음을 그린다. [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp)가 묶음 글을 읽는다.
  - 모바일 페이지가 쥔 것은 감시자가 아니라 감시자를 멈추는 함수 하나다. 페이지 소스는 감시자 구현 없이 `luil_core_tests`에 묶이므로, 페이지가 `file_watcher`의 멤버를 직접 부르면 Windows의 core test가 링크되지 않는다. `start_files_watch`가 `files_page.h`의 inline인 것도 같은 이유다.

## 범위 밖

- 폴링 감시(네트워크 공유·공유 저장소 대체).
- 폴더인지 파일인지, 크기, 시각을 싣는 것. 앱이 필요하면 본다.
- 처음 훑기와 폴더 내용 비교(스냅숏 diff).
- 쓰기 완료를 알리는 종류. 두 플랫폼에서 같은 뜻으로 낼 길이 없다.
- 감시 경로 기준 패턴 거르기(glob). 앱이 묶음을 거른다.
- 다른 프로세스·다른 사용자의 감시 공유, 권한 상승이 필요한 폴더.
- 앱 전용 폴더의 경로를 주는 공개 접근자. 앱이 `android_app`에서 읽는다.
