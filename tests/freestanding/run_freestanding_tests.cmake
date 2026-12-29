if(NOT DEFINED ZP)
    message(FATAL_ERROR "ZP is required")
endif()
if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()
if(NOT DEFINED WORK_DIR)
    set(WORK_DIR "${CMAKE_CURRENT_BINARY_DIR}/freestanding-test-output")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

execute_process(
    COMMAND "${ZP}" check "${SOURCE_DIR}/tests/freestanding/fixed_types.zp"
    RESULT_VARIABLE fixed_check
    OUTPUT_VARIABLE fixed_output
    ERROR_VARIABLE fixed_error
)
if(NOT fixed_check EQUAL 0)
    message(FATAL_ERROR "fixed_types check failed:\n${fixed_output}${fixed_error}")
endif()

execute_process(
    COMMAND "${ZP}" check "${SOURCE_DIR}/tests/freestanding/unsafe_intrinsics.zp"
    RESULT_VARIABLE unsafe_check
    OUTPUT_VARIABLE unsafe_output
    ERROR_VARIABLE unsafe_error
)
if(NOT unsafe_check EQUAL 0)
    message(FATAL_ERROR "unsafe intrinsic check failed:\n${unsafe_output}${unsafe_error}")
endif()

foreach(outside unsafe_outside intrinsic_outside)
    execute_process(
        COMMAND "${ZP}" check "${SOURCE_DIR}/tests/freestanding/${outside}.zp"
        RESULT_VARIABLE outside_result
        OUTPUT_QUIET
        ERROR_QUIET
    )
    if(outside_result EQUAL 0)
        message(FATAL_ERROR "${outside}.zp unexpectedly compiled")
    endif()
endforeach()

set(object "${WORK_DIR}/freestanding-fixed-types.o")
execute_process(
    COMMAND "${ZP}" build "${SOURCE_DIR}/tests/freestanding/fixed_types.zp"
        --target x86_64-freestanding --emit-obj -o "${object}"
    RESULT_VARIABLE object_result
    OUTPUT_VARIABLE object_output
    ERROR_VARIABLE object_error
)
if(NOT object_result EQUAL 0)
    message(FATAL_ERROR "freestanding object build failed:\n${object_output}${object_error}")
endif()

file(READ "${object}" elf_magic HEX)
string(SUBSTRING "${elf_magic}" 0 16 elf_magic)
if(NOT elf_magic STREQUAL "7f454c4602010100")
    message(FATAL_ERROR "object is not ELF64 little-endian")
endif()

foreach(fixture lowlevel_memory_intrinsics atomic_intrinsics)
    set(intrinsic_object "${WORK_DIR}/${fixture}.o")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/compiler/${fixture}.zp"
            --target x86_64-freestanding --emit-obj -o "${intrinsic_object}"
        RESULT_VARIABLE intrinsic_result
        OUTPUT_VARIABLE intrinsic_output
        ERROR_VARIABLE intrinsic_error
    )
    if(NOT intrinsic_result EQUAL 0)
        message(FATAL_ERROR
            "freestanding ${fixture} object build failed:\n"
            "${intrinsic_output}${intrinsic_error}")
    endif()
    file(READ "${intrinsic_object}" intrinsic_magic HEX)
    string(SUBSTRING "${intrinsic_magic}" 0 16 intrinsic_magic)
    if(NOT intrinsic_magic STREQUAL "7f454c4602010100")
        message(FATAL_ERROR "freestanding ${fixture} output is not ELF64")
    endif()
endforeach()

set(interrupt_source "${SOURCE_DIR}/tests/freestanding/interrupt_handlers.zp")
execute_process(
    COMMAND "${ZP}" check "${interrupt_source}"
    RESULT_VARIABLE interrupt_check
    OUTPUT_VARIABLE interrupt_check_output
    ERROR_VARIABLE interrupt_check_error
    TIMEOUT 20
)
if(NOT interrupt_check EQUAL 0)
    message(FATAL_ERROR
        "interrupt handler check failed:\n"
        "${interrupt_check_output}${interrupt_check_error}")
