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

function(run_interpreter_exit source expected_exit expected_output)
    execute_process(
        COMMAND "${ZP}" run "${SOURCE_DIR}/${source}"
        RESULT_VARIABLE run_status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(NOT "${run_status}" STREQUAL "${expected_exit}" OR
       NOT output STREQUAL expected_output)
        message(FATAL_ERROR
            "${source}: interpreter exit mismatch (status ${run_status})\n"
            "expected status: ${expected_exit}\n"
            "expected output: [${expected_output}]\nactual: [${output}]\n${error}")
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

function(run_native_exit source expected_exit expected_output)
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
    if(NOT "${run_status}" STREQUAL "${expected_exit}" OR
       NOT output STREQUAL expected_output)
        message(FATAL_ERROR
            "${source}: native exit mismatch (status ${run_status})\n"
            "expected status: ${expected_exit}\n"
            "expected output: [${expected_output}]\nactual: [${output}]\n${error}")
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
run_check("tests/compiler/generic_combined_constraints.zp")
run_check("tests/compiler/tuples.zp")
run_check("tests/compiler/pointer_dereference.zp")
run_success("tests/compiler/pointer_dereference.zp" "42\n255\n2.5\n")
run_check("tests/compiler/pointer_assignment_reassignment.zp")
run_success("tests/compiler/pointer_assignment_reassignment.zp"
    "7\n9\n11\n13\n13\n")
run_check("tests/compiler/pointer_dereference_address.zp")
run_success("tests/compiler/pointer_dereference_address.zp" "42\n42\n")
run_check("tests/compiler/pointer_boolean_store.zp")
run_success("tests/compiler/pointer_boolean_store.zp" "true\n77\n")
run_check("tests/compiler/pointer_address_lvalues.zp")
run_success("tests/compiler/pointer_address_lvalues.zp" "99\n42\n")
run_check("tests/compiler/managed_aggregate_pointer_alias.zp")
run_success("tests/compiler/managed_aggregate_pointer_alias.zp"
    "42\n51\n77\n")
run_check("tests/compiler/native_aggregate_copy.zp")
run_success("tests/compiler/native_aggregate_copy.zp"
    "7\ntrue\n305419896\n91\n4660\n55\n77\n55\n55\n88\ntrue\n1234\n91\n")
expect_runtime_error("tests/compiler/invalid_managed_array_pointer_bounds.zp"
    "out of bounds for array of length 1")
run_check("tests/compiler/native_aggregate_local_values.zp")
run_success("tests/compiler/native_aggregate_local_values.zp"
    "7\n30\ntrue\n91\n4660\n7\n9\n30\n55\n4660\n77\n202\n7\n11\n17\nfalse\n")
run_check("tests/compiler/native_aggregate_parameter_by_value.zp")
run_success("tests/compiler/native_aggregate_parameter_by_value.zp"
    "55\n7\n30\n91\n4660\n14\n1\n14\n1\n14\n1\n21\n1\n")
expect_check_error(
    "tests/compiler/invalid_native_aggregate_parameter_mismatch.zp"
    "argument 1 has type 'number', expected 'Box'")
run_check("tests/compiler/native_aggregate_return_by_value.zp")
run_success("tests/compiler/native_aggregate_return_by_value.zp"
    "7\n30\n91\n4660\n7\n30\n91\n4660\n")
run_check("tests/compiler/native_aggregate_return_one_byte.zp")
run_success("tests/compiler/native_aggregate_return_one_byte.zp"
    "1\n1\n9\n1\n")
run_check("tests/compiler/native_aggregate_return_sizes.zp")
set(native_aggregate_return_sizes_output
    "1\n2\n3\n4\n5\n4\n5\n6\n6\n7\n7\n8\n9\n8\n10\n11\n12\n9\n10\n10\n11\n11\n12\n13\n12\n13\n13\n14\n15\n14\n15\n16\n15\n16\n17\n18\n16\n17\n")
run_success("tests/compiler/native_aggregate_return_sizes.zp"
    "${native_aggregate_return_sizes_output}")
run_check("tests/compiler/native_aggregate_return_paths.zp")
run_success("tests/compiler/native_aggregate_return_paths.zp"
    "1\n99\n11\n22\n7\n33\n33\n55\n66\n77\n88\n")
expect_check_error(
    "tests/compiler/invalid_native_aggregate_return_type.zp"
    "function 'create' returns 'Box' but this return provides 'number'")
expect_check_error(
    "tests/compiler/invalid_c_aggregate_parameter.zp"
    "'struct' declarations must be inside")
expect_check_error(
    "tests/compiler/invalid_c_aggregate_return.zp"
    "'struct' declarations must be inside")
expect_check_error(
    "tests/compiler/invalid_foreign_struct_scope.zp"
    "'extern struct' declarations are only allowed at module scope")
expect_check_error(
    "tests/compiler/invalid_foreign_struct_alignment.zp"
    "struct alignment must be a representable positive power of two")
expect_check_error(
    "tests/compiler/invalid_external_function_alias.zp"
    "external function name must be a string literal")
expect_check_error(
    "tests/compiler/invalid_external_struct_alias.zp"
    "external struct name must be a string literal")
run_check("tests/compiler/extern_function.zp")
run_check("tests/compiler/function_pointer_basic.zp")
run_success("tests/compiler/function_pointer_basic.zp" "42\n43\n45\n")
run_native("tests/compiler/function_pointer_basic.zp" "42\n43\n45\n")
run_native("tests/compiler/function_pointer_levels.zp" "42\n42\n")
run_check("tests/compiler/function_pointer_struct.zp")
run_success("tests/compiler/function_pointer_struct.zp" "42\n")
run_native("tests/compiler/function_pointer_struct.zp" "42\n")
run_native_exit("tests/compiler/function_pointer_exit.zp" 42 "")
expect_check_error(
    "tests/compiler/invalid_function_pointer_signature.zp"
    "cannot assign|conflicts|expected")
expect_runtime_error(
    "tests/compiler/function_pointer_null.zp"
    "cannot call a null function pointer")
if(WIN32)
    expect_native_runtime_error(
        "tests/compiler/function_pointer_null.zp"
        "attempted to call an invalid, expired, or incompatible function value")
endif()
run_check("tests/compiler/extern_function_pointer.zp")
run_check("tests/compiler/extern_systemv_function_pointer.zp")
run_check("tests/compiler/extern_microsoft_function_pointer.zp")
if(WIN32)
    expect_native_build_error(
        "tests/compiler/extern_systemv_function_pointer.zp"
        "System V AMD64 calling convention cannot be used")
else()
    expect_native_build_error(
        "tests/compiler/extern_microsoft_function_pointer.zp"
        "Microsoft x64 calling convention cannot be used")
endif()
expect_check_error(
    "tests/compiler/invalid_extern_nested.zp"
    "'extern' function declarations are only allowed at module scope")
set(extern_object "${WORK_DIR}/extern-function.obj")
execute_process(
    COMMAND "${ZP}" build "${SOURCE_DIR}/tests/compiler/extern_function.zp"
        --emit-obj -o "${extern_object}"
    RESULT_VARIABLE extern_build
    OUTPUT_VARIABLE extern_output
    ERROR_VARIABLE extern_error
    TIMEOUT 40
)
if(NOT extern_build EQUAL 0)
    message(FATAL_ERROR "extern object build failed:\n${extern_output}${extern_error}")
endif()
file(READ "${extern_object}" extern_hex HEX)
string(TOLOWER "${extern_hex}" extern_hex)
string(HEX "zplus_test_external_add" extern_symbol_hex)
string(FIND "${extern_hex}" "${extern_symbol_hex}" extern_symbol_offset)
if(extern_symbol_offset EQUAL -1)
    message(FATAL_ERROR "extern object is missing external symbol relocation")
endif()
set(extern_pointer_object "${WORK_DIR}/extern-function-pointer.obj")
execute_process(
    COMMAND "${ZP}" build "${SOURCE_DIR}/tests/compiler/extern_function_pointer.zp"
        --emit-obj -o "${extern_pointer_object}"
    RESULT_VARIABLE extern_pointer_build
    OUTPUT_VARIABLE extern_pointer_output
    ERROR_VARIABLE extern_pointer_error
    TIMEOUT 40
)
if(NOT extern_pointer_build EQUAL 0)
    message(FATAL_ERROR
        "extern function-pointer object build failed:\n"
        "${extern_pointer_output}${extern_pointer_error}")
endif()
file(READ "${extern_pointer_object}" extern_pointer_hex HEX)
string(TOLOWER "${extern_pointer_hex}" extern_pointer_hex)
string(HEX "zplus_test_external_add" extern_pointer_symbol_hex)
string(FIND "${extern_pointer_hex}" "${extern_pointer_symbol_hex}"
    extern_pointer_symbol_offset)
if(extern_pointer_symbol_offset EQUAL -1)
    message(FATAL_ERROR "extern function-pointer object is missing external symbol relocation")
endif()
if(WIN32)
    set(explicit_microsoft_object "${WORK_DIR}/extern-microsoft-function-pointer.obj")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/compiler/extern_microsoft_function_pointer.zp"
            --emit-obj -o "${explicit_microsoft_object}"
        RESULT_VARIABLE explicit_microsoft_build
        OUTPUT_VARIABLE explicit_microsoft_output
        ERROR_VARIABLE explicit_microsoft_error
        TIMEOUT 40
    )
    if(NOT explicit_microsoft_build EQUAL 0)
        message(FATAL_ERROR
            "explicit Microsoft extern object build failed:\n"
            "${explicit_microsoft_output}${explicit_microsoft_error}")
    endif()
