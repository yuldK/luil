#pragma once

#include <cstddef>

namespace luil {
    // 이 thread에서 가상 목록이 행 높이를 읽은 누적 횟수다.
    //  - 목록 하나를 짓고 배치할 때 모델을 몇 번 훑는지 시험이 앞뒤 값의 차이로 센다.
    [[nodiscard]] std::size_t virtual_list_height_reads_for_test() noexcept;
}
