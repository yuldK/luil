#pragma once

namespace luil {
    // Skia를 쓰기 전에 전역 상태를 세운다 (`SkGraphics::Init()`, docs/skia-build.md).
    //
    // Skia는 전역 컨텍스트를 처음 만든 호출이 `Init()`일 때만 CPU에 맞는 SIMD 경로를 켠다. 글꼴이나 cache가 먼저
    // 만들면 그 뒤의 `Init()`은 아무 일도 하지 않고, 오류 없이 느린 기본 경로로 그린다.
    //  - 그래서 Skia를 처음 부를 수 있는 자리마다 그 앞에서 부른다: 앱 host의 첫 줄, 렌더러 생성, 글꼴 관리자, 디코딩,
    //    그림 만들기, 글 재기. 앱은 부르지 않는다.
    //  - 여러 번, 여러 thread에서 불러도 된다. 첫 호출만 일하고 나머지는 이미 섰는지만 본다.
    //  - 정적 초기화에서 부르지 않는다. namespace 범위에 Skia 객체도 두지 않는다.
    void prepare_skia() noexcept;
}
