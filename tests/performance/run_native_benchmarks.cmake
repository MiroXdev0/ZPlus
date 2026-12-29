if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR must be provided")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(MAKE_DIRECTORY "${WORK_DIR}")

set(benchmarks
    native_integer_loop
    native_nested_loop
    native_sequential_write
    native_framebuffer_write
    native_pointer_traverse
    native_direct_call
    native_indirect_call
    native_memory_copy)

set(report "${WORK_DIR}/native-benchmark-report.txt")
cmake_host_system_information(RESULT machine_name QUERY OS_PLATFORM)
cmake_host_system_information(RESULT processor_name QUERY PROCESSOR_DESCRIPTION)
string(TIMESTAMP benchmark_timestamp "%Y-%m-%dT%H:%M:%SZ" UTC)
file(WRITE "${report}"
    "Z+ native benchmark report\n"
    "machine=${machine_name}\n"
    "computer=$ENV{COMPUTERNAME}\n"
    "processor=${processor_name}\n"
    "timestamp=${benchmark_timestamp}\n"
    "configuration=${BUILD_CONFIG}\n"
    "iterations=9\n")

foreach(benchmark IN LISTS benchmarks)
    set(source "${SOURCE_DIR}/tests/performance/${benchmark}.zp")
    set(executable "${WORK_DIR}/${benchmark}.exe")
    execute_process(
        COMMAND "${ZP}" build "${source}" -o "${executable}"
        RESULT_VARIABLE build_result
        OUTPUT_VARIABLE build_output
        ERROR_VARIABLE build_error
        TIMEOUT 120)
    if(NOT build_result EQUAL 0)
        message(FATAL_ERROR
            "${benchmark} compilation failed:\n${build_output}${build_error}")
    endif()

    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -c
            "import statistics, subprocess, sys, time\nexe=sys.argv[1]\nvalues=[]\nfor _ in range(9):\n t=time.perf_counter(); p=subprocess.run([exe],stdout=subprocess.DEVNULL,stderr=subprocess.PIPE); elapsed=(time.perf_counter()-t)*1000\n if p.returncode != 0: raise SystemExit(p.returncode)\n values.append(elapsed)\nprint(f'{statistics.median(values):.3f}')"
            "${executable}"
        RESULT_VARIABLE run_result
        OUTPUT_VARIABLE run_output
        ERROR_VARIABLE run_error
        TIMEOUT 300)
    if(NOT run_result EQUAL 0)
        message(FATAL_ERROR
            "${benchmark} execution failed:\n${run_output}${run_error}")
    endif()
    string(STRIP "${run_output}" median_ms)
    file(APPEND "${report}" "${benchmark} median_ms=${median_ms}\n")
endforeach()

message(STATUS "Native benchmark report: ${report}")
file(READ "${report}" report_output)
message(STATUS "${report_output}")
