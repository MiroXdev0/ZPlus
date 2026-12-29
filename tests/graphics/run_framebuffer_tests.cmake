if(NOT DEFINED ZP OR NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "ZP and SOURCE_DIR are required")
endif()

execute_process(
    COMMAND "${ZP}" run "${SOURCE_DIR}/tests/graphics/framebuffer_api.zp"
    RESULT_VARIABLE positive_status
    OUTPUT_VARIABLE positive_output
    ERROR_VARIABLE positive_error
    TIMEOUT 20
)
if(NOT positive_status EQUAL 0 OR
   NOT "${positive_output}" STREQUAL "ZPG framebuffer API passed\n")
    message(FATAL_ERROR
        "ZPG framebuffer interpreter test failed (${positive_status})\n"
        "${positive_output}${positive_error}")
endif()

function(expect_runtime_failure source diagnostic)
    execute_process(
        COMMAND "${ZP}" run "${SOURCE_DIR}/tests/graphics/${source}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 20
    )
    if(status EQUAL 0 OR NOT "${output}${error}" MATCHES "${diagnostic}")
        message(FATAL_ERROR
            "${source}: expected runtime diagnostic [${diagnostic}]\n"
            "${output}${error}")
    endif()
endfunction()

expect_runtime_failure(
    "framebuffer_invalid_dimensions.zp"
    "framebuffer dimensions must be between 1 and 16384")
expect_runtime_failure(
    "framebuffer_invalid_read.zp"
    "framebuffer pixel is outside its bounds")
expect_runtime_failure(
    "framebuffer_invalid_byte.zp"
    "framebuffer byte index is outside the buffer")