endif()

set(interrupt_object "${WORK_DIR}/interrupt-handlers.o")
execute_process(
    COMMAND "${ZP}" build "${interrupt_source}"
        --target x86_64-freestanding --emit-obj -o "${interrupt_object}"
    RESULT_VARIABLE interrupt_build
    OUTPUT_VARIABLE interrupt_output
    ERROR_VARIABLE interrupt_error
    TIMEOUT 40
)
if(NOT interrupt_build EQUAL 0)
    message(FATAL_ERROR
        "freestanding interrupt object build failed:\n"
        "${interrupt_output}${interrupt_error}")
endif()
file(READ "${interrupt_object}" interrupt_hex HEX)
string(TOLOWER "${interrupt_hex}" interrupt_hex)
string(REGEX MATCHALL "48cf" interrupt_returns "${interrupt_hex}")
list(LENGTH interrupt_returns interrupt_return_count)
if(interrupt_return_count LESS 2)
    message(FATAL_ERROR "interrupt handlers do not contain two iretq instructions")
endif()
foreach(required_encoding
        "noErrorCode" "withErrorCode" "virtualizationException"
        "secureNestedPageFault" "withSafeIntrinsics"
        "5051525355565741504151415241534154415541564157"
        "415f415e415d415c415b415a415941585f5e5d5b5a5958"
        "4883e4f0" "480fae0424" "490fae0a" "498b8278000000"
        "4883c40848cf")
    if(required_encoding STREQUAL "noErrorCode" OR
       required_encoding STREQUAL "withErrorCode" OR
       required_encoding STREQUAL "virtualizationException" OR
       required_encoding STREQUAL "secureNestedPageFault" OR
       required_encoding STREQUAL "withSafeIntrinsics")
        string(HEX "${required_encoding}" required_encoding_hex)
    else()
        set(required_encoding_hex "${required_encoding}")
    endif()
    string(FIND "${interrupt_hex}" "${required_encoding_hex}" encoding_offset)
    if(encoding_offset EQUAL -1)
        message(FATAL_ERROR
            "interrupt object is missing required handler or machine encoding ${required_encoding}")
    endif()
endforeach()
foreach(hosted_symbol "zpg_" "zpi_" "malloc" "free" "zplus_runtime")
    string(HEX "${hosted_symbol}" hosted_symbol_hex)
    string(FIND "${interrupt_hex}" "${hosted_symbol_hex}" hosted_symbol_offset)
    if(NOT hosted_symbol_offset EQUAL -1)
        message(FATAL_ERROR
            "interrupt object references hosted runtime symbol text ${hosted_symbol}")
    endif()
endforeach()
foreach(privileged_encoding "fa" "fb")
    string(FIND "${interrupt_hex}" "${privileged_encoding}" encoding_offset)
    if(encoding_offset EQUAL -1)
        message(FATAL_ERROR
            "interrupt object is missing safe privileged intrinsic encoding ${privileged_encoding}")
    endif()
endforeach()

set(hosted_interrupt_object "${WORK_DIR}/hosted-interrupt.obj")
execute_process(
    COMMAND "${ZP}" build "${interrupt_source}"
        --target windows-x86-64 --emit-obj -o "${hosted_interrupt_object}"
    RESULT_VARIABLE hosted_interrupt_result
    OUTPUT_VARIABLE hosted_interrupt_output
    ERROR_VARIABLE hosted_interrupt_error
    TIMEOUT 40
)
file(REMOVE "${hosted_interrupt_object}")
if(hosted_interrupt_result EQUAL 0 OR
   NOT "${hosted_interrupt_output}${hosted_interrupt_error}" MATCHES
       "interrupt handlers require the x86_64-freestanding target")
    message(FATAL_ERROR
        "hosted target did not reject interrupt handlers:\n"
        "${hosted_interrupt_output}${hosted_interrupt_error}")
endif()

