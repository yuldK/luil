#pragma once

#include "include/core/SkTypeface.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    struct font_fallback;

    // OS에 설치하지 않고 글꼴을 읽는다. 실패하거나 face_index가 잘못되면 nullptr다.
    // 반환값이 데이터를 소유하므로 원본 바이트·파일은 이후 유지할 필요가 없다.
    // 앱에서 한 번 읽어 보관하고 SkFont나 glyph_config에 공유한다.
    [[nodiscard]] sk_sp<SkTypeface> load_typeface_bytes(std::span<const std::uint8_t> bytes, int face_index = 0);
    [[nodiscard]] sk_sp<SkTypeface> load_typeface_file(const std::filesystem::path& path, int face_index = 0);

    // 실행 파일에 내장된 Codicons다. 리소스가 없으면 nullptr다.
    [[nodiscard]] sk_sp<SkTypeface> load_codicon_typeface();

    // 설치된 글꼴 가족을 UTF-8 이름 순으로 돌려준다. 중복은 없고 조회 실패 시 빈 목록이다.
    [[nodiscard]] std::vector<std::u8string> installed_font_families();

    // 기본 UI 글꼴을 앞에서부터 찾는다. 빈 목록이나 모두 없는 이름이면 플랫폼의 기본 UI 가족이다
    // (Windows는 Segoe UI).
    // 등록한 앱 가족(`register_font_family`)도 이름으로 찾으며 설치된 같은 이름보다 앞선다.
    // 앱 시작 전에 지정하는 것이 좋다. 글꼴 cache와 글 배치 cache는 비우므로 다음 배치부터 새 글꼴로 그리지만,
    // 앱이 이미 쥔 SkTypeface·SkFont 객체는 바뀌지 않는다.
    void set_ui_typeface_families(std::vector<std::u8string> families);

    // 고른 글꼴에 없는 글자(한글·한자·이모지)를 그릴 대체 가족을 앞에서부터 정한다.
    // 그 글자를 담은 첫 가족이 답이고, 모두 없으면 지금처럼 시스템이 고른다 (사용자 언어의 자형).
    //  - 한 화면의 한글이 PC마다 다른 대체 글꼴로 나오지 않게 앱이 실어 온 글꼴(`register_font_family`)이나
    //    설치된 가족을 고정하는 자리다. 앱 가족이 같은 이름의 설치된 가족보다 앞선다.
    //  - 굵기·기울임은 요청대로 가족 안에서 가장 가까운 face를 고른다 — 굵은 글 속 한글도 같은 가족의 굵은 face다.
    //  - 빈 목록이면 지금과 같다. 같은 목록이면 아무 일도 하지 않는다. 바꾸면 글꼴 cache와 글 배치 cache를 비워
    //    다음 배치부터 새 순서로 재고 그린다 — 폭과 caret이 그린 글과 맞는다.
    //  - 빈 이름이나 NUL이 든 이름은 버린다.
    void set_ui_fallback_families(std::vector<std::u8string> families);

    // 파일·바이트로 읽은 face 여럿을 OS에 설치하지 않고 한 가족 이름으로 등록한다.
    // 등록한 이름은 설치된 가족처럼 쓰인다 — 기본 UI 글꼴 목록, 설정의 글꼴 가족(`font_settings`), 설치 목록
    // (`installed_font_families`)에 나오고, 굵기·기울임(`font_weight`·`font_slant`)을 요청하면 가족 안에서 가장 가까운
    // face를 고른다. 가변 글꼴 face 하나만 넣어도 `wght` 축으로 모든 굵기를 낸다.
    //  - 같은 이름을 다시 등록하면 face 목록을 바꾼다. nullptr face는 버리고, 남은 face가 없으면 등록을 지운다.
    //  - 빈 이름이나 NUL이 든 이름은 무시한다. 이름 비교는 정확히 같은 글자만 같다.
    //  - 글꼴 cache를 비운다. 이미 생성된 화면은 다음 배치부터 새 가족으로 그린다.
    void register_font_family(std::u8string family, std::vector<sk_sp<SkTypeface>> faces);
    // 등록을 지운다. 없는 이름이면 아무 일도 하지 않는다.
    void unregister_font_family(std::u8string_view family);

    // 창과 같은 글자 대체(글꼴 registry의 해석기)를 이 수명 동안 세운다. 사라지면 앞의 해석기로 되돌린다.
    // 창은 만들 때 같은 해석기를 세우므로, 창 없이 배치·그리기를 하는 프로세스(`render_frame`, 미리 보기 생성기, test)가
    // 이것으로 창과 같은 글자 폭·대체 face를 얻는다.
    //  - **배치 전에 세운다.** 글 폭은 배치가 재므로, 그리기에만 세우면 잰 폭과 그린 글이 어긋난다.
    //  - 세우고 되돌릴 때 글 배치 cache를 비운다 (`set_font_fallback`). 쌓아 써도 되며, 안쪽이 먼저 사라져야 한다.
    //  - 해석기는 등록부의 공유 cache를 보므로 굵기·기울임을 맞춘 대체(`for_styled_codepoint`)도 창과 같다.
    //  - **창이 없는 프로세스의 것이다.** 사는 동안 창이 생겨 제 해석기를 세우면 사라질 때 되돌리지 않고 그대로 둔다.
    //    창이 이미 있을 때 세웠다면 그 창보다 먼저 사라져야 한다 — 되돌릴 "앞의 해석기"가 그 창의 것이다.
    class scoped_registry_font_fallback
    {
    public:
        scoped_registry_font_fallback() noexcept;
        ~scoped_registry_font_fallback();
        scoped_registry_font_fallback(const scoped_registry_font_fallback&) = delete;
        scoped_registry_font_fallback(scoped_registry_font_fallback&&) = delete;
        scoped_registry_font_fallback& operator=(const scoped_registry_font_fallback&) = delete;
        scoped_registry_font_fallback& operator=(scoped_registry_font_fallback&&) = delete;

        // 세운 해석기다 (등록부 하나를 모든 범위가 함께 쓴다).
        [[nodiscard]] static const font_fallback& resolver() noexcept;

    private:
        const font_fallback* previous_ { nullptr };
    };
}