else()
    set(explicit_systemv_object "${WORK_DIR}/extern-systemv-function-pointer.obj")
    execute_process(
        COMMAND "${ZP}" build
            "${SOURCE_DIR}/tests/compiler/extern_systemv_function_pointer.zp"
            --emit-obj -o "${explicit_systemv_object}"
        RESULT_VARIABLE explicit_systemv_build
        OUTPUT_VARIABLE explicit_systemv_output
        ERROR_VARIABLE explicit_systemv_error
        TIMEOUT 40
    )
    if(NOT explicit_systemv_build EQUAL 0)
        message(FATAL_ERROR
            "explicit System V extern object build failed:\n"
            "${explicit_systemv_output}${explicit_systemv_error}")
    endif()
endif()
run_check("tests/compiler/pointer_arithmetic.zp")
run_success(
    "tests/compiler/pointer_arithmetic.zp"
    "33\n33\n1\n-1\nfalse\nfalse\ntrue\ntrue\ntrue\n")
run_check("tests/compiler/atomic_intrinsics.zp")
run_success("tests/compiler/atomic_intrinsics.zp" "true\n10\n11\n12\n14\n11\n2\n3\n0\n0\n1\n7\n")
run_native("tests/compiler/atomic_intrinsics.zp" "true\n10\n11\n12\n14\n11\n2\n3\n0\n0\n1\n7\n")
run_check("tests/compiler/lowlevel_memory_intrinsics.zp")
run_success("tests/compiler/lowlevel_memory_intrinsics.zp" "0\n-2\n18446744073709551615\n72623859790382856\n217304205466535688\n")
run_native("tests/compiler/lowlevel_memory_intrinsics.zp" "0\n-2\n18446744073709551615\n72623859790382856\n217304205466535688\n")
run_check("tests/compiler/raw_allocation.zp")
run_success("tests/compiler/raw_allocation.zp"
    "true\n305419896\n287454020\n0\n0\n90\n305419896\n287454020\ntrue\ntrue\ntrue\n10\n15\n42\ntrue\n")
