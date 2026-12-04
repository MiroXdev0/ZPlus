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
        {RuntimeAbiKind::ManagedArray,
         "zpg_arrayCreate", ""},
        {RuntimeAbiKind::ManagedStruct,
         "zpg_structCreate", ""},
        {RuntimeAbiKind::ManagedClosure,
         "zpg_closureCreate", ""},
        {RuntimeAbiKind::Memory,
         "zpg_memory_collect", "zpi_memory_shutdown"},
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
