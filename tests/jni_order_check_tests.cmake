cmake_minimum_required(VERSION 4.2)

# 실제 검사에 가상의 C++ 파일을 하나씩 넣어, 규칙이 실패할 때 그 파일을 가리키는지도 본다.
function(check_order name expected content)
    set(root "${BINARY_DIR}/jni-order-check/${name}")
    file(MAKE_DIRECTORY "${root}")
    file(WRITE "${root}/sample.cpp" "${content}\n")
    execute_process(COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIRECTORY=${root}"
        -P "${CMAKE_DIRECTORY}/verify_jni_order.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(expected STREQUAL "pass" AND NOT result EQUAL 0)
        message(FATAL_ERROR "${name} should pass. ${output}")
    endif()
    if(expected STREQUAL "fail" AND (result EQUAL 0 OR NOT output MATCHES "sample[.]cpp"))
        message(FATAL_ERROR "${name} should report sample.cpp. ${output}")
    endif()
endfunction()

check_order(qualified_first pass "if (android::jni_failed(env) || ref == nullptr)")
check_order(other_function pass "if (ref == nullptr || other::jni_failed(env))")
check_order(comment pass "// ref == nullptr || android::jni_failed(env)")
check_order(qualified_last fail "if (ref == nullptr ||\n    android::jni_failed(env))")
check_order(qualified_and fail "if (ref != nullptr && ::luil::android::jni_failed(env) == false)")
check_order(unqualified_last fail "if (ref == nullptr || jni_failed(env))")
check_order(helper fail "#include <jni.h>\nif (ref == nullptr || check_call(env))")
