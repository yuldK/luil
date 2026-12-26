# 플랫폼 도구

앱마다 OS API를 직접 불러야 하는 작은 일 여덟이다. 하나하나는 짧지만 바르게 하기는 어렵다. 쓰다 끊긴 설정 파일, 따옴표가 깨진 명령 줄, 해제하지 않은 뮤텍스, 붙들지 않은 thread 핸들 같은 실수가 앱마다 되풀이되기 쉽다. 공개 형식은 [platform_services.h](../include/luil/app/platform_services.h)다.

모든 함수가 `platform_result`를 돌려준다. 상태는 넷이다.

- `ok`;
- `not_found`(대상이 없다, 취소할 I/O가 없다, 또는 그 주소를 열 앱이 없다);
- `unsupported`(이 플랫폼에는 그 일이 없다);
- `failed`(OS가 거절했다. 글이 OS의 이유를 든다).

| 일 | Windows | macOS | iOS | Android |
| --- | --- | --- | --- | --- |
| 원자적 파일 교체 | 같은 폴더의 임시 파일에 write-through로 쓰고 대상의 속성·접근 규칙을 옮긴 뒤 `MoveFileExW(REPLACE_EXISTING \| WRITE_THROUGH)` | 같은 폴더의 임시 파일에 쓰고 `F_FULLFSYNC`(안 되면 `fsync`) 뒤 `rename` | macOS와 같다 | 같은 폴더의 임시 파일에 쓰고 대상의 권한을 옮긴 뒤 `fsync`와 `rename`, 폴더도 `fsync` |
| 단일 인스턴스 | 이름 있는 뮤텍스 `Local\luil-instance:<이름>`. 둘째는 `send_to_primary`로 첫째의 주 창(창 속성 표식)에 인자와 작업 폴더를 `WM_COPYDATA`로 보낸다 | 사용자 임시 폴더의 잠금 파일에 `flock`. 둘째는 `send_to_primary`로 그 옆의 Unix 소켓에 보낸다 | 지원 안 함. `primary()`는 참이고 `send_to_primary`는 `unsupported`다 | 지원 안 함. OS가 앱 하나에 프로세스 하나를 둔다. `primary()`는 참이고 `send_to_primary`는 `unsupported`다 |
| 파일 잠금 | `LockFileEx`(배타, 기다리지 않음) | `flock(LOCK_EX \| LOCK_NB)` | macOS와 같다 | `flock(LOCK_EX \| LOCK_NB)` |
| 파일 관리자에서 보이기 | `SHOpenFolderAndSelectItems`(그 파일을 고른 채로) | `NSWorkspace`의 `activateFileViewerSelectingURLs:`(Finder에서 고른 채로) | 지원 안 함 | 지원 안 함 |
| 외부 프로그램 실행 | `CreateProcessW`(인자를 Windows 규칙으로, 배치 파일이면 `cmd` 규칙으로 따옴표 처리) | `posix_spawnp`(인자 목록 그대로) | 지원 안 함 | 지원 안 함 |
| 주소 열기 | `ShellExecuteExW`(open, 대화 상자 없이 끝날 때까지) | `NSWorkspace`의 `openURL:` | `UIApplication`의 `openURL:`을 주 thread에 넘긴다 | JNI로 `ACTION_VIEW` Intent를 Application context에서 `startActivity` |
| 배경 우선순위 | 지금 thread의 `THREAD_MODE_BACKGROUND_BEGIN`·`END`(CPU·I/O·메모리 우선순위를 함께 내린다) | 지금 thread의 QoS `utility` / 기본 | macOS와 같다 | 지금 thread의 `setpriority` nice 10 / 0 |
| 막힌 동기 I/O 취소 | `CancelSynchronousIo`(지은 thread의 핸들을 붙든다) | 지원 안 함 | 지원 안 함 | 지원 안 함 |

## 원자적 파일 교체

`replace_file_atomically(path, bytes)`가 설정·목록 파일처럼 통째로 다시 쓰는 파일을 맡는다.

