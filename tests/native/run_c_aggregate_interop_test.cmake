if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR are required")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

set(zp_source "${SOURCE_DIR}/tests/compiler/c_aggregate_interop.zp")
set(zp_object "${WORK_DIR}/c_aggregate_interop.obj")
set(c_object "${WORK_DIR}/c_aggregate_interop_c.obj")
set(executable "${WORK_DIR}/c_aggregate_interop.exe")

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
    message(FATAL_ERROR "Z+ C aggregate object failed:\n${zp_output}${zp_error}")
endif()
file(READ "${zp_object}" zp_object_hex HEX)
string(HEX "ZPABI1" zpabi_marker_hex)
string(TOLOWER "${zp_object_hex}" zp_object_hex_lower)
string(TOLOWER "${zpabi_marker_hex}" zpabi_marker_hex_lower)
string(FIND "${zp_object_hex_lower}" "${zpabi_marker_hex_lower}" zpabi_marker_offset)
if(zpabi_marker_offset EQUAL -1)
    message(FATAL_ERROR "Z+ C aggregate object is missing .zpabi metadata")
endif()

execute_process(
    COMMAND "${C_COMPILER}" /nologo /c /TC /GS-
        "${SOURCE_DIR}/tests/native/c_aggregate_interop.c"
        "/Fo${c_object}"
    RESULT_VARIABLE c_status
    OUTPUT_VARIABLE c_output
    ERROR_VARIABLE c_error
    TIMEOUT 40
)
if(NOT c_status EQUAL 0)
    message(FATAL_ERROR "C aggregate fixture compile failed:\n${c_output}${c_error}")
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
    message(FATAL_ERROR "C aggregate fixture link failed:\n${link_output}${link_error}")
endif()

execute_process(
    COMMAND "${executable}"
    RESULT_VARIABLE run_status
    OUTPUT_VARIABLE run_output
    ERROR_VARIABLE run_error
    TIMEOUT 15
)
set(expected
    "1\n2\n3\n4\n4\n5\n6\n6\n7\n7\n8\n9\n10\n11\n19\n20\n29\n30\n40\n41\n52\n53\n65\n66\n79\n80\n94\n95\n110\n13\n14\n15\n16\n19\n20\n27\n28\n43\n44\n45\n46\nfalse\n77\n91\n92\n94\n95\n5\n1\n4\n93\n97\n130\n1.25\n12\n4.5\n141\n2\n17\n5\n8\n12\n16\n32\n43\n36\n18\n155\n127\n112\n155\n127\n112\n155\n127\n112\n102\n52\n62\n63\n302\n304\n306\n8\n11\n22\n33\n")
if(NOT run_status EQUAL 0 OR NOT run_output STREQUAL expected)
    message(FATAL_ERROR
        "C aggregate fixture execution failed (${run_status})\n"
        "expected: [${expected}]\nactual: [${run_output}]\\n${run_error}")
endif()