run_check("tests/compiler/aggregate_layout.zp")
run_success("tests/compiler/aggregate_layout.zp"
    "1\n8\n8\n4\n4\n5\n1\n1\n16\n16\n12\n2\n32\n16\n16\n40\n4\n16\n24\n8\n8\n7\n9\n305419896\n21\n287454020\n4660\n2\ntrue\n")
run_check("tests/compiler/freestanding_region_allocator.zp")
run_success("tests/compiler/freestanding_region_allocator.zp"
    "true\ntrue\n77\ntrue\n80\ntrue\nfalse\ntrue\ntrue\ntrue\n")
expect_check_error("tests/compiler/invalid_field_alignment.zp"
    "field 'value' alignment must be a representable positive power of two")
expect_check_error("tests/compiler/invalid_layout_overflow.zp"
    "fixed array layout size overflow")
expect_check_error("tests/compiler/invalid_native_alignment.zp"
    "struct alignment must be a representable positive power of two")
expect_check_error("tests/compiler/invalid_recursive_native_layout.zp"
    "recursive by-value struct layout")
expect_check_error("tests/compiler/invalid_interrupt_return.zp"
    "interrupt handlers must return 'void'")
expect_check_error("tests/compiler/invalid_interrupt_error_code.zp"
    "optional hardware error-code parameter must be u64")
