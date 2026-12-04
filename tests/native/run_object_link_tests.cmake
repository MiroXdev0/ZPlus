if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR must be provided")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

set(a_source "${SOURCE_DIR}/tests/native/multi_object_a.zp")
set(b_source "${SOURCE_DIR}/tests/native/multi_object_b.zp")
set(a_object "${WORK_DIR}/multi_object_a.obj")
set(b_object "${WORK_DIR}/multi_object_b.obj")

execute_process(
    COMMAND "${ZP}" build "${a_source}"
        --emit-obj --target windows-x86-64 -o "${a_object}"
    RESULT_VARIABLE a_status
    OUTPUT_VARIABLE a_stdout
    ERROR_VARIABLE a_stderr
)
if(NOT a_status EQUAL 0)
    message(FATAL_ERROR "object A build failed\n${a_stdout}${a_stderr}")
endif()

execute_process(
    COMMAND "${ZP}" build "${b_source}"
        --emit-obj --target windows-x86-64 -o "${b_object}"
    RESULT_VARIABLE b_status
    OUTPUT_VARIABLE b_stdout
    ERROR_VARIABLE b_stderr
)
if(NOT b_status EQUAL 0)
    message(FATAL_ERROR "object B build failed\n${b_stdout}${b_stderr}")
endif()

if(HOST_WINDOWS)
    if(NOT DEFINED DUMPBIN)
        message(FATAL_ERROR "DUMPBIN was not provided")
    endif()
    if(NOT DEFINED LINKER)
        message(FATAL_ERROR "LINKER was not provided")
    endif()
    if(NOT DEFINED KERNEL32_LIB)
        message(FATAL_ERROR "KERNEL32_LIB was not provided")
    endif()

    execute_process(
        COMMAND "${DUMPBIN}" /symbols "${a_object}"
        RESULT_VARIABLE a_symbols_status
        OUTPUT_VARIABLE a_symbols
        ERROR_VARIABLE a_symbols_error
    )
    if(NOT a_symbols_status EQUAL 0 OR
       NOT "${a_symbols}${a_symbols_error}" MATCHES "phase4Answer" OR
       NOT "${a_symbols}${a_symbols_error}" MATCHES "phase4Bonus")
        message(FATAL_ERROR "object A symbol inspection failed\n${a_symbols}${a_symbols_error}")
    endif()
    execute_process(
        COMMAND "${DUMPBIN}" /symbols "${b_object}"
        RESULT_VARIABLE b_symbols_status
        OUTPUT_VARIABLE b_symbols
        ERROR_VARIABLE b_symbols_error
    )
    if(NOT b_symbols_status EQUAL 0 OR
       NOT "${b_symbols}${b_symbols_error}" MATCHES "phase4Answer" OR
       NOT "${b_symbols}${b_symbols_error}" MATCHES "phase4Bonus")
        message(FATAL_ERROR "object B undefined-symbol inspection failed\n${b_symbols}${b_symbols_error}")
    endif()

    execute_process(
        COMMAND "${DUMPBIN}" /relocations "${b_object}"
        RESULT_VARIABLE reloc_status
        OUTPUT_VARIABLE reloc_stdout
        ERROR_VARIABLE reloc_stderr
    )
    if(NOT reloc_status EQUAL 0 OR
       NOT "${reloc_stdout}${reloc_stderr}" MATCHES "phase4Answer" OR
       NOT "${reloc_stdout}${reloc_stderr}" MATCHES "phase4Bonus")
        message(FATAL_ERROR "object B relocation inspection failed\n${reloc_stdout}${reloc_stderr}")
    endif()

    set(executable "${WORK_DIR}/multi_object.exe")
    execute_process(
        COMMAND "${LINKER}" /nologo /machine:x64 /nodefaultlib
            /entry:__zplus_top_level_entry /subsystem:console
            "${a_object}" "${b_object}" "${KERNEL32_LIB}"
            /out:${executable}
        RESULT_VARIABLE link_status
        OUTPUT_VARIABLE link_stdout
        ERROR_VARIABLE link_stderr
    )
    if(NOT link_status EQUAL 0)
        message(FATAL_ERROR "two-object link failed\n${link_stdout}${link_stderr}")
    endif()

    execute_process(
        COMMAND "${executable}"
        RESULT_VARIABLE run_status
        OUTPUT_VARIABLE run_stdout
        ERROR_VARIABLE run_stderr
        TIMEOUT 15
    )
    if(NOT run_status EQUAL 0)
        message(FATAL_ERROR "two-object executable failed (${run_status})\n${run_stdout}${run_stderr}")
    endif()

    set(entry_source "${SOURCE_DIR}/tests/native/runtime_object_entry_only.zp")
    set(entry_object "${WORK_DIR}/entry_only.obj")
    set(entry_executable "${WORK_DIR}/entry_only.exe")
    execute_process(
        COMMAND "${ZP}" build "${entry_source}"
            --emit-obj --target windows-x86-64 -o "${entry_object}"
        RESULT_VARIABLE entry_compile_status
        OUTPUT_VARIABLE entry_compile_stdout
        ERROR_VARIABLE entry_compile_stderr
    )
    if(NOT entry_compile_status EQUAL 0)
        message(FATAL_ERROR
            "entry-only object build failed\n${entry_compile_stdout}${entry_compile_stderr}")
    endif()
    execute_process(
        COMMAND "${LINKER}" /nologo /machine:x64 /nodefaultlib
            /entry:__zplus_entry /subsystem:console
            "${entry_object}" "${KERNEL32_LIB}"
            "/out:${entry_executable}"
        RESULT_VARIABLE entry_link_status
        OUTPUT_VARIABLE entry_link_stdout
        ERROR_VARIABLE entry_link_stderr
    )
    if(NOT entry_link_status EQUAL 0)
        message(FATAL_ERROR
            "entry-only object link failed\n${entry_link_stdout}${entry_link_stderr}")
    endif()
    execute_process(
        COMMAND "${entry_executable}"
        RESULT_VARIABLE entry_run_status
        OUTPUT_VARIABLE entry_run_stdout
        ERROR_VARIABLE entry_run_stderr
        TIMEOUT 15
    )
    if(NOT entry_run_status EQUAL 0)
        message(FATAL_ERROR
            "entry-only object execution failed (${entry_run_status})\n${entry_run_stdout}${entry_run_stderr}")
    endif()