- 읽는 쪽은 언제나 옛 파일 전체나 새 파일 전체를 본다. 쓰다 끊기면(전원·강제 종료) 옛 파일이 그대로다.
- 임시 파일은 같은 폴더에 호출마다 새로 만든다. Windows는 `CREATE_NEW`, Apple은 `O_CREAT | O_EXCL`로 열고 Android는 `mkstemp`를 쓴다. 쓰기나 교체에 실패하면 이 호출이 만든 파일만 지운다.
- macOS·iOS: 이름을 바꾸면 새 파일은 임시 파일의 권한을 갖는다. `mkstemp`의 0600 파일을 그대로 놓으면 다른 사용자·도구의 접근과 실행 비트가 저장할 때마다 사라지고, 링크 자리에 놓으면 링크가 보통 파일이 된다. 그래서 다음을 한다.
  - 대상이 심볼릭 링크면 따라가 그 끝의 파일을 바꾼다. 임시 파일도 그 폴더에 만든다. 끊긴 링크는 가리키는 자리에 만들고, 고리는 `failed`다.
  - 바꾸기 전에 대상의 확장 속성과 ACL, 권한(0777), 그룹, 숨김 표시(`UF_HIDDEN`)를 옮긴다. 옮기지 못해도 저장은 한다. 소유자는 바꿀 권한이 없으면 지금 사용자가 되고, 그룹을 옮기지 못하면 그룹 권한을 다른 사용자의 권한까지로 좁힌다.
  - 옮기기 전의 임시 파일은 0600이라, 좁혀 둔 파일의 새 내용이 읽히는 틈이 없다. 새 문서는 0666으로 열어 umask를 따른다.
  - 만든 시각, setuid·setgid·sticky 비트, 하드 링크의 다른 이름은 옮기지 않는다.
  - 대상의 ACL이 삭제를 막으면 이름을 바꾸지 못해 `failed`이고 옛 파일이 그대로 남는다. 옮긴 ACL은 임시 파일의 삭제도 막으므로, 두 플랫폼 모두 임시 파일의 ACL을 걷고 지운다. 걷지 못하면 임시 파일이 남는다.
- Android: 심볼릭 링크와 권한을 macOS·iOS와 같은 까닭으로 지킨다.
  - 링크를 따라가는 규칙(끝의 파일을 바꾸고, 끊긴 링크는 가리키는 자리에 만들고, 고리는 `failed`다)이 같다. 임시 파일을 만들고 `fsync`하는 폴더도 끝의 파일이 든 폴더다.
  - 다 쓴 뒤에 대상의 그룹과 권한(0777)을 옮긴다. 그 앞의 임시 파일은 0600이다. 옮기지 못해도 저장은 하고, 그룹을 옮기지 못하면 그룹 권한을 다른 사용자의 권한까지로 좁힌다.
  - 새 문서는 0600이다. 앱 전용 저장소의 파일은 그 앱만 읽으면 되므로 umask로 넓히지 않는다.
  - 확장 속성, setuid·setgid·sticky 비트, 하드 링크의 다른 이름은 옮기지 않는다.