expect_check_error("tests/compiler/invalid_interrupt_vector_pair.zp"
    "interrupt vector requires one u64 hardware error-code parameter")
expect_check_error("tests/compiler/invalid_interrupt_missing_error_code.zp"
    "interrupt vector does not push a hardware error code")
expect_check_error("tests/compiler/invalid_interrupt_vector20_error_code.zp"
    "interrupt vector does not push a hardware error code")
expect_check_error("tests/compiler/invalid_interrupt_unbound_error_code.zp"
    "an interrupt handler with an error-code parameter must declare its vector")
expect_check_error("tests/compiler/invalid_interrupt_duplicate_vector.zp"
    "interrupt vector 32 is already assigned")
expect_check_error("tests/compiler/invalid_interrupt_vector_range.zp"
    "interrupt vector must be an integer from 0 through 255")
expect_check_error("tests/compiler/invalid_interrupt_nested.zp"
    "'fn' declarations may only appear directly inside the program's start block or a namespace|interrupt handlers must be declared at module scope")
expect_check_error("tests/compiler/invalid_interrupt_call.zp"
    "interrupt handlers cannot be called as ordinary functions")
expect_check_error("tests/compiler/invalid_interrupt_hosted_call.zp"
    "interrupt handlers cannot call hosted, managed, or ordinary Z[+] functions")
expect_check_error("tests/compiler/invalid_interrupt_managed_array.zp"
    "interrupt handlers cannot allocate managed arrays")
expect_check_error("tests/compiler/invalid_interrupt_exception.zp"
    "interrupt handlers cannot throw or use exception handling")
expect_check_error("tests/compiler/managed_layout_query.zp"
    "does not have a native memory layout")
run_check("tests/compiler/native_aggregate_parameter_void.zp")
expect_runtime_error("tests/compiler/raw_allocation_invalid_alignment.zp"
    "aligned allocation alignment must be a positive power of two")
expect_runtime_error("tests/compiler/raw_allocation_double_free.zp"
    "invalid or already freed raw allocation pointer")
expect_runtime_error("tests/compiler/raw_allocation_out_of_bounds.zp"
    "raw allocation memory access is out of bounds")
expect_runtime_error(
    "tests/compiler/lowlevel_memory_invalid_bounds.zp"
    "interpreter memory write extends past a live scalar value slot")
expect_runtime_error(
    "tests/compiler/pointer_out_of_slot_dereference.zp"
    "interpreter cannot dereference a computed, converted, or integer-derived pointer")
expect_runtime_error(
    "tests/compiler/pointer_reinterpreted_slot_dereference.zp"
    "interpreter cannot dereference a computed, converted, or integer-derived pointer")
expect_runtime_error(
    "tests/compiler/pointer_expired_slot_dereference.zp"
    "interpreter cannot dereference a pointer outside a live runtime value slot")
expect_runtime_error(
    "tests/compiler/invalid_native_aggregate_expired_pointer.zp"
    "interpreter memory operation uses an address outside a live value slot")
expect_runtime_error(
    "tests/compiler/invalid_native_aggregate_pointer_bounds.zp"
    "interpreter pointer access is outside live native aggregate storage")
expect_check_error(
    "tests/compiler/invalid_pointer_cast_unsafe.zp"
    "raw pointer casts require an 'unsafe' block")
expect_check_error(
    "tests/compiler/invalid_pointer_cast_source.zp"
    "ptrCast source must be a pointer or integer address")
expect_check_error(
    "tests/compiler/invalid_address_of_non_lvalue.zp"
    "address-of requires an addressable l-value")
expect_check_error(
    "tests/compiler/invalid_dereference_non_pointer.zp"
    "dereference operand must be a raw pointer")