execute_process(
    COMMAND "${ZP}" build
        "${SOURCE_DIR}/tests/compiler/raw_allocation.zp"
        --target x86_64-freestanding --emit-obj
        -o "${WORK_DIR}/freestanding-raw-allocation.o"
    RESULT_VARIABLE hosted_allocator_result
    OUTPUT_VARIABLE hosted_allocator_output
    ERROR_VARIABLE hosted_allocator_error
    TIMEOUT 40
)
file(REMOVE "${WORK_DIR}/freestanding-raw-allocation.o")
if(hosted_allocator_result EQUAL 0 OR
   NOT "${hosted_allocator_output}${hosted_allocator_error}" MATCHES
       "hosted raw allocation is unavailable")
    message(FATAL_ERROR
        "freestanding build did not reject hosted allocation:\n"
        "${hosted_allocator_output}${hosted_allocator_error}")
endif()

set(region_source "${SOURCE_DIR}/tests/freestanding/region_allocator.zp")
execute_process(
    COMMAND "${ZP}" build "${region_source}"
        --target x86_64-freestanding --emit-obj -o "${WORK_DIR}/region-allocator.o"
    RESULT_VARIABLE region_build
    OUTPUT_VARIABLE region_output
    ERROR_VARIABLE region_error
    TIMEOUT 40
)
if(NOT region_build EQUAL 0)
    message(FATAL_ERROR
        "freestanding region allocator object build failed:\n"
        "${region_output}${region_error}")
endif()
file(READ "${WORK_DIR}/region-allocator.o" region_hex HEX)
string(TOLOWER "${region_hex}" region_hex)
foreach(hosted_symbol "zpg_raw_alloc" "zpi_raw_alloc" "malloc" "free")
    string(HEX "${hosted_symbol}" hosted_symbol_hex)
    string(FIND "${region_hex}" "${hosted_symbol_hex}" hosted_symbol_offset)
    if(NOT hosted_symbol_offset EQUAL -1)
        message(FATAL_ERROR
            "freestanding region allocator references hosted symbol ${hosted_symbol}")
    endif()
endforeach()

set(executable "${WORK_DIR}/freestanding-fixed-types.elf")
set(entry_object "${WORK_DIR}/freestanding-main.o")
execute_process(
    COMMAND "${ZP}" build "${SOURCE_DIR}/tests/freestanding/freestanding_main.zp"
        --target x86_64-freestanding --emit-obj -o "${entry_object}"
    RESULT_VARIABLE entry_object_result
    OUTPUT_VARIABLE entry_object_output
    ERROR_VARIABLE entry_object_error
)
if(NOT entry_object_result EQUAL 0)
    message(FATAL_ERROR
        "freestanding explicit-main object build failed:\n"
        "${entry_object_output}${entry_object_error}")
endif()

if(WIN32)
    find_program(
        lld
        NAMES ld.lld ld.lld.exe
        HINTS "$ENV{ProgramFiles}/LLVM/bin"
        NO_CACHE
    )
    if(NOT lld)
        find_program(gnu_ld NAMES ld ld.exe NO_CACHE)
        if(gnu_ld)
            execute_process(
                COMMAND "${gnu_ld}" -V
                RESULT_VARIABLE gnu_ld_result
                OUTPUT_VARIABLE gnu_ld_output
                ERROR_VARIABLE gnu_ld_error
            )
            if(gnu_ld_result EQUAL 0 AND
               "${gnu_ld_output}${gnu_ld_error}" MATCHES "elf_x86_64")
                set(lld "${gnu_ld}")
            endif()
        endif()
    endif()
else()
    find_program(lld NAMES ld.lld ld NO_CACHE)
