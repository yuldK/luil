#pragma once

#include "luil/app/app_host.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_image.h"

#include "include/core/SkRefCnt.h"
#include "include/core/SkTypeface.h"

#include <chrono>
#include <optional>

namespace luil {
    // 창 없이 `ui_frame` 한 장을 그리는 선택이다 (`render_frame`, docs/frame-render-design.md).
    struct render_options
    {
        // 그림의 크기다 (물리 픽셀). 0 이하면 빈 그림이다.
        int width { 0 };
        int height { 0 };
        // 배율이다. frame의 tree들은 이 배율로 배치된 것이어야 한다 (`make_arranged_tree`의 `scale`).
        float scale { 1.0f };
        // 테마다. 비우면 frame의 `appearance.theme`을 OS 선호 없이(system → dark) 푼다.
        std::optional<color_theme> theme {};
        // 고대비 테마의 시스템 색이다. 기본은 내장 고대비 색이다.
        high_contrast_colors high_contrast {};
        // 그림의 시각이다. tooltip 지연·caret·spinner·움직이는 그림이 이 시각의 함수다 — 같은 시각이면 같은 그림이다.
        std::chrono::steady_clock::time_point now {};
        // hover·눌림·초점·tooltip 같은 상호작용 상태다. 표면마다 걸러 쓴다 (`interaction_for_surface`).
        interaction_snapshot interaction {};
        // 움직임 줄이기다 (`draw_context::reduce_motion`).
        bool reduce_motion { false };
        // 글리프 아이콘(Codicons) typeface다. 비우면 글리프 아이콘을 그리지 않는다 — 창과 같은 그림이면
        // `load_codicon_typeface()`를 준다. 코어 라이브러리는 내장 글꼴 바이트를 싣지 않는다.
        sk_sp<SkTypeface> codicon_typeface {};
        // 주 창 위의 popup(앵커가 주 창이거나 그 사슬)을 겹쳐 그린다.
        bool popups { true };
    };

    // `ui_frame` 한 장을 창·GPU 없이 그린 straight alpha RGBA 그림이다.
    //  - 창의 렌더러와 같은 `draw_frame` 경로다: 같은 팔레트(스타일·테마·accent), 같은 UI·코드 글꼴(지금 설정된 가족),
    //    같은 글자 대체(설치된 `font_fallback`), 같은 tooltip·끌기 표시·모달 막(주 tree의 것)이다.
    //  - popup은 자기 창 대신 주 그림 위에 겹친다 (모바일 host와 같은 그림자·바탕·테두리). 자리는 앵커 표면 기준
    //    논리 좌표에 배율을 곱한 것이고, 그림 밖으로 나가면 그림 안으로 민다. 보조 창·시스템 항목에 붙은 popup은 그리지 않는다.
    //  - 글자 대체가 창과 같으려면 배치와 그리기 둘 다 같은 해석기 아래여야 한다 — 창이 없는 프로세스는
    //    `scoped_registry_font_fallback`을 배치 전에 세운다.
    //  - frame의 `fonts`(글꼴 설정)는 적용하지 않는다. 지금 설정된 가족(`set_configured_fonts`의 결과)으로 그린다.
    [[nodiscard]] ui_image render_frame(const ui_frame& frame, const render_options& options);
}