expect_check_error(
    "tests/compiler/invalid_pointer_assignment.zp"
    "cannot initialize 'pointer' with type 'i32\\*'; expected 'u8\\*'")
expect_check_error(
    "tests/compiler/invalid_pointer_reassignment.zp"
    "cannot assign 'u8\\*' to 'i32\\*'")
expect_check_error(
    "tests/compiler/invalid_pointer_dereference_unsafe.zp"
    "raw pointer dereference requires an 'unsafe' block")
expect_check_error(
    "tests/compiler/invalid_atomic_load_order.zp"
    "__zp_atomic_load_u64 has an invalid load memory order 2")
expect_check_error(
    "tests/compiler/invalid_atomic_store_order.zp"
    "__zp_atomic_store_u64 has an invalid store memory order 1")
expect_check_error(
    "tests/compiler/invalid_atomic_cas_order.zp"
    "failure memory order cannot be stronger than its success order")
run_check("tests/compiler/generic_collections.zp")
run_check("tests/compiler/string_subsystem.zp")
run_check("tests/compiler/correctness_definite_assignment_valid.zp")
run_success("tests/compiler/correctness_definite_assignment_valid.zp" "15\n7\n")
run_check("tests/compiler/correctness_return_valid.zp")
run_success("tests/compiler/correctness_return_valid.zp" "10\n30\n")
run_success("tests/compiler/generics_smoke.zp" "${generic_output}")
run_success("tests/compiler/generic_combined_constraints.zp" "true\ntrue\n")
run_success("tests/compiler/tuples.zp" "42\nanswer\ntrue\nanswer\n42\n7\n")
run_success("tests/compiler/generic_collections.zp" "${collection_output}")
run_success("tests/compiler/string_subsystem.zp" "${string_output}")
run_success("tests/compiler/explicit_generic_empty_array.zp" "0\n")
expect_check_error(
    "tests/compiler/invalid_generic_call.zp"
    "conflicts with parameter type|does not satisfy constraints|cannot infer generic type parameter")
expect_check_error(
    "tests/compiler/invalid_generic_combined_constraint.zp"
    "does not satisfy constraints")
expect_check_error(
    "tests/compiler/invalid_generic_constraint_syntax.zp"
    "expected a generic constraint after ':' or '&'")
expect_check_error(
    "tests/compiler/invalid_tuple_element_type.zp"
    "tuple element 1 has type 'boolean', expected 'number'")
expect_check_error(
    "tests/compiler/invalid_tuple_index.zp"
    "tuple index 2 is out of range")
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
    "raw address-of operation requires an 'unsafe' block|pointer and reference types are not implemented|address-of and pointer operations are not implemented")
expect_check_error(
    "tests/compiler/correctness_pointer_arrow.zp"
    "pointer-member access with '->' is not implemented|pointer-member access requires a raw pointer")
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
expect_check_error(
    "tests/compiler/invalid_start_colon.zp"
    "legacy entry-point syntax is no longer supported")
expect_check_error(
    "tests/compiler/invalid_increment_constant.zp"
    "cannot increment or decrement constant 'count'")
expect_check_error(
    "tests/compiler/invalid_increment_expression.zp"
    "increment/decrement requires a mutable variable, field, or array element")
expect_check_output(
    "tests/compiler/legacy_return_arrow.zp"
    "legacy '-> returnType' syntax is deprecated")
run_success("tests/compiler/legacy_return_arrow.zp" "5\n")

run_check("tests/compiler/explicit_main_defaults.zp")
run_success(
    "tests/compiler/explicit_main_defaults.zp"
    "Hello, World!\nHello, Z+!\nUser\n")
run_check("tests/compiler/explicit_main_number.zp")
run_success(
    "tests/compiler/explicit_main_number.zp"
    "function declared before main\nnumber main\n")
run_interpreter_exit("tests/compiler/main_exit_status.zp" 17 "")
run_interpreter_exit("tests/compiler/integer_main_exit.zp" 17 "")
run_check("tests/compiler/integer_type.zp")
run_success(
    "tests/compiler/integer_type.zp"
    "42\n42\n42\n-100\n0\n12\n7\n12\n3\n1\n3\n12\n5\n-9223372036854775808\n-9223372036854775808\n-1\n8\n10.5\n3.3333333333333335\n-3.3333333333333335\n-1\ntrue\ntrue\n")