endif()
if(lld)
    if(WIN32)
        find_program(gnu_ld_probe NAMES ld ld.exe NO_CACHE)
        if(gnu_ld_probe)
            execute_process(
                COMMAND "${gnu_ld_probe}" -V
                RESULT_VARIABLE gnu_ld_probe_result
                OUTPUT_VARIABLE gnu_ld_probe_output
                ERROR_VARIABLE gnu_ld_probe_error
            )
            if(gnu_ld_probe_result EQUAL 0 AND
               NOT "${gnu_ld_probe_output}${gnu_ld_probe_error}" MATCHES "elf_x86_64")
                execute_process(
                    COMMAND "${ZP}" link "${object}"
                        --target x86_64-freestanding
                        --entry __zplus_entry
                        --linker gnu
                        -o "${WORK_DIR}/incompatible-gnu-output.elf"
                    RESULT_VARIABLE incompatible_link_result
                    OUTPUT_VARIABLE incompatible_link_output
                    ERROR_VARIABLE incompatible_link_error
                )
                if(incompatible_link_result EQUAL 0)
                    message(FATAL_ERROR
                        "zp link accepted a GNU linker that cannot emit ELF64")
                endif()
            endif()
        endif()
    endif()

    execute_process(
        COMMAND "${lld}" -e kmain -nostdlib -static -no-pie
            -o "${executable}" "${object}"
        RESULT_VARIABLE executable_result
        OUTPUT_QUIET
        ERROR_VARIABLE executable_error
    )
    if(NOT executable_result EQUAL 0)
        message(FATAL_ERROR "freestanding ELF link failed:\n${executable_error}")
    endif()
    file(READ "${executable}" executable_magic HEX)
    string(SUBSTRING "${executable_magic}" 0 16 executable_magic)
    if(NOT executable_magic STREQUAL "7f454c4602010100")
        message(FATAL_ERROR "linked executable is not ELF64")
    endif()

    set(entry_executable "${WORK_DIR}/freestanding-main.elf")
    execute_process(
        COMMAND "${lld}" -e main -nostdlib -static -no-pie
            -o "${entry_executable}" "${entry_object}"
        RESULT_VARIABLE entry_link_result
        OUTPUT_VARIABLE entry_link_output
        ERROR_VARIABLE entry_link_error
    )
    if(NOT entry_link_result EQUAL 0)
        message(FATAL_ERROR
            "freestanding explicit-main link failed:\n"
            "${entry_link_output}${entry_link_error}")
    endif()
    file(READ "${entry_executable}" entry_executable_magic HEX)
    string(SUBSTRING "${entry_executable_magic}" 0 16 entry_executable_magic)
    if(NOT entry_executable_magic STREQUAL "7f454c4602010100")
        message(FATAL_ERROR "freestanding explicit-main output is not ELF64")
    endif()

    foreach(fixture link_provider link_entry)
        set(fixture_object "${WORK_DIR}/${fixture}.o")
        execute_process(
            COMMAND "${ZP}" build "${SOURCE_DIR}/tests/freestanding/${fixture}.zp"
                --target x86_64-freestanding --emit-obj -o "${fixture_object}"
            RESULT_VARIABLE fixture_result
            OUTPUT_VARIABLE fixture_output
            ERROR_VARIABLE fixture_error
        )
        if(NOT fixture_result EQUAL 0)
            message(FATAL_ERROR
                "freestanding ${fixture} object build failed:\n"
                "${fixture_output}${fixture_error}")
        endif()
    endforeach()

    set(link_objects "${WORK_DIR}/link_entry.o")
    set(link_libraries)
    find_program(freestanding_ar NAMES llvm-ar ar)
    if(freestanding_ar)
        set(provider_archive "${WORK_DIR}/liblink_provider.a")
        execute_process(
            COMMAND "${freestanding_ar}" rcs "${provider_archive}"
                "${WORK_DIR}/link_provider.o"
            RESULT_VARIABLE archive_result
            OUTPUT_VARIABLE archive_output
            ERROR_VARIABLE archive_error
        )
        if(NOT archive_result EQUAL 0)
            message(FATAL_ERROR
                "freestanding static library creation failed:\n"
                "${archive_output}${archive_error}")
        endif()
        list(APPEND link_libraries "${provider_archive}")
    else()
        list(APPEND link_objects "${WORK_DIR}/link_provider.o")
    endif()
    set(link_entry_symbol "kmain")
    if(WIN32)
        find_program(
            freestanding_cc
            NAMES clang clang.exe
            HINTS "$ENV{ProgramFiles}/LLVM/bin"
            NO_CACHE
        )
        set(freestanding_target_args --target=x86_64-unknown-none-elf)
    else()
        find_program(freestanding_cc NAMES cc gcc clang)
        set(freestanding_target_args)
    endif()
    if(freestanding_cc)
        set(c_object "${WORK_DIR}/external-c.o")
        execute_process(
            COMMAND "${freestanding_cc}" ${freestanding_target_args}
                -ffreestanding -fno-stack-protector -fno-pic
                -fno-asynchronous-unwind-tables
                -c "${SOURCE_DIR}/tests/freestanding/external.c" -o "${c_object}"
            RESULT_VARIABLE c_compile_result
            OUTPUT_VARIABLE c_compile_output
            ERROR_VARIABLE c_compile_error
        )
        if(NOT c_compile_result EQUAL 0)
            message(FATAL_ERROR
                "freestanding C fixture compilation failed:\n"
                "${c_compile_output}${c_compile_error}")
        endif()
        set(assembly_object "${WORK_DIR}/external-entry.o")
        execute_process(
            COMMAND "${freestanding_cc}" ${freestanding_target_args}
                -c "${SOURCE_DIR}/tests/freestanding/entry.S" -o "${assembly_object}"
            RESULT_VARIABLE assembly_result
            OUTPUT_VARIABLE assembly_output
            ERROR_VARIABLE assembly_error
        )
        if(NOT assembly_result EQUAL 0)
            message(FATAL_ERROR
                "freestanding assembly fixture compilation failed:\n"
                "${assembly_output}${assembly_error}")
        endif()
        list(APPEND link_objects "${c_object}" "${assembly_object}")
        set(link_entry_symbol "_start")
    elseif(WIN32)
        set(c_provider_object "${WORK_DIR}/link_c_provider.o")
        execute_process(
            COMMAND "${ZP}" build
                "${SOURCE_DIR}/tests/freestanding/link_c_provider.zp"
                --target x86_64-freestanding --emit-obj -o "${c_provider_object}"
            RESULT_VARIABLE c_provider_result
            OUTPUT_VARIABLE c_provider_output
            ERROR_VARIABLE c_provider_error
        )
        if(NOT c_provider_result EQUAL 0)
            message(FATAL_ERROR
                "freestanding C-provider object build failed:\n"
                "${c_provider_output}${c_provider_error}")
        endif()
        list(APPEND link_objects "${c_provider_object}")
    else()
        message(FATAL_ERROR "a compatible C compiler is required for freestanding C interop coverage")
    endif()

    set(driver_executable "${WORK_DIR}/freestanding-linked.elf")
    set(link_command "${ZP}" link ${link_objects})
    foreach(library IN LISTS link_libraries)
        list(APPEND link_command --library "${library}")
    endforeach()
    list(APPEND link_command
        --target x86_64-freestanding
        --entry "${link_entry_symbol}"
        --linker "${lld}"
        --linker-script "${SOURCE_DIR}/tests/freestanding/linker.ld"
        --linker-arg "--build-id=none"
        --library-path "${WORK_DIR}"
        -o "${driver_executable}")
    execute_process(
        COMMAND ${link_command}
        RESULT_VARIABLE driver_link_result
        OUTPUT_VARIABLE driver_link_output
        ERROR_VARIABLE driver_link_error
    )
    if(NOT driver_link_result EQUAL 0)
        message(FATAL_ERROR
            "zp link freestanding integration failed:\n"
            "${driver_link_output}${driver_link_error}")
    endif()

    if(link_libraries)
        set(unresolved_output "${WORK_DIR}/freestanding-unresolved.elf")
        set(unresolved_command
            "${ZP}" link ${link_objects}
            --target x86_64-freestanding
            --entry "${link_entry_symbol}"
            --linker "${lld}"
            --linker-script "${SOURCE_DIR}/tests/freestanding/linker.ld"
            -o "${unresolved_output}")
        execute_process(
            COMMAND ${unresolved_command}
            RESULT_VARIABLE unresolved_result
            OUTPUT_VARIABLE unresolved_stdout
            ERROR_VARIABLE unresolved_stderr
        )
        if(unresolved_result EQUAL 0 OR
           "${unresolved_stdout}${unresolved_stderr}" STREQUAL "")
            message(FATAL_ERROR
                "freestanding unresolved external symbol was not diagnosed")
        endif()
    endif()

    set(duplicate_objects
        "${WORK_DIR}/link_entry.o"
        "${WORK_DIR}/link_provider.o"
        "${WORK_DIR}/link_provider.o")
    foreach(object IN LISTS link_objects)
        if(NOT object STREQUAL "${WORK_DIR}/link_entry.o" AND
           NOT object STREQUAL "${WORK_DIR}/link_provider.o")
            list(APPEND duplicate_objects "${object}")
        endif()
    endforeach()
    set(duplicate_output "${WORK_DIR}/freestanding-duplicate.elf")
    execute_process(
        COMMAND "${ZP}" link ${duplicate_objects}
            --target x86_64-freestanding
            --entry "${link_entry_symbol}"
            --linker "${lld}"
            --linker-script "${SOURCE_DIR}/tests/freestanding/linker.ld"
            -o "${duplicate_output}"
        RESULT_VARIABLE duplicate_result
        OUTPUT_VARIABLE duplicate_stdout
        ERROR_VARIABLE duplicate_stderr
    )
    if(duplicate_result EQUAL 0 OR
       "${duplicate_stdout}${duplicate_stderr}" STREQUAL "")
        message(FATAL_ERROR
            "freestanding duplicate symbol was not diagnosed")
    endif()

    set(direct_build_executable "${WORK_DIR}/freestanding-direct-build.elf")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/freestanding/freestanding_main.zp"
            --target x86_64-freestanding
            --entry main
            --linker "${lld}"
            --linker-script "${SOURCE_DIR}/tests/freestanding/linker.ld"
            --linker-arg "--build-id=none"
            --nostdlib
            --no-stack-protector
            -o "${direct_build_executable}"
        RESULT_VARIABLE direct_build_result
        OUTPUT_VARIABLE direct_build_output
        ERROR_VARIABLE direct_build_error
    )
    if(NOT direct_build_result EQUAL 0)
        message(FATAL_ERROR
            "direct freestanding zp build failed:\n"
            "${direct_build_output}${direct_build_error}")
    endif()

    set(inline_asm_executable "${WORK_DIR}/inline-asm-native.exe")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/freestanding/inline_asm.zp"
            -o "${inline_asm_executable}"
        RESULT_VARIABLE inline_asm_build_result
        OUTPUT_VARIABLE inline_asm_build_output
        ERROR_VARIABLE inline_asm_build_error
    )
    if(NOT inline_asm_build_result EQUAL 0)
        message(FATAL_ERROR
            "inline assembly native build failed:\n"
            "${inline_asm_build_output}${inline_asm_build_error}")
    endif()
    if(HOST_WINDOWS)
        execute_process(
            COMMAND "${inline_asm_executable}"
            RESULT_VARIABLE inline_asm_run_result
            OUTPUT_VARIABLE inline_asm_run_output
            ERROR_VARIABLE inline_asm_run_error
        )
        if(NOT inline_asm_run_result EQUAL 0 OR
           NOT inline_asm_run_output STREQUAL "40\n")
            message(FATAL_ERROR
                "inline assembly native execution failed:\n"
                "${inline_asm_run_output}${inline_asm_run_error}")
        endif()
    endif()

    set(inline_asm_negative_cases
        "invalid_inline_asm_unsafe.zp|unsafe"
        "invalid_inline_asm_instruction.zp|unsupported inline assembly instruction"
        "invalid_inline_asm_clobber.zp|unsupported inline assembly clobber"
        "invalid_inline_asm_output.zp|output constraint requires a pointer")
    foreach(case IN LISTS inline_asm_negative_cases)
        string(REPLACE "|" ";" case_parts "${case}")
        list(GET case_parts 0 case_file)
        list(GET case_parts 1 case_text)
        execute_process(
            COMMAND "${ZP}" check
                "${SOURCE_DIR}/tests/freestanding/${case_file}"
            RESULT_VARIABLE negative_result
            OUTPUT_VARIABLE negative_stdout
            ERROR_VARIABLE negative_stderr
        )
        if(negative_result EQUAL 0)
            message(FATAL_ERROR
                "inline assembly negative case unexpectedly passed: ${case_file}")
        endif()
        if(NOT "${negative_stdout}${negative_stderr}" MATCHES "${case_text}")
            message(FATAL_ERROR
                "inline assembly negative diagnostic mismatch: ${case_file}")
        endif()
    endforeach()

    set(globals_object "${WORK_DIR}/globals-and-sections.o")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/freestanding/globals_and_sections.zp"
            --target x86_64-freestanding
            --emit-obj
            -o "${globals_object}"
        RESULT_VARIABLE globals_build_result
        OUTPUT_VARIABLE globals_build_output
        ERROR_VARIABLE globals_build_error
    )
    if(NOT globals_build_result EQUAL 0)
        message(FATAL_ERROR
            "source global/section object build failed:\n"
            "${globals_build_output}${globals_build_error}")
    endif()

    find_program(elf_reader NAMES readelf llvm-readelf)
    if(NOT elf_reader)
        message(FATAL_ERROR "readelf or llvm-readelf is required for ELF verification")
    endif()
    execute_process(
        COMMAND "${elf_reader}" -S -s "${globals_object}"
        RESULT_VARIABLE globals_inspect_result
        OUTPUT_VARIABLE globals_inspect_output
        ERROR_VARIABLE globals_inspect_error
    )
    if(NOT globals_inspect_result EQUAL 0)
        message(FATAL_ERROR
            "failed to inspect source-global ELF object:\n"
            "${globals_inspect_output}${globals_inspect_error}")
    endif()
    foreach(global_section IN ITEMS ".rodata.custom" ".bss.custom")
        if(NOT globals_inspect_output MATCHES "${global_section}")
            message(FATAL_ERROR
                "source global object missing section ${global_section}")
        endif()
    endforeach()
    foreach(global_symbol IN ITEMS "mutableGlobal" "readOnlyGlobal" "zeroGlobal" "alignedGlobal")
        if(NOT globals_inspect_output MATCHES "${global_symbol}")
            message(FATAL_ERROR
                "source global object missing symbol ${global_symbol}")
        endif()
    endforeach()
    execute_process(
        COMMAND "${elf_reader}" -h -l -S -s -r "${driver_executable}"
        RESULT_VARIABLE inspect_result
        OUTPUT_VARIABLE inspect_output
        ERROR_VARIABLE inspect_error
    )
    if(NOT inspect_result EQUAL 0)
        message(FATAL_ERROR
            "failed to inspect linked freestanding ELF:\n"
            "${inspect_output}${inspect_error}")
    endif()
    if(NOT inspect_output MATCHES "Entry point address:[ \t]+0x[1-9a-fA-F][0-9a-fA-F]*")
        message(FATAL_ERROR "linked freestanding ELF has no non-zero entry address")
    endif()
    if(NOT inspect_output MATCHES "0000000000400000" AND
       NOT inspect_output MATCHES "00400000")
        message(FATAL_ERROR
            "linker script did not place the first output section at 0x400000")
    endif()
    if(NOT WIN32 AND NOT inspect_output MATCHES "\\.bss")
        message(FATAL_ERROR "linked ELF is missing the zero-initialized C global section")
    endif()
    if(inspect_output MATCHES "INTERP")
        message(FATAL_ERROR "freestanding ELF unexpectedly has an interpreter segment")
    endif()
    file(READ "${direct_build_executable}" direct_build_magic HEX)
    string(SUBSTRING "${direct_build_magic}" 0 16 direct_build_magic)
    if(NOT direct_build_magic STREQUAL "7f454c4602010100")
        message(FATAL_ERROR "direct freestanding build did not produce ELF64")
    endif()

    find_program(elf_nm NAMES nm llvm-nm)
    if(elf_nm)
        execute_process(
            COMMAND "${elf_nm}" -u "${driver_executable}"
            RESULT_VARIABLE undefined_result
            OUTPUT_VARIABLE undefined_output
            ERROR_VARIABLE undefined_error
        )
        if(NOT undefined_result EQUAL 0 OR NOT undefined_output STREQUAL "")
            message(FATAL_ERROR
                "freestanding ELF has undefined symbols:\n"
                "${undefined_output}${undefined_error}")
        endif()
    endif()

    if(NOT WIN32)
        execute_process(
            COMMAND "${driver_executable}"
            RESULT_VARIABLE run_result
            OUTPUT_VARIABLE run_output
            ERROR_VARIABLE run_error
        )
        if(NOT run_result EQUAL 0)
            message(FATAL_ERROR
                "freestanding ELF executable returned ${run_result}:\n"
                "${run_output}${run_error}")
        endif()
    endif()