- 링크를 따라가는 macOS·iOS·Android에서는 다른 사용자가 쓸 수 있는 폴더에 남이 심어 둔 링크가 쓰기를 다른 곳으로 돌릴 수 있다. 파일을 보통으로 열어 쓸 때와 같은 위험이다.
- 한 프로세스에서 같은 문서의 쓰기는 순서대로 끝난다. 두 인자 호출은 도착 순서다. 여러 작업자가 저장하면 `file_save_options`에 문서마다 증가하는 `revision`을 넣는다. 더 최신인 판본이 대기 중이거나 이미 저장됐다면 이전 판본은 실패한다.
- 같은 문서인지는 그 쓰기가 바꾸는 파일의 절대 경로로 가린다. 파일이 생기기 전과 뒤에 같아야 순서와 `revision` 비교가 이어지므로, 상대 경로는 절대 경로로 만들고, 링크를 따라가는 macOS·iOS·Android는 끊긴 링크도 끝까지 따라간 경로를, 링크 자체를 바꾸는 Windows는 링크의 경로를 쓴다. macOS·iOS는 아직 없는 파일의 이름도 디스크처럼 견주도록 파일 이름을 그 폴더의 볼륨이 여는 대로 접는다. APFS에서는 조합형과 분해형을 하나로 보고, 볼륨이 대소문자를 가리지 않으면 대소문자도 접는다. 그 밖의 파일 시스템은 글자마다 규칙이 달라, 대소문자를 가리지 않는 볼륨에서 ASCII만 접는다. 다른 파일을 같은 문서로 보면 멀쩡한 저장이 낡은 판본으로 물리쳐지므로, 규칙을 알 수 없으면 접지 않는다.
  - Windows는 이 경로를 대소문자를 접어(로캘을 타지 않는 서수 비교) 견준다. 바꾸기가 디스크의 이름을 저장에 쓴 대소문자로 바꾸므로, 가려 견주면 같은 문서의 판본 기록이 저장 앞뒤로 갈린다. 쓰기는 앱이 준 이름 그대로 한다.
  - 폴더별로 대소문자를 가리게 한 Windows 폴더에서는 이름이 대소문자만 다른 두 문서가 한 줄로 서고 `revision`도 함께 비교된다.
- `automatic = true`인 연속 저장은 아직 쓰기 전인 마지막 요청과 합치고 결과를 함께 받는다. 수동 저장과 이미 쓰고 있는 내용은 바꾸지 않는다. 번호를 쓰는 앱은 문서를 닫을 때 남은 작업이 끝난 뒤 `reset_file_save_revision(path)`으로 기록을 지운다. 다른 프로세스의 쓰기 순서는 조정하지 않는다.
- write-through는 디스크 캐시를 지나 쓰는 것까지다. 장치 자체의 쓰기 캐시는 OS의 정책을 따른다.
- Windows: 임시 파일의 이름을 바꾸면 새 파일은 임시 파일의 속성과 접근 규칙을 갖는다. 사용자가 숨겨 둔 설정 파일이 저장할 때마다 드러나고 따로 준 권한이 사라지므로, 바꾸기 전에 대상의 것을 임시 파일에 옮긴다.
  - 옮기는 것은 속성(숨김·시스템·보관·색인 제외), 생성 시각, 따로 준 접근 규칙(명시 ACE)과 상속을 끊은 표시다. 물려받은 규칙은 같은 폴더의 임시 파일이 똑같이 물려받는다. 옮기지 못해도 저장은 한다.
  - 접근 규칙은 내용을 쓰기 전에, 임시 파일을 아무와도 나누지 않는 핸들로 쥔 동안 옮긴다. 좁혀 둔 파일의 새 내용이 폴더의 규칙으로 읽히는 틈을 두지 않으려는 것이다.
  - 옮긴 규칙이 지우기를 주지 않고 폴더도 자식 지우기를 주지 않으면 임시 파일을 이름으로 지울 수 없어, 쓰기·비우기에 실패한 임시 파일은 쥔 핸들로 지운다. 그런 규칙에서는 이름 바꾸기도 거절되어 저장이 `failed`이고 옛 파일이 그대로 남는다. 그때는 핸들을 이미 닫은 뒤라, 임시 파일의 접근 규칙을 소유자에게 지우기만 주는 것으로 통째로 바꾸고 지운다. 규칙을 더하지 않고 바꾸는 것은 지우기를 거부하는 규칙이 더한 허용 규칙을 이기기 때문이다. 대상의 소유자 권한 규칙(OWNER RIGHTS)이 소유자의 규칙 바꾸기(`WRITE_DAC`)를 뺐으면 규칙을 바꾸지 못해 임시 파일이 남는다.
  - 이름 바꾸기로 지킬 수 없는 것은 옮기지 않는다: 소유자(새 파일을 만든 계정), 대체 데이터 스트림, 압축·암호화 지정.
  - 이 셋까지 남기는 `ReplaceFileW`는 쓰지 않는다. 바꾸는 사이에 대상 이름이 없는 틈이 있어, 읽는 쪽이 옛 파일이나 새 파일을 본다는 첫 약속이 깨진다.
  - 대상이 심볼릭 링크면 따라가지 않는다. 링크 자체를 새 파일로 바꾸고 끝의 파일은 옛 내용 그대로 남는다. 옮기는 속성과 생성 시각도 끝의 파일이 아니라 링크의 것이다. 링크를 지켜야 하는 앱은 끝의 경로를 풀어서 넘긴다.