run_check("tests/compiler/fixed_width_integer.zp")
run_success(
    "tests/compiler/fixed_width_integer.zp"
    "-128\n127\n-25\n-32768\n-2147483648\n2147483647\n-9223372036854775808\n9223372036854775807\n255\n65535\n4294967295\n18446744073709551615\n0\n0\n0\n0\n12\n3\n-1\n1431655765\n0\n128\n6\n42\n42\n42\n65535\n18446744073709551615\n42\n45\n4\ntrue\n")
run_check("tests/compiler/float_conversion_boundaries.zp")
run_success(
    "tests/compiler/float_conversion_boundaries.zp"
    "-128\n127\n255\n-9223372036854775808\n")
run_check("tests/compiler/fixed_struct_field.zp")
run_success("tests/compiler/fixed_struct_field.zp" "65535\n")
run_check("tests/compiler/integer_struct_field.zp")
run_success("tests/compiler/integer_struct_field.zp" "42\n")
expect_check_error(
    "tests/compiler/invalid_int_decimal.zp"
    "non-integer numeric literal cannot be implicitly converted to an integer type")
expect_check_error(
    "tests/compiler/invalid_int_out_of_range.zp"
    "integer literal is outside the range of 'int'")
expect_check_error(
    "tests/compiler/invalid_fixed_width_range.zp"
    "integer literal is outside the range of 'u8'")
expect_check_error(
    "tests/compiler/invalid_mixed_signed_unsigned.zp"
    "mixed signed and unsigned")
expect_runtime_error(
    "tests/compiler/integer_division_by_zero.zp"
    "integer division by zero")
expect_runtime_error(
    "tests/compiler/fixed_conversion_failure.zp"
    "negative integer cannot be converted to an unsigned type")
expect_runtime_error(
    "tests/compiler/invalid_int_dynamic_conversion.zp"
    "non-finite number cannot be converted to an integer")
expect_runtime_error(
    "tests/compiler/invalid_int_nan_conversion.zp"
    "non-finite number cannot be converted to an integer")
expect_runtime_error(
    "tests/compiler/invalid_int_negative_infinity.zp"
    "non-finite number cannot be converted to an integer")
expect_runtime_error(
    "tests/compiler/invalid_int_float_range.zp"
    "number conversion is outside the destination range")
expect_runtime_error(
    "tests/compiler/invalid_float_to_unsigned.zp"
    "negative number cannot be converted to an unsigned integer")
run_check("tests/compiler/modern_start_entry.zp")
run_success("tests/compiler/modern_start_entry.zp" "start entry\n")
run_check("tests/compiler/default_parameters.zp")
run_success(
    "tests/compiler/default_parameters.zp"
    "default\nexplicit\n5\n8\n11\nevaluated\nonce\n")
run_check("tests/compiler/method_default_parameters.zp")
run_success(
    "tests/compiler/method_default_parameters.zp"
    "method\noverridden\n")
expect_check_error(
    "tests/compiler/invalid_main_duplicate.zp"
    "multiple entry points|duplicate declaration 'main'")
expect_check_error(
    "tests/compiler/invalid_main_start_conflict.zp"
    "cannot contain both 'fn main\\(\\)' and a top-level 'start' block")
expect_check_error(
    "tests/compiler/invalid_main_parameters.zp"
    "entry function 'main' must not have parameters")
expect_check_error(
    "tests/compiler/invalid_main_return.zp"
    "entry function 'main' must return 'void', 'number', or 'int'")
expect_check_error(
    "tests/compiler/invalid_default_missing_required.zp"
    "not enough arguments")
expect_check_error(
    "tests/compiler/invalid_default_too_many.zp"
    "too many arguments")
expect_check_error(
    "tests/compiler/invalid_default_order.zp"
    "parameters without defaults cannot follow parameters with defaults")
expect_check_error(
    "tests/compiler/invalid_default_type.zp"
    "default value.*expected|string.*number")

