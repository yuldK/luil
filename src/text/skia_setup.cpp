#include "text/skia_setup.h"

#include "include/core/SkGraphics.h"

namespace luil {
    void prepare_skia() noexcept
    {
        // Skia가 전역 컨텍스트를 함수 안 static으로 한 번만 만들므로 여기서 따로 막지 않는다.
        SkGraphics::Init();
    }
}
