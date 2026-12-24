#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace luil {
    enum class file_dialog_kind { open, open_multiple, save, folder };
    struct file_filter
    {
        std::u8string label {};
        std::vector<std::u8string> extensions {};
    };
    struct file_dialog_request
    {
        // 같은 id는 실행 중인 앱의 수명 동안 한 번만 연다.
        // 0은 채우지 않은 값이라 열지 않고 `failed` 결과로 답한다.
        std::uint64_t id { 0 };
        file_dialog_kind kind { file_dialog_kind::open };
        std::u8string title {};
        std::u8string initial_folder {};
        std::u8string default_name {};
        std::vector<file_filter> filters {};
        // 소유 창이다. 비면 주 창이고, popup id면 그 사슬의 뿌리 창이다 (file-dialog-design.md).
        std::u8string owner_surface {};
    };
    enum class file_dialog_status { chosen, cancelled, failed, unsupported };
    struct file_dialog_result
    {
        std::uint64_t id { 0 };
        file_dialog_status status { file_dialog_status::cancelled };
        std::vector<std::u8string> paths {};
        std::u8string error {};
        // iOS의 원본 폴더를 쓰는 동안 결과나 이 토큰을 함께 보관한다.
        // 마지막 사본이 사라지면 문서 공급자가 준 접근 권한을 돌려준다.
        //  - 경로만 보관하던 앱이 옮기는 법은 docs/file-dialog-design.md의 "이전 판에서 옮기기"에 있다.
        std::shared_ptr<const void> access {};
        // `paths`가 고른 원본이 아니라 앱이 읽을 수 있게 만든 임시 복사본이다 (iOS의 `open`·`open_multiple`). 그 경로에 써도
        // 사용자가 고른 파일은 바뀌지 않는다. `chosen`에서만 뜻이 있고, 원본 경로를 주는 결과는 거짓이다.
        bool copied { false };
        // 저장 결과인데 OS가 기존 파일의 교체를 묻지 않았다 (iOS의 `save`). 그 경로에 파일이 있으면 앱이 교체를 확인한 뒤
        // 쓴다. 파일이 있는지는 보지 않은 값이다. `chosen`에서만 뜻이 있고, OS가 교체를 확인하는 저장 창의 결과는 거짓이다.
        bool replace_unconfirmed { false };
    };
}