if(HOST_WINDOWS)
    run_native(
        "tests/compiler/explicit_main_defaults.zp"
        "Hello, World!\nHello, Z+!\nUser\n")
    run_native(
        "tests/compiler/explicit_main_number.zp"
        "function declared before main\nnumber main\n")
    run_native_exit("tests/compiler/main_exit_status.zp" 17 "")
    run_native_exit("tests/compiler/integer_main_exit.zp" 17 "")
    run_native("tests/compiler/integer_type.zp"
        "42\n42\n42\n-100\n0\n12\n7\n12\n3\n1\n3\n12\n5\n-9223372036854775808\n-9223372036854775808\n-1\n8\n10.5\n3.3333333333333335\n-3.3333333333333335\n-1\ntrue\ntrue\n")
    run_native("tests/compiler/fixed_width_integer.zp"
        "-128\n127\n-25\n-32768\n-2147483648\n2147483647\n-9223372036854775808\n9223372036854775807\n255\n65535\n4294967295\n18446744073709551615\n0\n0\n0\n0\n12\n3\n-1\n1431655765\n0\n128\n6\n42\n42\n42\n65535\n18446744073709551615\n42\n45\n4\ntrue\n")
    run_native("tests/compiler/float_conversion_boundaries.zp"
        "-128\n127\n255\n-9223372036854775808\n")
    run_native("tests/compiler/fixed_struct_field.zp" "65535\n")
    run_native(
        "tests/compiler/lowlevel_memory_intrinsics.zp"
        "0\n-2\n18446744073709551615\n72623859790382856\n217304205466535688\n")
    run_native("tests/compiler/raw_allocation.zp"
        "true\n305419896\n287454020\n0\n0\n90\n305419896\n287454020\ntrue\ntrue\ntrue\n10\n15\n42\ntrue\n")
    run_native("tests/compiler/aggregate_layout.zp"
        "1\n8\n8\n4\n4\n5\n1\n1\n16\n16\n12\n2\n32\n16\n16\n40\n4\n16\n24\n8\n8\n7\n9\n305419896\n21\n287454020\n4660\n2\ntrue\n")
    run_native("tests/compiler/freestanding_region_allocator.zp"
        "true\ntrue\n77\ntrue\n80\ntrue\nfalse\ntrue\ntrue\ntrue\n")
    expect_native_runtime_error("tests/compiler/raw_allocation_double_free.zp"
        "free pointer is not a live Z[+] allocation")
    expect_native_runtime_error(
        "tests/compiler/invalid_managed_array_pointer_bounds.zp"
        "out of bounds for array of length 1")
    run_native(
        "tests/compiler/pointer_dereference.zp"
        "42\n255\n2.5\n")
    run_native(
        "tests/compiler/pointer_assignment_reassignment.zp"
        "7\n9\n11\n13\n13\n")
    run_native(
        "tests/compiler/pointer_dereference_address.zp"
        "42\n42\n")
    run_native(
        "tests/compiler/pointer_boolean_store.zp"
        "true\n77\n")
    run_native(
        "tests/compiler/pointer_address_lvalues.zp"
        "99\n42\n")
    run_native(
        "tests/compiler/managed_aggregate_pointer_alias.zp"
        "42\n51\n77\n")
    run_native("tests/compiler/native_aggregate_copy.zp"
        "7\ntrue\n305419896\n91\n4660\n55\n77\n55\n55\n88\ntrue\n1234\n91\n")
    run_native("tests/compiler/native_aggregate_local_values.zp"
        "7\n30\ntrue\n91\n4660\n7\n9\n30\n55\n4660\n77\n202\n7\n11\n17\nfalse\n")
    run_native("tests/compiler/native_aggregate_parameter_by_value.zp"
        "55\n7\n30\n91\n4660\n14\n1\n14\n1\n14\n1\n21\n1\n")
    run_native("tests/compiler/native_aggregate_return_by_value.zp"
        "7\n30\n91\n4660\n7\n30\n91\n4660\n")
    run_native("tests/compiler/native_aggregate_return_one_byte.zp"
        "1\n1\n9\n1\n")
    run_native("tests/compiler/native_aggregate_return_sizes.zp"
        "${native_aggregate_return_sizes_output}")
    run_native("tests/compiler/native_aggregate_return_paths.zp"
        "1\n99\n11\n22\n7\n33\n33\n55\n66\n77\n88\n")
    expect_native_runtime_error(
        "tests/compiler/invalid_managed_array_pointer_bounds.zp"
        "out of bounds for array of length 1")
    run_native(
        "tests/compiler/pointer_arithmetic.zp"
        "33\n33\n1\n-1\nfalse\nfalse\ntrue\ntrue\ntrue\n")
    run_native(
        "tests/compiler/atomic_intrinsics.zp"
        "true\n10\n11\n12\n14\n11\n2\n3\n0\n0\n1\n7\n")
    run_native(
        "tests/compiler/atomic_compare_exchange.zp"
        "0\n10\n1\n12\n")
    expect_native_runtime_error(
        "tests/compiler/fixed_conversion_failure.zp"
        "negative integer cannot be converted to an unsigned type")
    expect_native_runtime_error(
        "tests/compiler/invalid_int_dynamic_conversion.zp"
        "non-finite number cannot be converted to an integer")
    expect_native_runtime_error(
        "tests/compiler/invalid_int_nan_conversion.zp"
        "non-finite number cannot be converted to an integer")
    expect_native_runtime_error(
        "tests/compiler/invalid_int_negative_infinity.zp"
        "non-finite number cannot be converted to an integer")
    expect_native_runtime_error(
        "tests/compiler/invalid_int_float_range.zp"
        "numeric conversion is outside the destination range")
    expect_native_runtime_error(
        "tests/compiler/invalid_float_to_unsigned.zp"
        "negative number cannot be converted to an unsigned integer")
    run_native("tests/compiler/integer_struct_field.zp" "42\n")
    run_native(
        "tests/compiler/default_parameters.zp"
        "default\nexplicit\n5\n8\n11\nevaluated\nonce\n")
    run_native(
        "tests/compiler/method_default_parameters.zp"
        "method\noverridden\n")
    run_native("tests/compiler/generics_smoke.zp" "${generic_output}")
    run_native("tests/compiler/generic_combined_constraints.zp" "true\ntrue\n")
    run_native("tests/compiler/tuples.zp" "42\nanswer\ntrue\nanswer\n42\n7\n")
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
        "tests/compiler/invalid_native_gc_managed_field.zp"
        "precise GC roots for managed fields inside native-layout aggregate")
    expect_native_build_error(
        "tests/compiler/invalid_native_gc_pointer_field.zp"
        "precise GC roots for managed fields inside native-layout aggregate")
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
endif()