- Windows: 백신·색인기가 `FILE_SHARE_DELETE` 없이 대상을 잠깐 열면 이름 바꾸기가 공유 위반이나 접근 거부로 실패한다. 310 ms 안에서 여섯 번까지 시도한다. 저장은 UI thread에서도 부를 수 있어 더 오래 기다리지 않는다. 읽기 전용 대상은 바로 `failed`다.
- 폴더가 없으면 `failed`다. 만들지 않는다. 어디에 만들지는 앱이 안다.

```cpp
const auto result = luil::replace_file_atomically(path, bytes, { .revision = version, .automatic = true });
```

## macOS에서 기다리지 않는 실행

`launch_program`에서 `wait = false`이면 이 함수가 시작한 자식마다 프로세스 종료 알림(dispatch source)을 건다. 자식이 끝났을 때만 깨어나 그 자식의 종료 상태를 회수한다. `wait = true`인 호출은 해당 자식의 종료 코드를 직접 받는다. 앱 종료를 이유로 다른 프로그램을 강제 종료하지 않는다.

## 단일 인스턴스·파일 잠금

`single_instance`와 `file_lock`은 객체가 사는 동안 쥐고, 없어질 때 놓는다. 프로세스가 죽어도 OS가 놓는다.

- `single_instance { u8"my-app" }.primary()`가 첫 인스턴스인지 답한다. 두 번째 인스턴스는 대개 첫 인스턴스에 창을 앞으로 세우라고 알리고 끝낸다. 그 알리는 길은 `send_to_primary`가 낸다. 인자와 작업 폴더를 보내고, 첫째는 `window_delegate::on_instance_arguments`로 받으며, 앞으로 세우는 권한도 둘째가 넘긴다. 이름은 `name()`이 돌려준다. 형식과 규칙은 [둘째 인스턴스의 인자 넘기기](single-instance-args-design.md)다.
- 뮤텍스는 `Local\` 이름 공간이다. 같은 사용자 세션 안에서만 하나다. 빠른 사용자 전환으로 다른 세션에서 띄운 것은 따로다.
- macOS는 사용자 임시 폴더의 잠금 파일에 건 `flock`이고, 인자는 그 옆의 Unix 소켓으로 간다. 받는 자리는 macOS host가 연다([macOS](single-instance-args-design.md#macos)).
- `file_lock`은 파일 하나를 배타적으로 잠근다. 파일이 없으면 만든다. 이미 잠겨 있으면 기다리지 않고 `locked()`가 거짓이다. 같은 프로세스의 두 객체도 서로 막는다.

## 파일 관리자·외부 프로그램

- `reveal_in_file_manager(path)`는 탐색기 창을 열고 그 파일을 고른 채로 둔다. 폴더를 주면 그 폴더를 고른다. 없는 경로는 `not_found`다. 부르는 thread에서 COM을 apartment로 연다(이미 열려 있으면 그대로 쓴다).
- `launch_program(program, arguments, options)`은 인자 목록을 Windows의 명령 줄 규칙(따옴표 안의 백슬래시와 따옴표)으로 이어 넘긴다. 앱이 이어 붙인 명령 줄이 빈칸·따옴표 든 경로에서 깨지지 않게 하려는 것이다. `options`는 셋이다.
  - `working_directory`;
  - `show_window`(거짓이면 콘솔 창을 띄우지 않는다);
  - `wait`(참이면 끝날 때까지 기다려 `exit_code`를 싣는다).
- macOS는 `posix_spawnp`에 인자 목록을 그대로 넘긴다. 명령 줄을 이어 짓지 않는다. 폴더를 적지 않은 이름은 `PATH`에서 찾고 `show_window`는 읽지 않는다. 아래의 찾는 규칙과 배치 파일 인용은 Windows의 것이다.

### Windows에서 무엇을 띄우는가

폴더 구분자도 드라이브 표시도 없는 이름은 실행 파일의 폴더, 시스템 폴더, Windows 폴더, `PATH`의 절대 경로에서 차례로 찾아 그 경로로 띄운다. 확장자가 없으면 `.exe`만 붙인다. `CreateProcessW`의 기본 순서는 부른 프로세스의 **지금 폴더**를 시스템 폴더보다 먼저 본다. 파일 연결이나 파일 대화 상자로 지금 폴더가 문서 폴더가 된 앱이 `git`을 띄우면 문서 옆에 놓인 `git.exe`가 대신 돈다. 그래서 지금 폴더와 `PATH`의 상대 칸(`.`, 빈 칸)은 보지 않는다. 지금 폴더의 파일은 `.\tool.exe`처럼 폴더를 적는다. 폴더를 적은 경로는 적은 대로 띄운다(상대 경로는 부른 프로세스의 지금 폴더 기준이다).

### 배치 파일의 인용

`.bat`·`.cmd`는 OS가 `cmd.exe`로 돌린다. `cmd`는 `CommandLineToArgvW`의 규칙을 모른다. 빈칸 없는 `a&calc`는 두 명령이 되고, `\"`는 따옴표를 닫는 것으로 읽혀 그 뒤의 메타문자가 따옴표 밖으로 나온다. 배치 파일을 거절하면 빌드 도구·설치 스크립트처럼 배치로 배포되는 도구를 띄울 길이 없어지므로, `cmd`의 규칙으로 명령 줄을 따로 짓는다.

