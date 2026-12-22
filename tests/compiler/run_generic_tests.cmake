if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "ZP, SOURCE_DIR, and WORK_DIR must be provided")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

function(run_check source)
    execute_process(
        COMMAND "${ZP}" check "${SOURCE_DIR}/${source}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${source}: check failed\n${output}${error}")
    endif()
endfunction()

function(run_success source expected_output)
    execute_process(
        COMMAND "${ZP}" run "${SOURCE_DIR}/${source}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(NOT status EQUAL 0 OR NOT output STREQUAL expected_output)
        message(FATAL_ERROR
            "${source}: interpreter mismatch (status ${status})\n"
            "expected: [${expected_output}]\nactual: [${output}]\n${error}")
    endif()
endfunction()

function(expect_check_error source pattern)
    execute_process(
        COMMAND "${ZP}" check "${SOURCE_DIR}/${source}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(status EQUAL 0 OR NOT "${output}${error}" MATCHES "${pattern}")
        message(FATAL_ERROR
            "${source}: expected diagnostic matching [${pattern}]\n${output}${error}")
    endif()
endfunction()

function(expect_check_output source pattern)
    execute_process(
        COMMAND "${ZP}" check "${SOURCE_DIR}/${source}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(NOT status EQUAL 0 OR NOT "${output}${error}" MATCHES "${pattern}")
        message(FATAL_ERROR
            "${source}: expected check output matching [${pattern}]\n${output}${error}")
    endif()
endfunction()

function(expect_native_build_error source pattern)
    get_filename_component(source_name "${source}" NAME_WE)
    set(output_path "${WORK_DIR}/${source_name}.exe")
    execute_process(
        COMMAND "${ZP}" build "${SOURCE_DIR}/${source}" -o "${output_path}"
        RESULT_VARIABLE build_status
        OUTPUT_VARIABLE build_output
        ERROR_VARIABLE build_error
        TIMEOUT 40
    )
    file(REMOVE "${output_path}")
    if(build_status EQUAL 0 OR NOT "${build_output}${build_error}" MATCHES "${pattern}")
        message(FATAL_ERROR
            "${source}: expected native build diagnostic matching [${pattern}]\n${build_output}${build_error}")
    endif()
endfunction()

function(expect_runtime_error source pattern)
    execute_process(
        COMMAND "${ZP}" run "${SOURCE_DIR}/${source}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(status EQUAL 0 OR NOT "${output}${error}" MATCHES "${pattern}")
        message(FATAL_ERROR
            "${source}: expected runtime diagnostic matching [${pattern}]\n${output}${error}")
    endif()
endfunction()

function(run_native source expected_output)
    get_filename_component(source_name "${source}" NAME_WE)
    set(output_path "${WORK_DIR}/${source_name}.exe")
    execute_process(
        COMMAND "${ZP}" build "${SOURCE_DIR}/${source}" -o "${output_path}"
        RESULT_VARIABLE build_status
        OUTPUT_VARIABLE build_output
        ERROR_VARIABLE build_error
        TIMEOUT 40
    )
    if(NOT build_status EQUAL 0)
        message(FATAL_ERROR
            "${source}: native build failed\n${build_output}${build_error}")
    endif()
    execute_process(
        COMMAND "${output_path}"
        RESULT_VARIABLE run_status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    file(REMOVE "${output_path}")
    if(NOT run_status EQUAL 0 OR NOT output STREQUAL expected_output)
        message(FATAL_ERROR
            "${source}: native mismatch (status ${run_status})\n"
            "expected: [${expected_output}]\nactual: [${output}]\n${error}")
    endif()
endfunction()

function(expect_native_runtime_error source pattern)
    get_filename_component(source_name "${source}" NAME_WE)
    set(output_path "${WORK_DIR}/${source_name}.exe")
    execute_process(
        COMMAND "${ZP}" build "${SOURCE_DIR}/${source}" -o "${output_path}"
        RESULT_VARIABLE build_status
        OUTPUT_VARIABLE build_output
        ERROR_VARIABLE build_error
        TIMEOUT 40
    )
    if(NOT build_status EQUAL 0)
        message(FATAL_ERROR
            "${source}: native build failed\n${build_output}${build_error}")
    endif()
    execute_process(
        COMMAND "${output_path}"
        RESULT_VARIABLE run_status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    file(REMOVE "${output_path}")
    if(run_status EQUAL 0 OR NOT "${output}${error}" MATCHES "${pattern}")
        message(FATAL_ERROR
            "${source}: expected native runtime diagnostic matching [${pattern}]\n${output}${error}")
    endif()
endfunction()

set(generic_output "ready\ntrue\ndefault\n21\n14\n42\n42\n51\n62\nclass\n9\n")
set(collection_output "2\n8\nlast\n4\ntrue\n1\ntrue\ntrue\ntrue\n42\n7\n42\n0\n")
set(string_output "true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n")

run_check("tests/compiler/generics_smoke.zp")
run_check("tests/compiler/generic_collections.zp")
run_check("tests/compiler/string_subsystem.zp")
run_check("tests/compiler/correctness_definite_assignment_valid.zp")
run_success("tests/compiler/correctness_definite_assignment_valid.zp" "15\n7\n")
run_check("tests/compiler/correctness_return_valid.zp")
run_success("tests/compiler/correctness_return_valid.zp" "10\n30\n")
run_success("tests/compiler/generics_smoke.zp" "${generic_output}")
run_success("tests/compiler/generic_collections.zp" "${collection_output}")
run_success("tests/compiler/string_subsystem.zp" "${string_output}")
run_success("tests/compiler/explicit_generic_empty_array.zp" "0\n")
expect_check_error(
    "tests/compiler/invalid_generic_call.zp"
    "conflicts with parameter type|does not satisfy constraints|cannot infer generic type parameter")
expect_check_error(
    "tests/compiler/invalid_generic_call.zp"
    "constructor argument for field 1 of 'Box'.*expected 'number'")
expect_check_error(
    "tests/compiler/unknown_parameter_boundary.zp"
    "argument 1 has type 'unknown', expected 'number'")
expect_check_error(
    "tests/compiler/unknown_return_boundary.zp"
    "returns 'number' but this return provides 'unknown'")
expect_check_error(
    "tests/compiler/unknown_assignment_boundary.zp"
    "cannot assign 'unknown' to 'number'")
expect_check_error(
    "tests/compiler/unknown_generic_call.zp"
    "generic argument 1 has type 'unknown'")
expect_check_error(
    "tests/compiler/correctness_uninitialized.zp"
    "variable 'value' is used before it has been initialized")
expect_check_error(
    "tests/compiler/correctness_branch_uninitialized.zp"
    "variable 'value' is used before it has been initialized")
expect_check_error(
    "tests/compiler/correctness_loop_uninitialized.zp"
    "variable 'value' is used before it has been initialized")
expect_check_error(
    "tests/compiler/correctness_compound_uninitialized.zp"
    "variable 'value' is used before it has been initialized")
expect_check_error(
    "tests/compiler/correctness_return_missing.zp"
    "does not return a value on every control-flow path")
expect_check_error(
    "tests/compiler/correctness_pointer_address.zp"
    "pointer and reference types are not implemented|address-of and pointer operations are not implemented")
expect_check_error(
    "tests/compiler/correctness_pointer_arrow.zp"
    "pointer-member access with '->' is not implemented")
expect_check_error(
    "tests/compiler/recursive_generic_specialization.zp"
    "recursive generic specialization.*expands its type arguments")
expect_runtime_error(
    "tests/compiler/invalid_generic_map.zp"
    "Map keys and values must have matching lengths")
expect_runtime_error(
    "tests/compiler/invalid_generic_optional.zp"
    "Optional can contain at most one value")
expect_runtime_error(
    "tests/compiler/invalid_generic_queue.zp"
    "cannot dequeue from empty Queue")
expect_runtime_error(
    "tests/compiler/invalid_string_index.zp"
    "code point index is outside the string")
expect_runtime_error(
    "tests/compiler/invalid_string_regex.zp"
    "invalid regular expression")
expect_runtime_error(
    "tests/compiler/invalid_string_base64.zp"
    "base64 data is malformed")
expect_runtime_error(
    "tests/compiler/invalid_string_builder_index.zp"
    "StringBuilder insertion index is outside the parts")

run_check("tests/compiler/function_value_named.zp")
run_success("tests/compiler/function_value_named.zp" "10\n")
run_check("tests/compiler/lambda_value.zp")
run_success("tests/compiler/lambda_value.zp" "20\n")
run_check("tests/compiler/closure_snapshot.zp")
run_success("tests/compiler/closure_snapshot.zp" "15\n")
run_check("tests/compiler/closure_multiple_captures.zp")
run_success("tests/compiler/closure_multiple_captures.zp" "231\n")
run_check("tests/compiler/closure_escape.zp")
run_success("tests/compiler/closure_escape.zp" "42\n")
run_check("tests/compiler/closure_nested_scope.zp")
run_success("tests/compiler/closure_nested_scope.zp" "42\n")
run_check("tests/compiler/optional_value.zp")
run_success("tests/compiler/optional_value.zp" "null\nvalue\n")
expect_check_output(
    "tests/compiler/legacy_block_warning.zp"
    "legacy colon-based block syntax is deprecated")
run_success("tests/compiler/legacy_block_warning.zp" "7\n")
expect_check_output(
    "tests/compiler/legacy_return_arrow.zp"
    "legacy '-> returnType' syntax is deprecated")
expect_check_output(
    "tests/compiler/legacy_return_arrow.zp"
    "legacy colon-based block syntax is deprecated")
run_success("tests/compiler/legacy_return_arrow.zp" "5\n")

if(HOST_WINDOWS)
    run_native("tests/compiler/generics_smoke.zp" "${generic_output}")
    run_native("tests/compiler/generic_collections.zp" "${collection_output}")
    run_native("tests/compiler/string_subsystem.zp" "${string_output}")
    run_native("tests/compiler/correctness_definite_assignment_valid.zp" "15\n7\n")
    run_native("tests/compiler/correctness_return_valid.zp" "10\n30\n")
    run_native("tests/compiler/function_value_named.zp" "10\n")
    run_native("tests/compiler/lambda_value.zp" "20\n")
    run_native("tests/compiler/closure_snapshot.zp" "15\n")
    run_native("tests/compiler/closure_multiple_captures.zp" "231\n")
    expect_native_build_error(
        "tests/compiler/closure_escape.zp"
        "native backend: returning closures from functions is unsupported")
    expect_native_build_error(
        "tests/compiler/closure_nested_scope.zp"
        "native backend: closures in nested scopes are unsupported")
    run_native("tests/compiler/optional_value.zp" "null\nvalue\n")
    expect_native_runtime_error(
        "tests/compiler/invalid_generic_map.zp"
        "Map keys and values must have matching lengths")
    expect_native_runtime_error(
        "tests/compiler/invalid_generic_optional.zp"
        "Optional can contain at most one value")
    expect_native_runtime_error(
        "tests/compiler/invalid_generic_queue.zp"
        "cannot dequeue from empty Queue")
    expect_native_runtime_error(
        "tests/compiler/invalid_string_index.zp"
        "code point index is outside the string")
    expect_native_runtime_error(
        "tests/compiler/invalid_string_regex.zp"
        "invalid regular expression")
    expect_native_runtime_error(
        "tests/compiler/invalid_string_base64.zp"
        "base64 data is malformed")
    expect_native_runtime_error(
        "tests/compiler/invalid_string_builder_index.zp"
        "StringBuilder insertion index is outside the parts")
else()
    run_native("tests/compiler/closure_snapshot.zp" "15\n")
    run_native("tests/compiler/closure_multiple_captures.zp" "231\n")
    run_native("tests/compiler/closure_escape.zp" "42\n")
    run_native("tests/compiler/closure_nested_scope.zp" "42\n")
    run_native("tests/compiler/optional_value.zp" "null\nvalue\n")
    run_native("tests/native/linux_optional_struct.zp"
        "optional empty\noptional present\noptional passed\noptional empty passed\noptional cleared\n")
endif()