if(HOST_LINUX)
    run_native(
        "tests/compiler/pointer_dereference.zp"
        "42\n255\n2.5\n")
    run_native(
        "tests/compiler/pointer_assignment_reassignment.zp"
        "7\n9\n11\n13\n13\n")
    run_native(
        "tests/compiler/pointer_dereference_address.zp"
        "42\n42\n")
    run_native(
        "tests/compiler/pointer_boolean_store.zp"
        "true\n77\n")
    run_native(
        "tests/compiler/pointer_address_lvalues.zp"
        "99\n42\n")
    run_native(
        "tests/compiler/managed_aggregate_pointer_alias.zp"
        "42\n51\n77\n")
    run_native("tests/compiler/native_aggregate_copy.zp"
        "7\ntrue\n305419896\n91\n4660\n55\n77\n55\n55\n88\ntrue\n1234\n91\n")
    run_native("tests/compiler/native_aggregate_local_values.zp"
        "7\n30\ntrue\n91\n4660\n7\n9\n30\n55\n4660\n77\n202\n7\n11\n17\nfalse\n")
    run_native(
        "tests/compiler/pointer_arithmetic.zp"
        "33\n33\n1\n-1\nfalse\nfalse\ntrue\ntrue\ntrue\n")
    run_native("tests/compiler/aggregate_layout.zp"
        "1\n8\n8\n4\n4\n5\n1\n1\n16\n16\n12\n2\n32\n16\n16\n40\n4\n16\n24\n8\n8\n7\n9\n305419896\n21\n287454020\n4660\n2\ntrue\n")
endif()

expect_check_error(
    "tests/compiler/invalid_read_unsupported_type.zp"
    "read<T> supports only string, int, number, and bool")
