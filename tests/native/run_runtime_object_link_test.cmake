if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR OR
   NOT DEFINED DUMPBIN OR NOT DEFINED LINKER OR NOT DEFINED KERNEL32_LIB OR
   NOT DEFINED GRAPHICS_RUNTIME_LIB OR NOT DEFINED GRAPHICS_RUNTIME_DLL)
    message(FATAL_ERROR
        "ZP, SOURCE_DIR, WORK_DIR, LINKER, KERNEL32_LIB, and graphics runtime paths must be provided")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

set(source "${SOURCE_DIR}/tests/native/runtime_object_link.zp")
set(entry_source "${SOURCE_DIR}/tests/native/runtime_object_link_entry.zp")
set(object "${WORK_DIR}/runtime_object.obj")
set(entry_object "${WORK_DIR}/runtime_object_entry.obj")
set(executable "${WORK_DIR}/runtime_object.exe")
function(compile_object source_file output_object label)
    execute_process(
        COMMAND "${ZP}" build "${source_file}"
            --emit-obj --target windows-x86-64 -o "${output_object}"
        RESULT_VARIABLE compile_status
        OUTPUT_VARIABLE compile_stdout
        ERROR_VARIABLE compile_stderr
    )
    if(NOT compile_status EQUAL 0)
        message(FATAL_ERROR
            "${label} object build failed\n${compile_stdout}${compile_stderr}")
    endif()
endfunction()

compile_object("${source}" "${object}" "runtime provider")
compile_object("${entry_source}" "${entry_object}" "runtime caller")

execute_process(
    COMMAND "${DUMPBIN}" /relocations "${object}"
    RESULT_VARIABLE reloc_status
    OUTPUT_VARIABLE reloc_stdout
    ERROR_VARIABLE reloc_stderr
)
if(NOT reloc_status EQUAL 0 OR
   NOT "${reloc_stdout}${reloc_stderr}" MATCHES "zpg_numberText" OR
   NOT "${reloc_stdout}${reloc_stderr}" MATCHES "zpg_stringData")
    message(FATAL_ERROR
        "runtime object relocations were not emitted correctly\n${reloc_stdout}${reloc_stderr}")
endif()
execute_process(
    COMMAND "${DUMPBIN}" /relocations "${entry_object}"
    RESULT_VARIABLE entry_reloc_status
    OUTPUT_VARIABLE entry_reloc_stdout
    ERROR_VARIABLE entry_reloc_stderr
)
if(NOT entry_reloc_status EQUAL 0 OR
   NOT "${entry_reloc_stdout}${entry_reloc_stderr}" MATCHES "writeValues")
    message(FATAL_ERROR
        "runtime caller object did not reference its provider symbol\n${entry_reloc_stdout}${entry_reloc_stderr}")
endif()

execute_process(
    COMMAND "${LINKER}" /nologo /machine:x64 /nodefaultlib
        /entry:__zplus_entry /subsystem:console
        "${object}" "${entry_object}"
        "${KERNEL32_LIB}" "${GRAPHICS_RUNTIME_LIB}"
        "/out:${executable}"
    RESULT_VARIABLE link_status
    OUTPUT_VARIABLE link_stdout
    ERROR_VARIABLE link_stderr
)
if(NOT link_status EQUAL 0)
    message(FATAL_ERROR
        "runtime object link failed\n${link_stdout}${link_stderr}")
endif()

foreach(runtime_file IN ITEMS "${GRAPHICS_RUNTIME_DLL}" "${SQLITE_RUNTIME_DLL}")
    if(runtime_file AND EXISTS "${runtime_file}")
        get_filename_component(runtime_name "${runtime_file}" NAME)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${runtime_file}" "${WORK_DIR}/${runtime_name}"
            RESULT_VARIABLE copy_status
            OUTPUT_VARIABLE copy_stdout
            ERROR_VARIABLE copy_stderr
        )
        if(NOT copy_status EQUAL 0)
            message(FATAL_ERROR
                "failed to stage ${runtime_name}\n${copy_stdout}${copy_stderr}")
        endif()
    endif()
endforeach()

execute_process(
    COMMAND "${executable}"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE run_status
    OUTPUT_VARIABLE run_stdout
    ERROR_VARIABLE run_stderr
    TIMEOUT 15
)
if(NOT run_status EQUAL 0)
    message(FATAL_ERROR
        "runtime object executable failed (${run_status})\n${run_stdout}${run_stderr}")
endif()
string(REPLACE "\r" "" normalized_output "${run_stdout}")
if(NOT normalized_output MATCHES "^42\n43\nobject runtime ok\n?$")
    message(FATAL_ERROR
        "runtime object output mismatch: '${normalized_output}'")
endif()
