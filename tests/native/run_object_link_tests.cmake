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
    set(linux_executable "${WORK_DIR}/multi_object")
    execute_process(
        COMMAND ld -e __zplus_entry "${a_elf}" "${b_elf}" -o "${linux_executable}"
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
endif()