- 대상이 배치 파일인지는 `GetFullPathNameW`로 다듬은 경로의 확장자로 본다. OS가 끝의 점·빈칸을 떼고 열기 때문이다.
- `cmd.exe`는 시스템 폴더의 것을 절대 경로로 띄운다. 스크립트도 절대 경로로 넘긴다.
- 명령 줄은 `cmd.exe /e:ON /v:OFF /d /s /c ""스크립트" 인자…"`다. `/d`는 레지스트리의 AutoRun을, `/v:OFF`는 `!` 확장을 끈다.
- 영문자·숫자와 `#$*+-./:?@\_`만으로 된 인자 말고는 따옴표로 감싸고, 안의 따옴표는 `""`로 겹친다.
- `%`는 따옴표 안에서도 펼쳐진다. `%` 자리에 `%%cd:~,%`를 쓴다. `%cd:~,%`는 길이 0인 조각이라 사라지고 `%` 하나만 남는다(`/e:ON`이 필요하다).
- 줄 바꿈이 든 인자는 `cmd`가 거기서 명령을 끊으므로 `failed`다. `cmd`의 명령 줄 상한 8191자를 넘어도 `failed`다.

막는 것은 `cmd`가 명령 줄을 읽는 한 번이다. 스크립트가 받은 값을 다시 해석하는 것은 스크립트의 몫이다. `%~1`로 따옴표를 벗겨 그대로 쓰거나, `call`로 한 번 더 펼치거나, 지연 확장을 켜면 값이 다시 읽힌다.

## 주소 열기

`open_url(url, options)`는 기본 브라우저·메일 앱으로 주소를 연다. 텍스트 칸의 하이퍼링크를 누르는 길이다.

### 허용 목록을 둔 이유

이 함수에 오는 주소는 대개 앱이 만든 것이 아니라 문서·채팅·웹 응답 같은 **글 안에 적힌 것**이다. 누르는 사람은 링크의 겉글만 보고, 주소는 남이 정한다. OS의 "열기"는 scheme에 따라 하는 일이 크게 다르다.

