#include "RuntimeAbi.hpp"

namespace zplus::backend::native {

std::vector<RuntimeAbiSignature> runtimeAbiSignatures() {
    return {
        {RuntimeAbiKind::Exception,
         "zpg_setExceptionSlot", "zpi_set_exception_slot"},
        {RuntimeAbiKind::ManagedRoots,
         "zpg_pushRootsMasked", "zpi_push_roots_masked"},
        {RuntimeAbiKind::ManagedString,
         "zpg_stringConcat", "zpi_string_concat"},
        {RuntimeAbiKind::ManagedStringCompare,
         "zpg_compareStrings", "zpi_string_compare"},
        {RuntimeAbiKind::ManagedArray,
         "zpg_arrayCreate", "zpi_array_create"},
        {RuntimeAbiKind::ManagedArrayGet,
         "zpg_arrayGet", "zpi_array_get"},
        {RuntimeAbiKind::ManagedArraySet,
         "zpg_arraySet", "zpi_array_set"},
        {RuntimeAbiKind::ManagedArrayLength,
         "zpg_arrayLength", "zpi_array_length"},
        {RuntimeAbiKind::ManagedArrayPush,
         "zpg_arrayPush", "zpi_array_push"},
        {RuntimeAbiKind::ManagedArrayPop,
         "zpg_arrayPop", "zpi_array_pop"},
        {RuntimeAbiKind::ManagedArrayClear,
         "zpg_arrayClear", "zpi_array_clear"},
        {RuntimeAbiKind::ManagedArrayInsert,
         "zpg_arrayInsert", "zpi_array_insert"},
        {RuntimeAbiKind::ManagedArrayRemove,
         "zpg_arrayRemove", "zpi_array_remove"},
        {RuntimeAbiKind::ManagedArrayContains,
         "zpg_arrayContains", "zpi_array_contains"},
        {RuntimeAbiKind::Collections,
         "zpg_stdlib_", "zpi_stdlib_"},
        {RuntimeAbiKind::Json,
         "zpg_json_", "zpi_json_"},
        {RuntimeAbiKind::ManagedStruct,
         "zpg_structCreate", "zpi_struct_create"},
        {RuntimeAbiKind::ManagedStructGet,
         "zpg_structGet", "zpi_struct_get"},
        {RuntimeAbiKind::ManagedStructSet,
         "zpg_structSet", "zpi_struct_set"},
        {RuntimeAbiKind::ManagedStructIsType,
         "zpg_structIsType", "zpi_struct_is_type"},
        {RuntimeAbiKind::ManagedClosure,
         "zpg_closureCreate", "zpi_closure_create"},
        {RuntimeAbiKind::ManagedClosureIs,
         "zpg_isClosure", "zpi_is_closure"},
        {RuntimeAbiKind::ManagedClosureFunctionIndex,
         "zpg_closureFunctionIndex", "zpi_closure_function_index"},
        {RuntimeAbiKind::ManagedClosureCapture,
         "zpg_closureCapture", "zpi_closure_capture"},
        {RuntimeAbiKind::InvalidFunctionCall,
         "zpg_invalidFunctionCall", "zpi_invalid_function_call"},
        {RuntimeAbiKind::Memory,
         "zpg_memory_", "zpi_memory_"},
        {RuntimeAbiKind::RawAllocate,
         "zpg_raw_alloc", "zpi_raw_alloc"},
        {RuntimeAbiKind::RawReallocate,
         "zpg_raw_realloc", "zpi_raw_realloc"},
        {RuntimeAbiKind::RawFree,
         "zpg_raw_free", "zpi_raw_free"},
        {RuntimeAbiKind::RawAlignedAllocate,
         "zpg_raw_aligned_alloc", "zpi_raw_aligned_alloc"},
    };
}

std::string runtimeSymbol(RuntimeAbiKind kind, bool windows) {
    for (const RuntimeAbiSignature& signature :
         runtimeAbiSignatures()) {
        if (signature.kind == kind) {
            return windows
                ? signature.windowsSymbol
                : signature.linuxSymbol;
        }
    }
    return {};
}

} // namespace zplus::backend::native