endif()

set(kernel_style_object "${WORK_DIR}/kernel-style.o")
execute_process(
    COMMAND "${ZP}" build "${SOURCE_DIR}/tests/freestanding/kernel_style.zp"
        --target x86_64-freestanding --emit-obj -o "${kernel_style_object}"
    RESULT_VARIABLE kernel_style_result
    OUTPUT_VARIABLE kernel_style_output
    ERROR_VARIABLE kernel_style_error
)
if(NOT kernel_style_result EQUAL 0)
    message(FATAL_ERROR
        "freestanding kernel-style object build failed:\n"
        "${kernel_style_output}${kernel_style_error}")
endif()
file(READ "${kernel_style_object}" kernel_style_hex HEX)
string(SUBSTRING "${kernel_style_hex}" 0 16 kernel_style_magic)
if(NOT kernel_style_magic STREQUAL "7f454c4602010100")
    message(FATAL_ERROR "freestanding kernel-style output is not ELF64")
endif()
foreach(hosted_symbol "zpg_" "zpi_" "malloc" "free" "zplus_runtime")
    string(HEX "${hosted_symbol}" hosted_symbol_hex)
    string(FIND "${kernel_style_hex}" "${hosted_symbol_hex}" hosted_symbol_offset)
    if(NOT hosted_symbol_offset EQUAL -1)
        message(FATAL_ERROR
            "kernel-style object references hosted runtime symbol text ${hosted_symbol}")
    endif()