- `file:`과 경로(`C:\...\a.exe`)는 실행 파일을 띄운다. scheme이 없는 글도 Windows가 경로로 읽는다.
- `javascript:`·`vbscript:`나 앱이 등록한 사용자 scheme은 그 처리기에게 무엇이든 넘긴다.

그래서 연결 고리 쪽에서 막는다. `open_url_options::schemes`(기본 `http`·`https`·`mailto`)에 든 scheme만 연다. 앱이 자기 scheme을 열어야 하면 목록을 바꿔 넘긴다. 빈 목록은 아무것도 열지 않는다.

`url_scheme_allowed(url, schemes)`가 그 판정이고, 따로 불러 링크를 그릴지 정하는 데도 쓴다.

- scheme은 RFC 3986대로 읽는다: 알파벳 하나, 그 뒤 알파벳·숫자·`+`·`-`·`.`, 그리고 `:`. 대소문자를 가리지 않는다(목록 쪽도).
- scheme이 없거나 깨졌으면, `:` 뒤가 비었으면 거짓이다. `example.com/a:b`는 `/`가 먼저 나와 scheme이 없다.
- 제어 문자(C0·DEL·C1)가 섞이면 거짓이다. 브라우저와 OS는 이런 글자를 걸러 읽어 ` javascript:`·`java\tscript:`가 되살아난다. 고쳐 읽지 않고 막는다.
- 빈칸·`"`·`<`·`>`·백틱이 어디든 있으면 거짓이다. 모두 URI에 그대로 올 수 없는 글자다. Windows에 등록된 처리기의 명령 줄은 보통 `"처리기.exe" "%1"` 꼴이고 셸은 주소를 이스케이프하지 않고 끼운다. 주소 속 따옴표가 그 인용을 닫으면 뒤의 글이 처리기의 별도 인자(스위치)가 된다. HTML의 `&quot;`나 마크다운의 `<…>` 목적지로 그런 주소가 들어올 수 있다. 빈칸이나 따옴표를 실어야 하는 앱은 percent-encode해 넘긴다. 라이브러리가 대신 바꾸지 않는 것은 위와 같이 고쳐 읽지 않기 위해서다.

