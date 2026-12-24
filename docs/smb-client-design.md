# SMB client

`luil::net::smb_client`는 Android·iOS 앱이 같은 네트워크의 NAS나 Windows 공유를 SMB로 읽게 하는 client다. 공개 API는
[`include/luil/net/smb_client.h`](../include/luil/net/smb_client.h)에 있다.

## 어디서 서나

| 구성 | `create` | 전송 |
| --- | --- | --- |
| Android, `LUIL_ENABLE_SMB=ON` | client를 만든다 | libsmb2 (`libsmb2.so`, LGPL-2.1) |
| Android, 기본(끔) | nullptr, "지원 안 함" | 없음 |
| iOS, `LUIL_ENABLE_SMB=ON` | client를 만든다 | libsmb2 (`libsmb2.framework`, LGPL-2.1) |
| iOS, 기본(끔) | nullptr, "지원 안 함" | 없음 |
| Windows, macOS | nullptr, "지원 안 함" | 운영체제의 SMB를 쓴다 |

Android의 문서 선택기(SAF)는 결과를 받으려면 Java가 있어야 해서 두지 않았다. 사용자가 고른 폴더 대신 앱이 서버와
공유를 알고 SMB로 붙는 길이 이것이다. iOS도 같은 공개 API와 동작(시간 상한·취소·연결 다시 쓰기·오류 갈래)이고, 다른 것은
[iOS](#ios)에 모았다. Windows·macOS에서는 쓸 일이 없어 libsmb2를 싣지 않는다. 의존과 고지는
[빌드 체계](concepts/build-system.md)와 [소비자 계약](concepts/consumer-contract.md#smb)에 있다.

## 계약

[`http_client`](http-client-design.md)와 같은 모양이다.

- **표와 답.** `send`가 받은 요청마다 0이 아닌 표 하나와 답 하나가 온다. 0은 받지 않은 것이고 답도 없다 — 규칙에
  맞지 않는 요청, 정지한 client, `max_in_flight` 포화다. 포화는 숨은 줄 없이 바로 거절한다.
- **배달.** 답은 client의 배달 thread 하나에서 차례로 `deliver`에 간다. 안에서 `send`·`cancel`을 불러도 되고
  `stop`은 부르지 않는다. 앱은 `app_host::post_app_message_holding(message, {})`으로 넘긴다
  ([까닭](http-client-design.md#delivery-thread)).
- **취소와 정지.** `cancel`은 그 요청의 답을 `cancelled`로 하나 낸다. `stop`은 받기를 닫고 진행 중인 요청을 끊고,
  돌아온 뒤에는 `deliver`를 부르지 않는다. `stop_budget`(기본 1초) 안에 worker가 끝나지 않으면 기다리지 않는다 —
  남은 worker는 공유 상태를 쥐고 있어 안전하게 끝나고 그 답은 버린다. 여러 thread가 겹쳐 부르면 차례로 서서, 뒤에 온
  호출도 배달 thread가 끝난 뒤에 돌아온다 — "돌아온 뒤에는 `deliver`가 없다"를 부른 thread마다 믿을 수 있어야 한다.
- **시간 상한.** `timeout`(기본 30초)은 [이름 풀기](#이름-풀기)와 연결부터 답까지다. 연결을 기다린 시간과 한 번의
  재시도도 그 안이다. 넘기면 `timed_out`이다.

## 연결 다시 쓰기

요청이 끝난 연결(로그온·공유 연결까지 마친 libsmb2 문맥)을 닫지 않고 잠시 쉬게 두었다가, 같은 열쇠의 다음 요청에
다시 쓴다. 큰 파일을 구간으로 나눠 읽거나 폴더를 차례로 열거할 때 요청마다 붙던 TCP 연결과 NTLM 로그온 왕복이 빠진다.

- **열쇠.** 서버(호스트와 포트)·공유·도메인·사용자·암호·암호화 요구·[서명 요구](#서명)다. 하나라도 다르면 다른 연결이다. 서버는 ASCII
  대소문자를 접고 기본 포트(`:445`)를 뗀 꼴로 견준다. 공유·도메인·사용자는 그대로 견준다 — 대소문자를 접으면 규칙이 다른
  서버에서 다른 계정의 연결을 다시 쓸 수 있다. 비운 사용자는 `guest`와 같다.
- **쉬는 시간.** `idle_timeout`(기본 30초)이 지나면 닫는다. 배달 thread가 다음으로 지날 때까지만 잠들었다 닫는다.
  0이면 다시 쓰지 않는다 — 요청마다 열고 공유를 놓고 닫는다 (다시 쓰기 전과 같다).
- **서버당 상한.** `max_connections_per_server`(기본 4)는 서버 하나에 동시에 두는 연결(쓰는 중·쉬는 중·여는 중)의 수다.
  다른 열쇠의 요청이 오면 그 서버의 가장 오래 쉰 연결을 닫아 자리를 내고, 모두 쓰는 중이면 하나가 돌아올 때까지
  기다린다 (그 시간도 `timeout`에 든다). 기본값이 기본 `max_in_flight`와 같아 줄이지 않으면 기다릴 일이 없다.
- **다시 쓸 연결.** 깨끗하게 끝난 연결만 쉬게 둔다: 성공했거나, 연결 뒤에 서버가 "없음"·"거부"로 답했다. 취소·정지·시간
  상한·전송 실패로 끝난 연결과, 읽던 파일을 닫지 못한 연결은 상태를 알 수 없어 버린다.
- **끊긴 연결.** 쉬던 연결을 꺼낼 때 소켓을 한 번 들여다본다 — 그동안 서버가 닫았으면(읽을 것이 왔는데 libsmb2가 처리하지
  못한다) 버리고 같은 자리에 새로 연다. 쓰다가 끊기면(전송 실패, 서버가 세션·트리를 잃었다는 NT 상태) 그 요청을 새 연결로
  **한 번만** 다시 한다 (`smb_connection_lost`). 그래도 실패하면 그 오류로 답한다. 로그온 실패·접근 거부·없는 경로는
  서버가 답한 실패라 다시 하지 않는다.
- **진단.** 답의 `connection`이 `opened`(새로 열었다 — 열지 못한 시도도 여기다)·`reused`(쉬던 연결)·`reopened`(쉬던
  연결이 끊겨 새로 열었다)·`none`(연결을 빌리기 전에 끝났다)이다.
- **비우기.** 서버당 상한 때문에 비우는 쉬는 연결과 쉬는 시간이 지난 연결은 공유를 놓지 않고 바로 닫는다 (소켓을 닫으면
  서버가 세션을 거둔다). 공유를 놓아 보는 것은 다시 쓰지 않을 연결을 요청이 끝난 그 자리에서 돌려줄 때뿐이다.
- **닫기.** `close_idle()`은 쉬는 연결을 모두 닫고, 쓰는 중인 연결은 그 요청이 끝나면 닫는다. 앱이 뒤로 가거나 네트워크가
  바뀔 때 부른다 (mobile demo는 `app_lifecycle::background`에서 부른다). `stop()`은 쉬는 연결까지 모두 닫고
  `stop_budget`을 지킨다 — 상한을 넘겨 남은 worker의 연결은 그 worker가 끝날 때 닫는다.
- **암호.** 열쇠는 암호를 견주기에만 쓰고 오류 글·logcat에 적지 않는다. 열쇠가 사라질 때 그 자리를 지운다 (사본까지
  지운다고 보장하지는 않는다 — 요청 값과 libsmb2의 문맥도 암호를 든다).

## 요청

| 갈래 | 하는 일 | 답 |
| --- | --- | --- |
| `list` | 폴더의 항목 ([경로처럼 읽히는 이름](#서버가-준-이름)은 뺌) | `entries`: 이름, 폴더 여부, 크기, 수정 시각 |
| `stat` | 항목 하나의 상태 | `entry` (이름은 경로의 마지막 조각) |
| `read` | 파일의 `offset`부터 `length`까지 | `data` (파일 끝이면 짧다) |
| `shares` | 서버의 공유 목록 (srvsvc `NetShareEnumAll`, 수준 1) | `shares`: 이름, 종류, 관리용·임시 여부, 설명, 종류 값 그대로 |

- **서버.** IP 주소나 DNS 이름에 포트를 붙일 수 있다 (`192.168.0.10`, `nas.example:4445`, `[fe80::1]:445`). 기본 포트는
  445다. `.local` 이름은 client가 먼저 같은 네트워크에 물어 푼다 ([아래](#local-이름)).
- **계정.** 사용자 이름이 비면 `guest`로 붙는다. NTLM만 쓴다 (Kerberos는 넣지 않았다). 서명은 [`signing`](#서명)이 정하고,
  `encrypt`를 켜면 SMB3 암호화를 요구한다 — 서버가 못 하면 연결이 실패하고, 암호가 비었으면 [연결하지 않는다](#서명). 협상은
  SMB 2.0.2부터 3.1.1까지 제안하고, `encrypt`를 켜면 [3.0부터만](#서명) 제안한다 (SMB1은 없다).
- **경로.** 공유 안의 경로를 `/`로 나눈다. 앞뒤와 겹친 `/`는 다듬는다. 비면 공유의 맨 위다.
- **읽기.** 길이는 1 이상 `max_read_bytes`(기본 16 MiB) 이하다. 큰 파일은 구간으로 나눠 읽는다. 서버의 최대 읽기
  크기보다 크면 안에서 여러 번에 나눠 받는다.
- **거절.** 서버·공유가 비었거나 공백·`/`·`\`·제어 문자가 있으면, 공유 이름이 80자를 넘으면, 경로에 `\`나 제어 문자가
  있으면, 읽기 길이가 범위 밖이면 `send`가 거절한다 (`check_smb_request`). 공유 목록은 공유·경로를 보지 않는다.

### 서명

`smb_location::signing`의 기본(`automatic`)은 계정이 있으면 서명을 요구한다. 계정은 비지 않은 사용자 이름과 암호가 모두 있고
사용자가 `guest`가 아닌 것이다. guest와 익명(암호가 빈 로그온)은 서명 열쇠가 없어 서버를 따른다. `required`는 늘 요구하고
(계정이 없으면 연결하지 않는다), `follow_server`는 서버가 요구할 때만 서명한다.

요구하는 연결은 다음과 같이 선다.

- 협상에서 서명 필수를 알리고 요청에 서명한다. libsmb2는 둘을 따로 정해서 `smb2_set_security_mode`와 `smb2_set_sign`을 함께
  부른다. 서명을 요구받은 서버는 서명 없는 요청을 거절하고 답에 서명한다.
- 서명을 못 한다고 알린 서버는 `signing_failed`로 끝난다. 그런 옛 서버에는 `follow_server`로 붙는다.
- 계정이 없는 요청은 연결하지 않고 `signing_failed`로 답한다 (`smb_keyless_refusal`). libsmb2도 열쇠 없는 로그온을 거절하지만
  서명할 때만 보므로, 암호화를 켜든 말든 같게 client가 먼저 거른다.
- 서명 표시가 있는 답은 libsmb2가 검증하고, 틀리면 연결이 실패한다.
- 암호화하는 연결은 요청에 서명하는 대신 요청을 암호화한다. `encrypt`를 켰거나 서버가 세션의 암호화를 요구하면 libsmb2가
  서명을 끈다. SMB3의 암호화가 변조도 함께 막기 때문이고, 패킷에 서명 표시가 없는 것이 맞다. `encrypt`를 켜도 서명을 못 한다고
  알린 서버와 계정이 없는 요청은 그대로 거절한다.
- 서버가 계정을 받고 세션만 guest로 낮춘 것은 거절하지 못한다. 그 표시는 로그온의 답에 있는데 libsmb2의 공개 API로는 읽을 수
  없고, libsmb2는 암호에서 지은 열쇠가 있으면 열쇠가 있다고 본다.

`encrypt`는 서명을 요구하지 않아도 암호가 있어야 한다. 암호가 빈 로그온의 세션 열쇠는 모두 0이고, libsmb2는 거기서 지은 열쇠로
요청을 암호화해 보낸다. 그 열쇠는 패킷을 본 누구나 지을 수 있어 앱이 요구한 암호화가 아니다. 그런 요청은 연결하지 않고
`invalid_request`로 답한다 (서명도 요구하면 `signing_failed`). `send`가 거절하지 않고 답으로 알리는 것은 갈래를 앱에 전하기
위해서다 — 받지 않은 요청에는 글만 남는다.

`encrypt`를 켠 연결은 SMB 3.x만 제안한다 (`smb2_set_version`). 2.x에는 암호화가 없는데, libsmb2는 2.x로 협상되면 암호화 열쇠를
짓지 않은 채(모두 0) 요청을 암호화해 보낸다. 제안만으로는 모자란다 — libsmb2는 상대가 제안에 없는 2.x를 골라도 받아들이므로,
경로에 낀 상대가 그렇게 답하면 요청을 읽을 수 있다. 그래서 협상의 답을 읽자마자 고른 dialect를 보고(`smb_dialect_refusal`),
2.x면 암호화할 첫 요청(공유 연결)이 나가기 전에 연결을 버린다. 암호화를 하지 못하는 서버의 답은 이렇게 온다.

| 서버 | 끝나는 자리 | 답 |
| --- | --- | --- |
| 2.x까지만 한다 | 겹치는 dialect가 없어 서버가 협상을 거절한다 (`STATUS_NOT_SUPPORTED`) | `cannot_connect` (`-EINVAL`) |
| 제안에 없는 2.x를 고른다 | client가 연결을 버린다 | `cannot_connect` (0) |
| 3.0·3.0.2이고 암호화를 못 한다고 알린다 | libsmb2가 협상 뒤에 그만둔다 | `cannot_connect` (`-ENOMEM`) |

3.1.1에서는 libsmb2가 서버의 암호화 지원을 보지 않고 로그온의 열쇠로 암호화해 보낸다. 받지 못하는 서버라면 공유 연결이 실패한다.

**답을 바꾸는 상대를 막지는 못한다.** libsmb2(6.2)는 서명 표시가 없는 답을 검증 없이 받는다. 경로에 낀 상대가 답의 내용을
바꾸고 표시를 지우면 client는 알 수 없다. 서버가 계정을 guest로 낮춰 서명하지 않는 답을 보내도 받는다. 암호화를 켠 연결도
암호화되지 않은 답을 받으므로, 지금은 어느 설정도 받은 파일과 목록의 무결성을 보장하지 않는다. submodule은 고치지 않고,
libsmb2의 비공개 구조를 읽어 메우지도 않는다 — `libsmb2.so`는 사용자가 바꿔 끼울 수 있어야 하는 파일이다.

요구 여부는 [연결의 열쇠](#연결-다시-쓰기)에 든다. 요구하지 않고 연 연결을 요구하는 요청에 빌려주지 않는다.

### 서버가 준 이름

항목·공유·서버의 이름은 서버(또는 경로에 낀 상대)가 정한 글이다. 앱이 `저장 폴더 / entry.name`으로 경로를 지으면 `../`가 든
이름 하나가 폴더 밖에 쓴다. 그래서 client는 빈 이름, `.`·`..`, 경로 구분자(`/`·`\`)나 제어 문자가 든 항목과 공유를 답에서
뺀다 (`smb_safe_name`). SMB의 이름에는 올 수 없는 글자라 규칙을 지키는 서버에서는 거의 빠지는 것이 없다 — 그런 글자를 이름에
둔 파일을 그대로 내는 서버에서는 그 항목이 보이지 않는다. 목록 전체를 실패로 답하지 않는 까닭은 이름 하나가 폴더를 못 쓰게
만들지 않게 하기 위해서다.

찾은 서버는 호스트 이름과 주소를 같은 규칙으로 거른다. 표시 이름은 사람이 읽는 글이라 빼지 않는다.

DNS-SD로 받은 이름은 같은 망의 아무 기기나 정할 수 있는 바이트인데 공개 `u8string`은 올바른 UTF-8이어야 한다. 그래서 직접
mDNS와 시스템 DNS-SD의 결과가 함께 지나는 자리(`smb_filter_found_servers`)에서 표시 이름의 올바르지 않은 바이트와 NUL·제어
문자를 대체 글자(U+FFFD)로 바꾼다. 호스트 이름이 올바른 UTF-8이 아니면 서버를 뺀다 — 글자를 바꾼 호스트 이름은 그 서버를
가리키지 않는다.

거른 이름도 로컬 파일 시스템에 안전하다는 뜻은 아니다. 앞의 점, 긴 이름, 예약 이름, 대소문자만 다른 이름은 앱이 제 저장 규칙에
맞춰 본다. 공유의 설명(`comment`)은 이름이 아니라 거르지 않는다.

### 공유 목록

사용자는 보통 서버 주소와 계정만 안다. `shares`는 위치에 서버와 계정만 있으면 되고(공유는 비어도 된다), 같은 계정의
`IPC$`에 붙어 srvsvc 파이프로 목록을 읽는다. 그 `IPC$` 연결도 [연결 다시 쓰기](#연결-다시-쓰기)의 규칙을 따른다 — 열쇠의
공유가 `IPC$`라 디스크 공유의 연결과는 따로다.

- **공유 하나.** `smb_share`의 `kind`는 종류 값의 아래 두 비트(디스크·프린터·장치·IPC)이고, `special`은 관리용
  (`STYPE_SPECIAL`, `C$`·`ADMIN$`·`IPC$`), `temporary`는 임시 공유다. `native_type`은 서버가 준 값 그대로다.
- **거르기는 앱이 한다.** 숨은 공유(이름이 `$`로 끝난다)와 디스크가 아닌 공유를 client는 빼지 않는다. mobile demo는
  디스크이고 관리용이 아니며 `$`로 끝나지 않는 공유만 보이고 나머지는 센다.
- **오류.** 연결·로그온 단계는 다른 요청과 같다 (`logon_failure` 등). srvsvc가 목록을 거절하면 libsmb2가 Win32 오류 번호를
  양수로 알리는데, 접근 거부(5)는 `access_denied`이고 그 밖은 `failed`다 (`native_error`에 그 번호, `smb_error_kind_for_win32`).
  파이프를 열거나 묶다가 NT 상태로 실패하면 그 상태로 갈래를 본다.

## 같은 네트워크의 서버 찾기

사용자가 NAS의 IP 주소를 몰라도 고를 수 있게, `smb_client::discover(window)`가 같은 네트워크의 SMB 서버를 DNS-SD
(`_smb._tcp.local`)로 찾는다. 표·답·배달·취소·정지의 계약은 다른 요청과 같고 `max_in_flight`에도 든다. 답의 갈래는
`smb_operation::discover`이고 서버는 `servers`에 이름 차례로 온다. `send`로 `discover` 갈래를 보내면 거절한다.

- **창.** `window`(기본 3초, 100 ms 이상 60초 이하) 동안 답을 모아 그 끝에 한 번 답한다. 아무도 답하지 않은 것은 오류가
  아니다 — 빈 `servers`다. 첫 걸음(창의 2/3)은 서비스의 인스턴스(PTR)를 묻는다. 응답자는 SRV·TXT·주소를 추가 칸에 함께
  싣는 것이 보통이다. 둘째 걸음(창의 끝까지)은 빠진 SRV와 주소(A·AAAA)를 묻고, 빠진 것이 없으면 첫 질의를 되풀이한다.
- **결과.** `smb_server_found`는 표시 이름(인스턴스), 호스트 이름(SRV의 대상), 주소, 포트다. 주소는 IPv4가 먼저이고, 링크
  로컬 IPv6는 IPv6로 받은 답이면 받은 인터페이스를 붙인다 (`fe80::1%wlan0`) — IPv4로 받은 답의 링크 로컬 주소는 쓸 길이
  없어 뺀다. `server()`가 `smb_location::server`에 바로 넣을 꼴(IPv6는 괄호, 445가 아닌 포트는 붙임)을 짓는다.
- **보내는 길.** 켜진 멀티캐스트 인터페이스(루프백 밖)마다 `224.0.0.251:5353`과 `ff02::fb:5353`으로 보낸다 (`IP_MULTICAST_IF`·
  `IPV6_MULTICAST_IF`로 인터페이스를 정한다 — 기본 경로가 모바일 데이터여도 와이파이로 나간다).
- **받는 길 — MulticastLock이 필요 없다.** 질의를 임시 포트에서 보낸다. 그러면 응답자는 질의를 보낸 주소와 포트로
  유니캐스트로 답한다 (RFC 6762의 한 번 질의와 legacy unicast). 멀티캐스트를 받지 않으므로 5353 포트를 묶지 않고, Android의
  `WifiManager.MulticastLock`과 `CHANGE_WIFI_MULTICAST_STATE` 권한이 필요 없다. 그래서 JNI도 쓰지 않는다.
- **상한.** 같은 망의 아무 기기나 창이 열린 동안 응답을 얼마든지 보낼 수 있고, 서버를 짓는 일은 모은 레코드를 서로 견준다.
  그래서 직접 mDNS는 같은 레코드를 한 번만 모으고(TXT는 쓰지 않아 모으지 않는다) 2,048개에서 더 받지 않으며, 서버는 256개,
  서버 하나의 주소는 16개까지 짓는다. 둘째 걸음의 질문은 질의가 패킷 하나(9,000바이트)에 드는 만큼만 낸다. 상한에 닿은 뒤의
  답은 버려지므로 응답이 쏟아지는 망에서는 서버가 빠질 수 있다.
- **권한.** 매니페스트에 `INTERNET`이 있어야 한다. Android 17부터는 같은 네트워크로 가는 연결에 로컬 네트워크 권한이 있어야
  하므로, 찾기 전에도 `app_host::request_permission(app_permission::local_network)`로 받는다. mDNS 멀티캐스트가 그 권한으로
  풀리는지는 확인되지 않았다.
- **iOS.** 위의 직접 질의를 짓지 않고 시스템 DNS-SD에 맡긴다 ([iOS](#ios)). 창·결과·답의 계약은 같다.
- **Windows.** client가 없으므로 "지원 안 함"이다.
- **안 되는 서버.** DNS-SD로 SMB를 알리지 않는 서버(오래된 NAS, NetBIOS만 하는 서버)와 legacy unicast에 답하지 않는 응답자는
  찾지 못한다. NetBIOS 이름 질의는 넣지 않았다.

### `.local` 이름

Android의 이름 풀기는 `.local` 이름을 풀지 않는다. 그래서 서버가 `.local`로 끝나면 연결하기 전에 client가 A·AAAA를 같은
길(한 번 질의)로 묻는다. IPv4 주소가 오면 바로, 아니면 1.5초 (요청의 시간 상한이 더 짧으면 그것)까지 기다려 받은 주소로
붙는다. 풀지 못하면 다른 이름처럼 운영체제에 묻는다 ([이름 풀기](#이름-풀기)). iOS는 시스템 DNS-SD에 묻고 5초까지 기다리며, 풀지 못하면 `getaddrinfo`로 물러서지 않고 `cannot_connect`로 답한다
([iOS](#ios)). 주소는 새로 열 때만 푼다 — 쉬던 연결이 있으면 풀지 않고 다시 쓴다. 연결의 열쇠는 적은 이름이라, 주소가 바뀌어도
쉬던 연결의 다시 쓰기는 이름으로 잇는다.

## 이름 풀기

libsmb2는 서버 이름을 `getaddrinfo`로 푸는데 그것은 답이 올 때까지 돌아오지 않는다. 그동안 worker는 취소·정지·시간 상한을
보지 못하고 `max_in_flight` 자리를 쥔다. 그래서 client가 먼저 풀어 libsmb2에는 숫자 주소를 넘긴다. 숫자 주소는 그대로 간다.

- **버릴 수 있는 thread.** `getaddrinfo`는 따로 도는 thread에 맡기고 worker는 100 ms마다 취소와 시한을 보며 기다린다
  (`smb_name_lookups`, [`smb_name_lookup.h`](../src/net/smb_name_lookup.h)). 그만둔 뒤에도 그 thread는 운영체제의 답이 올
  때까지 돌고, 제 공유 상태만 들어 client가 사라져도 안전하다.
- **상한.** 같은 이름의 요청은 한 풀기를 함께 기다린다. 끝나지 않은 풀기가 8개면 새 이름은 `cannot_connect`로 답한다 —
  버린 thread가 요청마다 쌓이지 않게 한다.
- **주소가 여럿일 때.** 숫자 주소 하나를 받은 libsmb2는 다른 주소를 시도하지 못한다. 그래서 주소마다 TCP 연결을 함께 걸어
  먼저 붙는 것을 고르고, 그 연결은 닫고 libsmb2가 새로 연다. 아무 데도 붙지 않으면 첫 주소를 넘겨 libsmb2의 오류로 답한다.
- **서버가 보는 이름.** 공유 연결의 경로(`\\서버\공유`)에는 적은 이름이 아니라 주소가 실린다. 이름을 따지는 서버에는 붙지
  못할 수 있다.

## 오류

`smb_error`의 갈래는 NT 상태를 먼저, 그다음 libsmb2가 돌려준 -errno를 본다 (`smb_error_kind_for`).

| 갈래 | 보는 것 |
| --- | --- |
| `signing_failed` | 서명을 요구했는데 계정이 없음 (`smb_keyless_refusal`, 연결하지 않는다), 연결·로그온 단계에서 libsmb2가 서명을 못 한다고 알림 (`smb_signing_refused`) — [서명](#서명) |
| `invalid_request` | 암호 없이 암호화를 요구함 (`smb_keyless_refusal`, 연결하지 않는다). 그 밖의 어긴 요청은 `send`가 거절해 답이 없다 |
| `logon_failure` | 틀린 암호, 로그온 실패, 계정 제한·만료·잠김 |
| `access_denied` | 접근 거부, `EACCES`·`EPERM` |
| `not_found` | 없는 공유(`BAD_NETWORK_NAME`), 없는 파일·경로, `ENOENT` |
| `cannot_connect` | 연결 거절·닿지 않음·끊김, 그리고 연결·로그온 단계의 갈래 없는 실패 (이름을 풀지 못함 등). iOS에서 로컬 네트워크 권한을 거절한 찾기·`.local` 풀기·연결도 여기다 |
| `failed` | 그 밖. `message`에 libsmb2의 글이 그대로 있다 |

`message`는 libsmb2의 `smb2_get_error` 그대로라, 사람이 아니라 개발자가 읽는 글이다. 서버가 없는 개발 환경에서 사용자가
알려 줄 수 있는 단서가 이것뿐이라 고치지 않고 넘긴다. **암호는 오류 글에도 logcat에도 남기지 않는다.**

## 구현

요청마다 worker thread 하나가 연결 하나를 빌려 요청을 하고 돌려준다. 연결의 장부(`smb_connection_pool`,
[`smb_pool.h`](../src/net/smb_pool.h))는 libsmb2를 모르는 자료 구조다 — 손잡이로만 들고, 잠금은 client의 것을 쓰고, 시각은
부른 쪽이 넣는다. 그래서 Windows의 core test가 시각을 손으로 넣어 규칙을 잠근다.

- **문맥을 만들고 거두는 잠금.** libsmb2는 만든 문맥을 모두 잠금 없는 전역 목록에 넣고 빼고 만들 때 `srandom`의 씨앗 셈도
  전역이라, 문맥을 만들고 거두는 일을 프로세스의 잠금 하나로 줄 세운다. worker와 배달 thread(쉬는 연결을 닫는다)가 함께
  만들고 거두기 때문이다.
- **문맥은 그 틀 안에서 거둔다.** 남은 호출이 있는 문맥(취소·시간 상한·전송 실패)은 요청을 하던 worker가 제 틀 안에서
  거둔다. 장부와 배달 thread에는 남은 호출이 없는 쉬는 연결만 간다.
- **비동기 API를 우리가 돌린다.** libsmb2의 동기 API는 막히는 동안 끊을 길이 없다. 비동기 API(`*_async`)를 부르고
  `smb2_get_fds`의 소켓을 poll로 100 ms씩 기다리며, 그 사이마다 취소·정지·시간 상한을 본다. 주소가 여럿인 서버는
  libsmb2가 여러 주소에 함께 연결을 시도한다 (Happy Eyeballs).
- **문맥을 거둘 때.** 문맥을 거두면 libsmb2가 남은 호출의 콜백을 `SMB2_STATUS_SHUTDOWN`으로 부른다. 그래서 콜백이 쓰는
  자리(결과 칸, 상태 칸)는 문맥보다 먼저 세워 나중에 거둔다.
- **경로의 구분자.** libsmb2가 요청을 지을 때 `/`를 `\`로 바꾸므로 `/`로 나눈 경로를 그대로 넘긴다.

## 로컬 네트워크 권한

Android 17부터 targetSdk 37 이상인 앱은 같은 네트워크의 주소로 가는 연결에 `ACCESS_LOCAL_NETWORK`가 있어야 한다. 없으면
연결이 시간 상한까지 기다리다 `timed_out`이나 `cannot_connect`로 끝난다. 앱은 SMB를 쓰기 전에
`app_host::request_permission(app_permission::local_network)`로 묻는다 ([기기 요청](device-request-design.md#권한)).
그 아래 판은 `INTERNET`만 있으면 된다. 두 권한 모두 앱의 매니페스트에 선언한다.

iOS에는 이 권한을 미리 묻거나 상태를 읽는 API가 없다. 그래서 iOS host의 `app_host::permission(app_permission::local_network)`은
늘 `permission_state::not_required`이고 `request_permission`은 거짓(물을 것이 없다)이다. 시스템은 앱이 처음 같은 네트워크에
닿을 때(첫 찾기나 첫 연결) Info.plist의 `NSLocalNetworkUsageDescription`으로 스스로 묻는다. 거절했을 때의 답은 [iOS](#ios)에 있다.

## iOS

같은 client(`smb_client_libsmb2.cpp`)가 서고, iOS에서 달라지는 것만 여기 적는다.

- **libsmb2는 동적 프레임워크다.** `libsmb2.framework`를 앱 번들의 `Frameworks/`에 싣고 서명한다. 그 방법과 고지는
  [소비자 계약](concepts/consumer-contract.md#smb)에 있다.
- **찾기와 `.local` 풀기는 시스템 DNS-SD다.** iOS는 앱이 멀티캐스트 패킷을 직접 보내는 것을 Apple이 승인하는 멀티캐스트
  권한(`com.apple.developer.networking.multicast`)이 있을 때만 허락한다. 일반 개발자 계정으로 서명한 앱도 쓸 수 있도록, 직접
  질의(`mdns_query.cpp`)를 짓지 않고 mDNSResponder에 묻는다 (`dns_sd.h`, [`net/ios/dns_sd_query.cpp`](../src/net/ios/dns_sd_query.cpp)).
  찾기는 `_smb._tcp`를 창 끝까지 훑고(`DNSServiceBrowse`), 인스턴스마다 호스트·포트(`DNSServiceResolve`)와 주소
  (`DNSServiceGetAddrInfo`)를 묻는다. 같은 서버가 인터페이스마다 오면 첫 것만 쓴다. `.local` 풀기는 `DNSServiceGetAddrInfo` 하나로
  IPv4가 오면 바로, 아니면 5초(요청의 시간 상한이 더 짧으면 그것)까지 기다린다 — 막 켠 기기·시뮬레이터의 첫 질의는 1초를 넘기도
  한다. 풀지 못하면 `getaddrinfo`로 물러서지 않는다. 같은 시스템 서비스에 묻는 데다 끊을 수 없게 수십 초 막히기 때문이다.
- **앱의 Info.plist.** `NSBonjourServices`에 `_smb._tcp`를, `NSLocalNetworkUsageDescription`에 권한 창의 글을 싣는다. 목록에 없는
  서비스를 찾으면 시스템이 거절한다. 멀티캐스트 권한은 필요 없다.
- **로컬 네트워크 권한을 거절했을 때.** 모두 `cannot_connect`다 (`native_error`는 `-EHOSTUNREACH`).
  - 찾기: mDNSResponder가 `kDNSServiceErr_PolicyDenied`로 답하면 창을 기다리지 않고 "Local network access was denied (DNS-SD
    browse)."로 답한다. 권한 창이 떠 있는 동안 시작한 찾기는 거절을 받지 못하고 창 끝에 빈 목록(성공)으로 끝난다 — 그다음
    찾기부터 거절이 온다. 앱이 빈 목록을 "없음"으로만 보이면 사용자가 권한을 거절한 줄 모를 수 있다.
  - `.local` 이름: 같은 거절이면 연결하지 않고 "Local network access was denied (DNS-SD lookup)."로 답한다.
  - IP 주소: 시스템이 TCP 연결을 막아 libsmb2가 연결 실패("No route to host", `EHOSTUNREACH`)를 돌려준다.
- **끊긴 연결에서 앱이 죽지 않는다.** Apple 플랫폼은 상대가 끊은 TCP 소켓에 쓰면 SIGPIPE를 보내고, 기본 처리가 프로세스를
  끝낸다 (Android는 런타임이 이미 무시한다). libsmb2는 소켓을 제 안에서 만들고 `writev`로 쓰며 `MSG_NOSIGNAL`을 줄 자리가 없다.
  그래서 client가 libsmb2에 소켓을 맡기기 전마다(`smb2_service_fd` 앞) 그 소켓에 `SO_NOSIGPIPE`를 건다
  ([`net/socket_no_sigpipe.h`](../src/net/socket_no_sigpipe.h)). libsmb2가 쓰는 곳은 그 처리 안뿐이고 그 소켓은 모두 `smb2_get_fds`의
  목록에 있다. 쓰기는 `EPIPE`로 실패해 연결 실패로 돌아온다 — 쉬던 연결이면 한 번 새 연결로 다시 하고, 서버가 꺼졌으면
  `cannot_connect`다. **프로세스의 신호 처리는 바꾸지 않는다.**

## 검증

| 대상 | 확인 |
| --- | --- |
| 규칙 | 서버·공유·경로·계정의 거절, 포트·IPv6 꼴의 서버, 읽기 길이의 범위와 넘침, 음수 상한, 경로 다듬기와 마지막 조각, 서버가 준 이름과 찾은 서버의 거르기, 계정·guest·익명의 서명 요구와 서명 실패의 글, 열쇠 없는 로그온에 서명·암호화를 요구한 요청의 거절, 암호화를 요구한 연결이 2.x로 협상된 것의 거절, NT 상태·errno의 오류 갈래, SMB를 세우지 않은 구성의 "지원 안 함" (core test, Windows와 기기) |
| 이름 풀기의 기다림 | 답, 시한에 그만두기, 시작 전 취소, 같은 이름의 함께 기다리기, 끝나지 않은 풀기의 상한, 주인이 사라진 뒤에 끝나는 풀기 (core test, [`smb_name_lookup_tests.cpp`](../tests/smb_name_lookup_tests.cpp)). 이름으로 적은 서버의 `getaddrinfo`와 주소 고르기는 시험 서버와의 왕복이 본다 (기기 test) |
| 연결 장부 | 같은 열쇠의 다시 쓰기와 다른 열쇠의 새 자리, 열쇠의 서버 다듬기, 쉬는 시간 만료, 서버당 상한의 기다림과 쉬는 연결 비우기, 재시도의 새 자리, 다시 쓸 수 없는 연결, `close_idle`의 은퇴, 닫힌 장부 (core test, [`smb_pool_tests.cpp`](../tests/smb_pool_tests.cpp)) |
| 끊김 판정 | 전송 실패와 세션을 잃은 NT 상태만 끊김이고 로그온 실패·거부·없음은 아니다 (core test) |
| 공유 목록 규칙 | 공유가 비어도 받고 경로를 보지 않으며 `IPC$`에 붙는다, 그 밖의 갈래는 공유가 있어야 한다, 종류 값의 갈래·관리용·임시, Win32 오류의 갈래 (core test) |
| DNS 메시지 | 질의 짓기, PTR·SRV·TXT·A·AAAA 읽기, 앞쪽만 가리키는 압축 이름, 잘린 패킷·고리 포인터·예약 라벨·틀린 주소 길이·패킷 밖 데이터·255바이트 넘는 이름의 거절, 모르는 레코드 건너뛰기, 응답 모으기의 중복·상한, 서버·주소·질문의 상한, 인스턴스·서비스·주소로 서버 짓기와 빠진 질문, 링크 로컬 주소의 범위, 이름 견주기 (core test, [`dns_message_tests.cpp`](../tests/dns_message_tests.cpp)) |
| 서버 글 | 호스트·포트 가르기와 잇기(IPv6 괄호), `.local` 판정, 찾은 서버의 `server()`, `send`가 찾기 갈래를 거절함 (core test) |
| mDNS 소켓 | 루프백 응답자의 유니캐스트 답 모으기와 서버 짓기, 답 없는 질의의 시간 상한, 멈춤, 질의 패킷·깨진 패킷 버리기, 이 기기의 멀티캐스트 인터페이스 (기기 test, [`mdns_query_tests.cpp`](../tests/mdns_query_tests.cpp)) |
| 찾기 | 창 밖의 값 거절, 창 끝의 한 번 답, 취소 (기기 test, 실제 네트워크로 질의를 보낸다. iOS는 시스템 DNS-SD) |
| SIGPIPE 막기 | 상대가 닫은 소켓에 `writev`로 쓰면 신호 없이 `EPIPE`, 음수 소켓의 거절 (core test, [`socket_no_sigpipe_tests.cpp`](../tests/socket_no_sigpipe_tests.cpp)) |
| client | 거절한 요청은 표가 없음, 열쇠 없는 로그온에 서명·암호화를 요구하면 연결하지 않고 답함, 닫힌 포트는 `cannot_connect`이고 오류 글에 암호가 없음, 답하지 않는 서버의 시간 상한, 기다리는 요청의 취소와 `max_in_flight` 거절, 정지 뒤 배달 없음과 상한 안의 정지, 겹친 요청 200개의 문맥 만들고 거두기 (기기 test, [`smb_client_tests.cpp`](../tests/smb_client_tests.cpp)) |
| 시험 서버와의 왕복 | 서명을 할 수 있는 서버에 계정의 기본값(서명 요구)으로 붙은 열거와 구간 읽기, 서명을 못 하는 서버의 `signing_failed`, srvsvc가 없는 서버의 공유 목록이 값으로 실패하고 서버를 그대로 쓸 수 있음, 열거와 구간 읽기, 틀린 암호의 `logon_failure`, 같은 계정의 다시 쓰기와 다른 도메인의 새 연결, 쉬는 시간 만료, 쉬는 시간 0, 서버당 상한 1의 기다림, 요청 중에 끊긴 연결의 한 번 재시도(`reopened`), 쉬는 동안 끊긴 연결의 교체, 로그온 실패의 재시도 없음, 취소한 요청의 연결 버림, `close_idle`, 쉬는 연결이 있는 정지 (기기 test) |
| demo 상태 | 목록 요청 중·실패·거절 시 이전 행을 제거하고, 성공한 목록 응답에서만 폴더를 확정한다. 이전 행의 늦은 클릭과 교체·주소 수정 뒤의 늦은 답은 무시한다. 파일은 앞부분 뒤로 구간마다 이어 읽고 파일 끝에서 멈춘다. 서버만 적으면 공유 목록을 묻고, 보이는 공유만 그리며, 고른 공유로 주소를 바꿔 연다. 찾은 서버를 그리고, 찾은 서버만 골라 그 공유 목록을 묻는다 (서버 없는 core test) |

기기 test는 `LUIL_ENABLE_SMB`를 켠 구성에서 `luil_smb_tests`로 돈다. 셸에서 도는 실행 파일이라 JVM이 필요 없고,
[`adb_run.cmake`](../cmake/android/adb_run.cmake)가 실행 파일 옆의 `libsmb2.so`와 시험 서버를 함께 올린다
(`LIBRARIES`).

iOS는 `ios-arm64-simulator` 구성(`LUIL_BUILD_TESTS`·`LUIL_ENABLE_SMB`를 켬)에서 같은 `luil_smb_tests`가 시뮬레이터 안에서
돈다 (`xcrun simctl spawn`, 기기는 `LUIL_IOS_TEST_SIMULATOR`, 기본 `booted`). 직접 mDNS test 대신 시스템 DNS-SD로 찾고, SIGPIPE 막기
test가 함께 든다. 프로세스의 SIGPIPE를 기본 처리로 둔 채 돌아, 끊긴 연결에 쓰는 자리가 있으면 실행 파일이 끝나 드러난다.

**시험 서버.** [`smb_test_server.cpp`](../tests/smb_test_server.cpp)는 libsmb2의 서버 쪽 위에 메모리 안의 공유 하나를 두는
따로 된 실행 파일이다. test가 fork·exec로 띄우고 SIGKILL로 거둔다. libsmb2의 서버 고리는 프로세스의 모든 libsmb2 문맥을
돌아, client와 한 프로세스에 두면 client 문맥까지 건드린다. libsmb2 서버 쪽의 두 버릇을 피해 간다: 한 답에 폴더 항목
여럿을 실으면 다음 항목 자리를 처음부터 센 값으로 적어서 답마다 하나씩 내고, 끊긴 연결을 거둘 때 기다리던 요청의 처리기를
빈 요청으로 불러서 처리기마다 그것을 거른다. 서명을 할 수 있다고 알리는 것은 띄울 때 고른다. 보통은 알리지 않고, 서명한
왕복을 보는 test만 알리는 서버를 띄운다.

## 한계

- 쓰기(만들기·지우기·이름 바꾸기·쓰기)는 없다.
- 서버 찾기는 DNS-SD만 한다. NetBIOS 이름 질의는 없다. 찾기는 걸음마다 소켓을 새로 열어, 첫 걸음의 늦은 답은 둘째 걸음의
  질의에 다시 온 것만 받는다.
- 공유 목록은 수준 1(이름·종류·설명)만 읽는다. 시험 서버가 srvsvc를 내주지 않아 목록의 실제 왕복을 보는 test는 없다.
- 연결 하나는 한 번에 요청 하나만 나른다. 같은 연결에 여러 요청을 겹쳐 싣지(SMB 크레딧) 않는다.
- Kerberos와 SMB1은 없다.
- 서명을 요구하거나 암호화를 켜도, 서명 표시가 없거나 암호화되지 않은 답을 거절하지 못한다 ([서명](#서명)).