else()
    set(a_elf "${WORK_DIR}/multi_object_a.o")
    set(b_elf "${WORK_DIR}/multi_object_b.o")
    execute_process(
        COMMAND "${ZP}" build "${a_source}"
            --emit-obj --target linux-x86-64 -o "${a_elf}"
        RESULT_VARIABLE a_status
        OUTPUT_VARIABLE a_stdout
        ERROR_VARIABLE a_stderr
    )
    execute_process(
        COMMAND "${ZP}" build "${b_source}"
            --emit-obj --target linux-x86-64 -o "${b_elf}"
        RESULT_VARIABLE b_status
        OUTPUT_VARIABLE b_stdout
        ERROR_VARIABLE b_stderr
    )
    if(NOT a_status EQUAL 0 OR NOT b_status EQUAL 0)
        message(FATAL_ERROR "Linux object builds failed\n${a_stdout}${a_stderr}\n${b_stdout}${b_stderr}")
    endif()
    execute_process(
        COMMAND readelf -h "${a_elf}"
        RESULT_VARIABLE readelf_status
        OUTPUT_VARIABLE readelf_output
        ERROR_VARIABLE readelf_error
    )
    if(NOT readelf_status EQUAL 0 OR
       NOT "${readelf_output}${readelf_error}" MATCHES "ELF64" OR
       NOT "${readelf_output}${readelf_error}" MATCHES "REL")
        message(FATAL_ERROR "Linux ELF object inspection failed\n${readelf_output}${readelf_error}")
    endif()
    execute_process(COMMAND readelf -S "${a_elf}"
        RESULT_VARIABLE sections_status
        OUTPUT_VARIABLE sections_output
        ERROR_VARIABLE sections_error)
    execute_process(COMMAND readelf -s "${b_elf}"
        RESULT_VARIABLE symbols_status
        OUTPUT_VARIABLE symbols_output
        ERROR_VARIABLE symbols_error)
    execute_process(COMMAND readelf -r "${b_elf}"
        RESULT_VARIABLE reloc_status
        OUTPUT_VARIABLE reloc_output
        ERROR_VARIABLE reloc_error)
    if(NOT sections_status EQUAL 0 OR NOT symbols_status EQUAL 0 OR NOT reloc_status EQUAL 0
       OR NOT "${symbols_output}${symbols_error}" MATCHES "phase4Answer"
       OR NOT "${symbols_output}${symbols_error}" MATCHES "phase4Bonus"
       OR NOT "${reloc_output}${reloc_error}" MATCHES "R_X86_64_PLT32")
        message(FATAL_ERROR "Linux ELF symbol/relocation inspection failed\n${symbols_output}${symbols_error}\n${reloc_output}${reloc_error}")
    endif()
    execute_process(COMMAND readelf -s "${a_elf}"
        RESULT_VARIABLE a_symbols_status
        OUTPUT_VARIABLE a_symbols_output
        ERROR_VARIABLE a_symbols_error)
    if(NOT a_symbols_status EQUAL 0 OR
       NOT "${a_symbols_output}${a_symbols_error}" MATCHES "phase4Answer" OR
       NOT "${a_symbols_output}${a_symbols_error}" MATCHES "phase4Bonus")
        message(FATAL_ERROR "Linux ELF defining symbols were not emitted\n${a_symbols_output}${a_symbols_error}")
    endif()
    execute_process(COMMAND objdump -dr "${b_elf}"
        RESULT_VARIABLE objdump_status
        OUTPUT_VARIABLE objdump_output
        ERROR_VARIABLE objdump_error)
    if(NOT objdump_status EQUAL 0 OR
       NOT "${objdump_output}${objdump_error}" MATCHES "phase4Answer" OR
       NOT "${objdump_output}${objdump_error}" MATCHES "phase4Bonus")
        message(FATAL_ERROR "Linux ELF disassembly/relocation inspection failed\n${objdump_output}${objdump_error}")
    endif()
    set(linux_executable "${WORK_DIR}/multi object 'quoted'")
    execute_process(
        COMMAND "${ZP}" link "${a_elf}" "${b_elf}"
            --target linux-x86-64 -o "${linux_executable}"
        RESULT_VARIABLE link_status
        OUTPUT_VARIABLE link_stdout
        ERROR_VARIABLE link_stderr
    )
    if(NOT link_status EQUAL 0)
        message(FATAL_ERROR "Linux two-object link failed\n${link_stdout}${link_stderr}")
    endif()
    execute_process(
        COMMAND "${linux_executable}"
        RESULT_VARIABLE run_status
        OUTPUT_VARIABLE run_stdout
        ERROR_VARIABLE run_stderr
        TIMEOUT 15
    )
    if(NOT run_status EQUAL 0)
        message(FATAL_ERROR "Linux two-object executable failed (${run_status})\n${run_stdout}${run_stderr}")
    endif()

    set(lld_multi_executable "${WORK_DIR}/lld multi 'quoted'")
    execute_process(
        COMMAND "${ZP}" link "${a_elf}" "${b_elf}"
            --target linux-x86-64 --linker lld -o "${lld_multi_executable}"
        RESULT_VARIABLE lld_multi_status
        OUTPUT_VARIABLE lld_multi_stdout
        ERROR_VARIABLE lld_multi_stderr
    )
    if(NOT lld_multi_status EQUAL 0)
        message(FATAL_ERROR "LLD multi-object link failed\n${lld_multi_stdout}${lld_multi_stderr}")
    endif()
    execute_process(
        COMMAND "${lld_multi_executable}"
        RESULT_VARIABLE lld_multi_run_status
        OUTPUT_VARIABLE lld_multi_run_stdout
        ERROR_VARIABLE lld_multi_run_stderr
        TIMEOUT 15
    )
    if(NOT lld_multi_run_status EQUAL 0)
        message(FATAL_ERROR "LLD multi-object executable failed (${lld_multi_run_status})\n${lld_multi_run_stdout}${lld_multi_run_stderr}")
    endif()

    foreach(linker IN ITEMS gnu lld)
        execute_process(
            COMMAND "${ZP}" link "${a_elf}" "${a_elf}"
                --target linux-x86-64 --linker "${linker}"
                -o "${WORK_DIR}/duplicate-${linker}"
            RESULT_VARIABLE duplicate_status
            OUTPUT_VARIABLE duplicate_stdout
            ERROR_VARIABLE duplicate_stderr
        )
        if(duplicate_status EQUAL 0 OR
           NOT "${duplicate_stdout}${duplicate_stderr}" MATCHES "phase4Answer")
            message(FATAL_ERROR "${linker} duplicate-symbol diagnostics were not useful\n${duplicate_stdout}${duplicate_stderr}")
        endif()

        execute_process(
            COMMAND "${ZP}" link "${b_elf}"
                --target linux-x86-64 --linker "${linker}"
                -o "${WORK_DIR}/undefined-${linker}"
            RESULT_VARIABLE undefined_status
            OUTPUT_VARIABLE undefined_stdout
            ERROR_VARIABLE undefined_stderr
        )
        if(undefined_status EQUAL 0 OR
           NOT "${undefined_stdout}${undefined_stderr}" MATCHES "phase4Answer")
            message(FATAL_ERROR "${linker} undefined-symbol diagnostics were not useful\n${undefined_stdout}${undefined_stderr}")
        endif()
    endforeach()

    execute_process(
        COMMAND "${ZP}" link "${WORK_DIR}/missing-object.o"
            --target linux-x86-64 --linker gnu
            -o "${WORK_DIR}/missing-object"
        RESULT_VARIABLE missing_object_status
        OUTPUT_VARIABLE missing_object_stdout
        ERROR_VARIABLE missing_object_stderr
    )
    if(missing_object_status EQUAL 0 OR
       NOT "${missing_object_stdout}${missing_object_stderr}" MATCHES
           "linker object file not found")
        message(FATAL_ERROR "missing object did not produce a useful diagnostic\n${missing_object_stdout}${missing_object_stderr}")
    endif()

    set(single_source "${SOURCE_DIR}/tests/native/linux_single_link.zp")
    set(single_object "${WORK_DIR}/linux_single_link.o")
    execute_process(
        COMMAND "${ZP}" build "${single_source}" --emit-obj
            --target linux-x86-64 -o "${single_object}"
        RESULT_VARIABLE single_object_status
        OUTPUT_VARIABLE single_object_stdout
        ERROR_VARIABLE single_object_stderr
    )
    if(NOT single_object_status EQUAL 0)
        message(FATAL_ERROR "Linux single-object build failed\n${single_object_stdout}${single_object_stderr}")
    endif()
    foreach(linker IN ITEMS gnu lld)
        set(single_executable "${WORK_DIR}/single-${linker}")
        execute_process(
            COMMAND "${ZP}" link "${single_object}" --target linux-x86-64
                --linker "${linker}" -o "${single_executable}"
            RESULT_VARIABLE single_link_status
            OUTPUT_VARIABLE single_link_stdout
            ERROR_VARIABLE single_link_stderr
        )
        if(NOT single_link_status EQUAL 0)
            message(FATAL_ERROR "${linker} single-object link failed\n${single_link_stdout}${single_link_stderr}")
        endif()
        execute_process(
            COMMAND "${single_executable}"
            RESULT_VARIABLE single_run_status
            OUTPUT_VARIABLE single_run_stdout
            ERROR_VARIABLE single_run_stderr
            TIMEOUT 15
        )
        if(NOT single_run_status EQUAL 0 OR
           NOT "${single_run_stdout}" STREQUAL "single-object linker passed\n")
            message(FATAL_ERROR "${linker} single-object execution failed (${single_run_status})\n${single_run_stdout}${single_run_stderr}")
        endif()
    endforeach()

    if(NOT DEFINED INPUT_RUNTIME OR NOT EXISTS "${INPUT_RUNTIME}")
        message(FATAL_ERROR "Linux input runtime path is missing")
    endif()
    file(COPY_FILE "${INPUT_RUNTIME}" "${WORK_DIR}/libzplus_input_runtime.so")
    set(runtime_object "${WORK_DIR}/linux_numeric_output.o")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/native/linux_numeric_output.zp"
            --emit-obj --target linux-x86-64 -o "${runtime_object}"
        RESULT_VARIABLE runtime_object_status
        OUTPUT_VARIABLE runtime_object_stdout
        ERROR_VARIABLE runtime_object_stderr
    )
    if(NOT runtime_object_status EQUAL 0)
        message(FATAL_ERROR "Linux runtime-import object build failed\n${runtime_object_stdout}${runtime_object_stderr}")
    endif()
    foreach(linker IN ITEMS gnu lld)
        set(runtime_executable "${WORK_DIR}/runtime-${linker}")
        execute_process(
            COMMAND "${ZP}" link "${runtime_object}" --target linux-x86-64
                --linker "${linker}" --library "${INPUT_RUNTIME}"
                -o "${runtime_executable}"
            RESULT_VARIABLE runtime_link_status
            OUTPUT_VARIABLE runtime_link_stdout
            ERROR_VARIABLE runtime_link_stderr
        )
        if(NOT runtime_link_status EQUAL 0)
            message(FATAL_ERROR "${linker} runtime-import link failed\n${runtime_link_stdout}${runtime_link_stderr}")
        endif()
        execute_process(
            COMMAND "${runtime_executable}"
            RESULT_VARIABLE runtime_run_status
            OUTPUT_VARIABLE runtime_run_stdout
            ERROR_VARIABLE runtime_run_stderr
            TIMEOUT 15
        )
        if(NOT runtime_run_status EQUAL 0 OR
           NOT "${runtime_run_stdout}" STREQUAL "42\n3.125\ntrue\nfalse\nLinux native output passed\n")
            message(FATAL_ERROR "${linker} runtime-import execution failed (${runtime_run_status})\n${runtime_run_stdout}${runtime_run_stderr}")
        endif()
    endforeach()

    set(numeric_source "${SOURCE_DIR}/tests/native/linux_numeric_output.zp")
    set(numeric_executable "${WORK_DIR}/linux_numeric_output")
    execute_process(
        COMMAND "${ZP}" build "${numeric_source}" -o "${numeric_executable}"
        RESULT_VARIABLE numeric_build_status
        OUTPUT_VARIABLE numeric_build_stdout
        ERROR_VARIABLE numeric_build_stderr
    )
    if(NOT numeric_build_status EQUAL 0)
        message(FATAL_ERROR "Linux numeric output build failed\n${numeric_build_stdout}${numeric_build_stderr}")
    endif()
    execute_process(
        COMMAND "${numeric_executable}"
        RESULT_VARIABLE numeric_run_status
        OUTPUT_VARIABLE numeric_run_stdout
        ERROR_VARIABLE numeric_run_stderr
        TIMEOUT 15
    )
    if(NOT numeric_run_status EQUAL 0 OR
       NOT "${numeric_run_stdout}" STREQUAL "42\n3.125\ntrue\nfalse\nLinux native output passed\n")
        message(FATAL_ERROR "Linux numeric output execution failed (${numeric_run_status})\n${numeric_run_stdout}${numeric_run_stderr}")
    endif()

    set(string_source "${SOURCE_DIR}/tests/native/linux_string_runtime.zp")
    set(string_executable "${WORK_DIR}/linux_string_runtime")
    execute_process(
        COMMAND "${ZP}" build "${string_source}" -o "${string_executable}"
        RESULT_VARIABLE string_build_status
        OUTPUT_VARIABLE string_build_stdout
        ERROR_VARIABLE string_build_stderr
        TIMEOUT 15
    )
    if(NOT string_build_status EQUAL 0)
        message(FATAL_ERROR "Linux string runtime build failed\n${string_build_stdout}${string_build_stderr}")
    endif()
    execute_process(
        COMMAND "${string_executable}"
        RESULT_VARIABLE string_run_status
        OUTPUT_VARIABLE string_run_stdout
        ERROR_VARIABLE string_run_stderr
        TIMEOUT 15
    )
    if(NOT string_run_status EQUAL 0 OR
       NOT "${string_run_stdout}" STREQUAL "native backend\nstring equality passed\nstring inequality passed\n")
        message(FATAL_ERROR "Linux string runtime execution failed (${string_run_status})\n${string_run_stdout}${string_run_stderr}")
    endif()

    set(array_source "${SOURCE_DIR}/tests/native/linux_array_runtime.zp")
    set(array_executable "${WORK_DIR}/linux_array_runtime")
    execute_process(
        COMMAND "${ZP}" build "${array_source}" -o "${array_executable}"
        RESULT_VARIABLE array_build_status
        OUTPUT_VARIABLE array_build_stdout
        ERROR_VARIABLE array_build_stderr
        TIMEOUT 15
    )
    if(NOT array_build_status EQUAL 0)
        message(FATAL_ERROR "Linux array runtime build failed\n${array_build_stdout}${array_build_stderr}")
    endif()
    execute_process(
        COMMAND "${array_executable}"
        RESULT_VARIABLE array_run_status
        OUTPUT_VARIABLE array_run_stdout
        ERROR_VARIABLE array_run_stderr
        TIMEOUT 15
    )
    if(NOT array_run_status EQUAL 0 OR
        NOT "${array_run_stdout}" STREQUAL "3\n20\n42\n4\ntrue\n132\n15\n15\n50\n42\nbeta\n0\n")
        message(FATAL_ERROR "Linux array runtime execution failed (${array_run_status})\n${array_run_stdout}${array_run_stderr}")
    endif()

    set(struct_source "${SOURCE_DIR}/tests/native/linux_struct_runtime.zp")
    set(struct_executable "${WORK_DIR}/linux_struct_runtime")
    execute_process(
        COMMAND "${ZP}" build "${struct_source}" -o "${struct_executable}"
        RESULT_VARIABLE struct_build_status
        OUTPUT_VARIABLE struct_build_stdout
        ERROR_VARIABLE struct_build_stderr
        TIMEOUT 15
    )
    if(NOT struct_build_status EQUAL 0)
        message(FATAL_ERROR "Linux struct runtime build failed\n${struct_build_stdout}${struct_build_stderr}")
    endif()
    execute_process(
        COMMAND "${struct_executable}"
        RESULT_VARIABLE struct_run_status
        OUTPUT_VARIABLE struct_run_stdout
        ERROR_VARIABLE struct_run_stderr
        TIMEOUT 15
    )
    if(NOT struct_run_status EQUAL 0 OR
       NOT "${struct_run_stdout}" STREQUAL "7\n10\nstruct type check passed\n")
        message(FATAL_ERROR "Linux struct runtime execution failed (${struct_run_status})\n${struct_run_stdout}${struct_run_stderr}")
    endif()

    set(json_source "${SOURCE_DIR}/tests/native/linux_json_runtime.zp")
    set(json_executable "${WORK_DIR}/linux_json_runtime")
    execute_process(
        COMMAND "${ZP}" build "${json_source}" -o "${json_executable}"
        RESULT_VARIABLE json_build_status
        OUTPUT_VARIABLE json_build_stdout
        ERROR_VARIABLE json_build_stderr
        TIMEOUT 15
    )
    if(NOT json_build_status EQUAL 0)
        message(FATAL_ERROR "Linux JSON runtime build failed\n${json_build_stdout}${json_build_stderr}")
    endif()
    execute_process(
        COMMAND "${json_executable}"
        RESULT_VARIABLE json_run_status
        OUTPUT_VARIABLE json_run_stdout
        ERROR_VARIABLE json_run_stderr
        TIMEOUT 15
    )
    if(NOT json_run_status EQUAL 0 OR
       NOT "${json_run_stdout}" STREQUAL "true\nfalse\n{\"ok\":true}\n\"hello\"\n3.5\nAda\n3.5\ntrue\n2\n\"second\"\narray\n")
        message(FATAL_ERROR "Linux JSON runtime execution failed (${json_run_status})\n${json_run_stdout}${json_run_stderr}")
    endif()
endif()
