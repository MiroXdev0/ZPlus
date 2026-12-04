if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR must be provided")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")
set(source "${SOURCE_DIR}/tests/native/zgraphics_runtime.zp")
set(executable "${WORK_DIR}/zgraphics_runtime.exe")

execute_process(
    COMMAND "${ZP}" build "${source}" -o "${executable}"
    RESULT_VARIABLE build_result
    OUTPUT_VARIABLE build_stdout
    ERROR_VARIABLE build_stderr
    TIMEOUT 30
)
if(NOT build_result EQUAL 0)
    message(FATAL_ERROR
        "ZGraphics native build failed (${build_result})\n${build_stdout}${build_stderr}")
endif()

execute_process(
    COMMAND "${executable}"
    RESULT_VARIABLE run_result
    OUTPUT_VARIABLE run_stdout
    ERROR_VARIABLE run_stderr
    TIMEOUT 30
)
if(NOT run_result EQUAL 0 OR NOT "${run_stdout}" STREQUAL "native ZGraphics passed\n")
    message(FATAL_ERROR
        "ZGraphics native run failed (${run_result})\n"
        "stdout: [${run_stdout}]\nstderr: [${run_stderr}]")
endif()
