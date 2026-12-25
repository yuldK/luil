if(NOT DEFINED ROOT_DIRECTORY)
    message(FATAL_ERROR "ROOT_DIRECTORY is required.")
endif()

# PowerShell은 돌 때마다 PATH에서 찾는다 (run_style_check.cmake에 이유가 있다).
find_program(powershell_executable NAMES pwsh NO_CACHE)
if(NOT powershell_executable)
    message(FATAL_ERROR "Document check needs pwsh (PowerShell 7) on PATH.")
endif()

execute_process(
    COMMAND "${powershell_executable}"
        -NoProfile
        -ExecutionPolicy Bypass
        -File "${ROOT_DIRECTORY}/scripts/check_doc_links.ps1"
        -root "${ROOT_DIRECTORY}"
    RESULT_VARIABLE document_result
    COMMAND_ECHO STDOUT)
if(NOT document_result EQUAL 0)
    message(FATAL_ERROR "Document check failed with exit code: ${document_result}")
endif()
