include_guard(GLOBAL)

# AddressSanitizer를 거는 target이 ASan 없이 지은 Skia·luil과 함께 서게 한다. luil의 빌드 트리와 설치본의 config가
# 이 파일을 들이며, 배치가 어긋나는 까닭은 옆의 skia_asan_layout.h에 있다.
#  - 자동으로 붙이지 않는다. 소비자의 컴파일 옵션은 패키지 구성이 알 수 없으므로 ASan을 건 target마다 부른다.
#  - `target`은 Skia의 include 경로를 받는 것이어야 한다 (luil이나 Skia를 링크한 target). INTERFACE 라이브러리면
#    그것을 링크하는 쪽에 붙는다.
#  - 표준 라이브러리의 컨테이너 주석도 끈다. 주석을 켠 개체는 ASan 없이 지은 라이브러리와 링크되지 않는다 (LNK2038).
function(luil_match_skia_asan_layout target)
    get_target_property(aliased "${target}" ALIASED_TARGET)
    if(aliased)
        set(target "${aliased}")
    endif()
    get_target_property(target_type "${target}" TYPE)
    if(target_type STREQUAL "INTERFACE_LIBRARY")
        set(scope INTERFACE)
    else()
        set(scope PRIVATE)
    endif()
    target_compile_options("${target}" ${scope}
        "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/FI${CMAKE_CURRENT_FUNCTION_LIST_DIR}/skia_asan_layout.h>")
    target_compile_definitions("${target}" ${scope}
        "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:_DISABLE_STL_ANNOTATION>")
endfunction()
