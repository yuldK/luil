function(run_checked)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${ARGV}\n${output}\n${errors}")
    endif()
endfunction()

set(work "${BINARY_DIR}/package-consumer-${CONFIG}")
run_checked("${CMAKE_COMMAND}" --install "${BINARY_DIR}" --config "${CONFIG}" --prefix "${work}/installed")
# 설치 위치를 바꾸고 공백이 있는 경로에서도 resource가 풀리는지 확인한다.
file(COPY "${work}/installed/" DESTINATION "${work}/relocated package")
set(generator_options -G "${GENERATOR}")
if(PLATFORM)
    list(APPEND generator_options -A "${PLATFORM}")
endif()
set(configure_consumer "${CMAKE_COMMAND}" -S "${SOURCE_DIR}/package_consumer"
    ${generator_options} "-DCMAKE_PREFIX_PATH=${work}/relocated package" "-DCMAKE_CONFIGURATION_TYPES=${CONFIG}" "-DCMAKE_BUILD_TYPE=${CONFIG}"
    "-DLUIL_CONSUMER_VERSION=${VERSION}")
run_checked(${configure_consumer} -B "${work}/consumer")
run_checked("${CMAKE_COMMAND}" --build "${work}/consumer" --config "${CONFIG}")
if(EXISTS "${work}/consumer/${CONFIG}/package_consumer.exe")
    run_checked("${work}/consumer/${CONFIG}/package_consumer.exe")
else()
    run_checked("${work}/consumer/package_consumer.exe")
endif()

# 설치본의 config는 함께 설치한 핀과 Skia 설치본을 대조한다. 옮긴 설치본의 핀을 고쳐 어긋나게 만들면 configure가
# 멈추고, 대조를 끄면 지나간다. 손으로 빌드한 Skia나 대조를 끈 luil에는 견줄 것이 없다.
if(PIN_CHECK AND EXISTS "${SKIA_ROOT}/VERSION.json")
    set(installed_pin "${work}/relocated package/lib/cmake/luil/skia-prep.json")
    file(READ "${installed_pin}" pin_text)
    string(JSON other_pin SET "${pin_text}" package_revision 999)
    file(WRITE "${installed_pin}" "${other_pin}")
    # 앞 실행의 캐시가 답을 바꾸지 않게 새 폴더에서 구성한다.
    file(REMOVE_RECURSE "${work}/consumer-pin" "${work}/consumer-pin-off")
    execute_process(COMMAND ${configure_consumer} -B "${work}/consumer-pin"
        RESULT_VARIABLE pinned_result OUTPUT_VARIABLE pinned_output ERROR_VARIABLE pinned_errors)
    execute_process(COMMAND ${configure_consumer} -B "${work}/consumer-pin-off" -DLUIL_CHECK_DEPENDENCY_PINS=OFF
        RESULT_VARIABLE off_result OUTPUT_VARIABLE off_output ERROR_VARIABLE off_errors)
    file(WRITE "${installed_pin}" "${pin_text}")
    if(pinned_result EQUAL 0 OR NOT pinned_errors MATCHES "does not match the pin file")
        message(FATAL_ERROR "The installed package did not check the Skia pin.\n${pinned_output}\n${pinned_errors}")
    endif()
    if(NOT off_result EQUAL 0)
        message(FATAL_ERROR "LUIL_CHECK_DEPENDENCY_PINS=OFF did not switch the check off.\n${off_output}\n${off_errors}")
    endif()
endif()