허용되지 않은 주소는 열지 않고 `failed`다. 열 앱이 없으면 `not_found`다. iOS만 뒤의 것을 지키지 못한다([아래](#macosios)).

### Windows

`ShellExecuteExW`에 `open` 동사와 주소를 넘긴다.

- `SEE_MASK_NOASYNC`: 메시지 루프가 없거나 곧 끝날 thread에서 불러도 넘기기가 끝난 뒤 돌아온다.
- `SEE_MASK_FLAG_NO_UI`: 처리기가 없을 때 shell의 대화 상자 대신 `ERROR_NO_ASSOCIATION`을 받아 `not_found`로 답한다.
- scheme 처리기가 COM으로 서는 shell 확장일 수 있어, 부르는 thread에서 COM을 apartment로 연다(문서의 권고다. 이미 열려 있으면 그대로 쓴다).

### macOS·iOS

macOS는 `NSWorkspace openURL:`이 열었는지를 바로 답해, 거짓이면 `not_found`다.

iOS는 `UIApplication openURL:options:completionHandler:`를 주 thread에 넘긴다. 열었는지는 뒤늦게 completion handler로 오고, 열 앱이 있는지 미리 묻는 `canOpenURL:`은 앱의 Info.plist에 적어 둔 scheme만 답한다. `open_url`은 어느 thread에서나 부르고 바로 돌아오므로 결과를 기다리지 않는다. 그래서 `ok`는 시스템에 넘겼다는 뜻이고 `not_found`가 없다. 열지 못하면 표준 오류에 scheme만 남긴다(주소에는 사용자의 값이 담길 수 있다).

### Android

JNI로 `new Intent(Intent.ACTION_VIEW, Uri.parse(url))`을 짓고 `FLAG_ACTIVITY_NEW_TASK`와 `CATEGORY_BROWSABLE`을 달아 `Context.startActivity`를 부른다. Java 파일은 없다.

- Context는 Activity가 아니라 **Application**이다. GameActivity가 메인 thread에서 부르는 생성 함수(`main_thread.cpp`가 링크로 먼저 받는 자리)에서 `getApplicationContext()`의 전역 참조를 한 번 쥔다. Activity는 회전·종료로 지고 다시 서지만 Application은 프로세스와 함께 살아 참조가 낡지 않는다. Application context에서 띄우려면 새 task가 있어야 해서 `FLAG_ACTIVITY_NEW_TASK`를 단다.
- `CATEGORY_BROWSABLE`은 브라우저가 링크를 열 때 다는 것과 같다. 링크로 불려도 안전하다고 밝힌 앱만 받는다. 메일 앱도 브라우저의 `mailto:` 링크를 받으려 이것을 밝힌다.
- **부른 thread에서 바로** 띄운다(`jni_thread_scope`로 붙인다). `startActivity`는 system server로 가는 binder 호출이라 어느 thread에서나 된다. 메인 thread로 넘기지 않은 이유는 둘이다.
  - 넘기면 답을 돌려줄 수 없다;
  - 기다리면 UI thread와 메인 thread가 서로 막힐 수 있다. glue가 수명 주기 전환에서 메인 thread를 세우고 UI thread를 기다린다.
- 처리할 앱이 없으면 `startActivity`가 그 자리에서 `ActivityNotFoundException`을 던진다. 예외를 거두고 `not_found`로 답한다. 그 밖의 예외는 `failed`다.

### 한계

- Windows는 처리기에게 넘긴 데까지가 답이다. 브라우저가 페이지를 실제로 열었는지는 모른다. `SEE_MASK_NOASYNC` 때문에 넘기는 동안 부른 thread가 잠깐 멈춘다.
- Android 10부터 **앞에 보이지 않는 앱**이 Activity를 띄우면 OS가 예외 없이 조용히 막는다. 이때도 `ok`다. 사용자가 링크를 누른 순간처럼 앱이 앞에 있을 때 부른다.
- Android에서 Application context는 luil이 `GameActivity_onCreate`를 받을 때 쥔다. luil 밖에서 GameActivity를 링크했으면 없어서 `failed`다.
- 주소 자체(도메인·경로)는 보지 않는다. 피싱 도메인을 걸러 주지 않는다. 그것은 링크를 보여 주는 쪽(표시 글과 실제 주소를 함께 보이기)의 일이다.

## 배경 우선순위·I/O 취소

- `set_background_priority(true)`는 **부른 thread**를 배경으로 내린다(색인 작성·섬네일 짓기). 같은 thread에서 `false`로 되돌린다. 다른 thread를 내리는 길은 두지 않았다. Windows의 배경 모드가 자기 thread만 받는다.
- `blocking_io_canceller`는 지은 thread를 붙든다. 다른 thread에서 `cancel()`을 부르면 그 thread가 막혀 있는 동기 I/O(파일·파이프 읽기, 느린 네트워크 공유)를 끊는다. 막힌 I/O가 없으면 `not_found`다. 끊긴 쪽은 `ERROR_OPERATION_ABORTED`를 받는다. 취소는 한 번뿐이다. 다음 I/O가 다시 막히면 다시 부른다. Windows만의 일이고 다른 플랫폼에서는 `unsupported`다.

## 플랫폼에 없는 것

공개 API는 모든 플랫폼에 같이 있고, 플랫폼 층에서만 갈린다. 그 플랫폼에 없는 일은 `unsupported`로 답한다.

- 단일 인스턴스(Android·iOS): OS가 앱마다 프로세스를 하나로 묶는다. `primary()`는 늘 참이고 `status()`와 `send_to_primary`는 `unsupported`다(`primary()`가 참이어도 `not_found`보다 `unsupported`가 먼저다). 둘째 프로세스가 생기지 않는다(Android에서 앱을 다시 여는 요청은 Activity의 Intent로 온다). 두 host는 `app_delegate`만 부르므로 인자를 받는 훅(`window_delegate`)도 쓰이지 않는다([이유](single-instance-args-design.md)).
- 파일 관리자·외부 프로그램(Android·iOS): Android의 다른 앱은 프로세스가 아니라 Intent로 열리고, iOS의 샌드박스는 다른 프로세스를 띄우지 못하게 한다. 파일을 고른 채로 보여 주는 공통 파일 관리자도 없다. 주소는 예외라 `open_url`이 연다(Android는 Java 코드 없이 JNI로 `ACTION_VIEW`를 띄우고, iOS는 `UIApplication`에 넘긴다).
- 막힌 I/O 취소(Android·macOS·iOS): 같은 일을 하는 시스템 호출이 없다. 신호로 끊는 길은 앱의 다른 시스템 호출까지 흔들어 넣지 않는다.

## 검증

- `tests/platform_services_tests.cpp`(Windows):
  - 원자적 교체의 내용과 남은 임시 파일, 없는 폴더, 잠깐 쥔 대상의 다시 시도와 끝내 쥔 대상·읽기 전용 대상의 실패, 속성·생성 시각·접근 규칙의 보존, 바꾸는 동안 읽는 쪽이 파일을 놓치지 않는 것;
  - 단일 인스턴스 둘과 놓은 뒤의 첫째, 파일 잠금 둘;
  - 단일 인스턴스의 `name()`과 `send_to_primary`: 별도 thread의 시험 창이 받은 목록·작업 폴더·표지, 앱의 FALSE 답, 응답 없음의 시한, 입력 위반, 표식 없는 창, 241 코드 단위 경계(운반 형식은 `tests/instance_message_tests.cpp`, 첫째 쪽 받기는 `tests/win32_window_tests.cpp`);
  - 명령 줄 따옴표 규칙, `cmd /c exit 3`의 종료 코드(창 없이);
  - 배치 파일의 판정과 `cmd` 명령 줄(명령 줄을 짓는 함수만 본다. 배치 파일을 띄우지 않는다), `PATH` 칸 거르기와 이름 찾기, 지금 폴더에 놓은 파일을 맨 이름으로 띄우지 않는 것;
  - 없는 경로의 보이기(탐색기를 열지 않는 갈래만);
  - `url_scheme_allowed` 표(허용·대소문자·`javascript:`·`file:`·경로·scheme 없음·빈칸·따옴표·제어 문자·사용자 지정 목록·빈 목록), 막힌 주소의 `open_url`이 열지 않고 `failed`인 것(허용된 주소를 실제로 여는 갈래는 브라우저가 떠서 보지 않는다);
  - 배경 우선순위 왕복, 파이프 읽기에 막힌 thread의 취소와 막힌 것이 없을 때의 `not_found`.
- `tests/macos_atomic_file_tests.cpp`(macOS, `luil_macos_platform_tests`): 원자적 교체가 권한과 확장 속성을 지키는 것, 새 문서가 umask를 따르는 것, 심볼릭 링크(끊긴 것 포함)를 따라가 링크가 남는 것. 삭제를 막는 ACL이 걸린 대상의 저장이 임시 파일을 남기지 않는 것. ACL·그룹·숨김 표시가 옮겨지는지는 보지 않는다.
- `tests/android_jni_order_tests.cpp`(Android 기기 test): `open_url`의 JNI 호출이 어느 지점에서 실패해도 예외가 남지 않는 것, 여는 앱이 없으면 `not_found`인 것. 나머지 Android 구현을 보는 test는 없다.
- 데모:
  - 창 배치 저장이 `replace_file_atomically`를 쓴다;
  - 데모가 시작할 때 `single_instance`를 쥐고, 둘째 인스턴스면 제목에 그 사실을 적는다;
  - `--send-to-first`를 단 둘째는 나머지 인자를 첫째에 보내고 끝낸다. 첫째의 "창" 페이지가 받은 인자와 작업 폴더를 label로 보인다;
  - "창" 페이지에 "탐색기에서 실행 파일 보기"·"메모장 열기" 단추가 있다.
