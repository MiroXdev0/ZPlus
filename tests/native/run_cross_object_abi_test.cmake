if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR are required")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")
set(a_source "${SOURCE_DIR}/tests/native/cross_alias_a.zp")
set(b_source "${SOURCE_DIR}/tests/native/cross_alias_b.zp")
set(a_object "${WORK_DIR}/cross_alias_a.obj")
set(b_object "${WORK_DIR}/cross_alias_b.obj")
set(executable "${WORK_DIR}/cross_alias.exe")

execute_process(
    COMMAND "${ZP}" build "${a_source}"
        --emit-obj --target windows-x86-64 -o "${a_object}"
    RESULT_VARIABLE a_status
    OUTPUT_VARIABLE a_output
    ERROR_VARIABLE a_error
    TIMEOUT 40
)
if(NOT a_status EQUAL 0)
    message(FATAL_ERROR "cross-object A build failed:\n${a_output}${a_error}")
endif()

execute_process(
    COMMAND "${ZP}" build "${b_source}"
        --emit-obj --target windows-x86-64 -o "${b_object}"
    RESULT_VARIABLE b_status
    OUTPUT_VARIABLE b_output
    ERROR_VARIABLE b_error
    TIMEOUT 40
)
if(NOT b_status EQUAL 0)
    message(FATAL_ERROR "cross-object B build failed:\n${b_output}${b_error}")
endif()

execute_process(
    COMMAND "${LINKER}" /nologo /machine:x64 /nodefaultlib
        /entry:__zplus_entry /subsystem:console
        "${a_object}" "${b_object}" "${GRAPHICS_RUNTIME_LIB}" "${KERNEL32_LIB}"
        "/out:${executable}"
    RESULT_VARIABLE link_status
    OUTPUT_VARIABLE link_output
    ERROR_VARIABLE link_error
    TIMEOUT 40
)
if(NOT link_status EQUAL 0)
    message(FATAL_ERROR "cross-object link failed:\n${link_output}${link_error}")
endif()

execute_process(
    COMMAND "${executable}"
    RESULT_VARIABLE run_status
    OUTPUT_VARIABLE run_output
    ERROR_VARIABLE run_error
    TIMEOUT 15
)
if(NOT run_status EQUAL 0 OR NOT run_output STREQUAL "77\n")
    message(FATAL_ERROR
        "cross-object executable failed (${run_status})\n"
        "expected: [77\\n] actual: [${run_output}]\\n${run_error}")
endif()

set(unsupported_object "${WORK_DIR}/unsupported_alias.obj")
execute_process(
    COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
        -Command "$b=[IO.File]::ReadAllBytes('${a_object}'); $p=[Text.Encoding]::ASCII.GetBytes('ZPABI1'); $q=[Text.Encoding]::ASCII.GetBytes('ZPABI2'); for($i=0;$i -le $b.Length-$p.Length;$i++){if([Text.Encoding]::ASCII.GetString($b,$i,$p.Length)-eq [Text.Encoding]::ASCII.GetString($p)){for($j=0;$j -lt $p.Length;$j++){$b[$i+$j]=$q[$j]} break}} [IO.File]::WriteAllBytes('${unsupported_object}',$b)"
    RESULT_VARIABLE patch_status
    OUTPUT_VARIABLE patch_output
    ERROR_VARIABLE patch_error
    TIMEOUT 20
)
if(NOT patch_status EQUAL 0)
    message(FATAL_ERROR "unsupported metadata fixture patch failed:\n${patch_output}${patch_error}")
endif()

execute_process(
    COMMAND "${ZP}" link "${unsupported_object}" "${b_object}"
        --target windows-x86-64
        --entry __zplus_entry
        --library "${GRAPHICS_RUNTIME_LIB}"
        --library "${KERNEL32_LIB}"
        -o "${WORK_DIR}/unsupported_alias.exe"
    RESULT_VARIABLE unsupported_status
    OUTPUT_VARIABLE unsupported_output
    ERROR_VARIABLE unsupported_error
    TIMEOUT 40
)
if(unsupported_status EQUAL 0 OR
   NOT "${unsupported_output}${unsupported_error}" MATCHES "unsupported or malformed .zpabi metadata")
    message(FATAL_ERROR
        "unsupported metadata version was not rejected\n"
        "${unsupported_output}${unsupported_error}")
endif()