endforeach()
find_program(kernel_nm NAMES nm llvm-nm)
if(kernel_nm)
    execute_process(
        COMMAND "${kernel_nm}" -u "${kernel_style_object}"
        RESULT_VARIABLE kernel_nm_result
        OUTPUT_VARIABLE kernel_nm_output
        ERROR_VARIABLE kernel_nm_error
    )
    if(NOT kernel_nm_result EQUAL 0 OR
       kernel_nm_output MATCHES "zpg_|zpi_|malloc|free|zplus_runtime")
        message(FATAL_ERROR
            "kernel-style object has unexpected undefined symbols:\n"
            "${kernel_nm_output}${kernel_nm_error}")
    endif()
    foreach(required_external
            "kernel_serial_report" "c_read_global" "c_write_global" "c_apply")
        string(FIND "${kernel_nm_output}" "${required_external}" external_offset)
        if(external_offset EQUAL -1)
            message(FATAL_ERROR
                "kernel-style object is missing expected external symbol ${required_external}")
        endif()
    endforeach()
endif()

execute_process(
    COMMAND "${ZP}" check "${SOURCE_DIR}/tests/native/functions.zp"
    RESULT_VARIABLE hosted_check
    OUTPUT_VARIABLE hosted_output
    ERROR_VARIABLE hosted_error
)
if(NOT hosted_check EQUAL 0)
    message(FATAL_ERROR "hosted regression check failed:\n${hosted_output}${hosted_error}")
endif()
