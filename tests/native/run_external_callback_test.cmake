if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR are required")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

set(zp_source "${SOURCE_DIR}/tests/compiler/external_callback.zp")
set(zp_object "${WORK_DIR}/external_callback.obj")
set(c_object "${WORK_DIR}/external_callback_c.obj")
set(executable "${WORK_DIR}/external_callback.exe")

file(COPY_FILE "${GRAPHICS_RUNTIME_DLL}" "${WORK_DIR}/zgraphics_runtime.dll")

execute_process(
    COMMAND "${ZP}" build "${zp_source}"
        --target windows-x86-64 --emit-obj -o "${zp_object}"
    RESULT_VARIABLE zp_status
    OUTPUT_VARIABLE zp_output
    ERROR_VARIABLE zp_error
    TIMEOUT 40
)
if(NOT zp_status EQUAL 0)
    message(FATAL_ERROR "Z+ external callback object failed:\n${zp_output}${zp_error}")
endif()

execute_process(
    COMMAND "${C_COMPILER}" /nologo /c /TC
        "${SOURCE_DIR}/tests/native/external_callback.c"
        "/Fo${c_object}"
    RESULT_VARIABLE c_status
    OUTPUT_VARIABLE c_output
    ERROR_VARIABLE c_error
    TIMEOUT 40
)
if(NOT c_status EQUAL 0)
    message(FATAL_ERROR "C external callback compile failed:\n${c_output}${c_error}")
endif()

execute_process(
    COMMAND "${LINKER}" /nologo /machine:x64 /nodefaultlib
        /entry:__zplus_entry /subsystem:console
        "${zp_object}" "${c_object}" "${GRAPHICS_RUNTIME_LIB}" "${KERNEL32_LIB}"
        "/out:${executable}"
    RESULT_VARIABLE link_status
    OUTPUT_VARIABLE link_output
    ERROR_VARIABLE link_error
    TIMEOUT 40
)
if(NOT link_status EQUAL 0)
    message(FATAL_ERROR "external callback link failed:\n${link_output}${link_error}")
endif()

execute_process(
    COMMAND "${executable}"
    RESULT_VARIABLE run_status
    OUTPUT_VARIABLE run_output
    ERROR_VARIABLE run_error
    TIMEOUT 15
)
if(NOT run_status EQUAL 0 OR NOT run_output STREQUAL "integer payload was not traced\nC root registration passed\n42\n15\n15.125\n42\n1\ncallback-root\nforeign pointer return passed\nforeign pointer write passed\n1\nforeign root removal passed\nforeign indirect root passed\ntokenized foreign roots passed\n")
    message(FATAL_ERROR
        "external callback execution failed (${run_status})\n"
        "expected: [integer payload was not traced\\nC root registration passed\\n42\\n15\\n15.125\\n42\\n1\\ncallback-root\\nforeign pointer return passed\\nforeign pointer write passed\\n1\\nforeign root removal passed\\nforeign indirect root passed\\ntokenized foreign roots passed\\n]\nactual: [${run_output}]\\n${run_error}")
endif()
