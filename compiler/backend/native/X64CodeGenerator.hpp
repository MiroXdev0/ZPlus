#pragma once

#include "NativeCodeGenerator.hpp"

namespace zplus::backend::native {

NativeImage generateX64(
    const zplus::ir::Module& module,
    bool windowsAbi,
    bool allowExternalFunctions = false,
    bool objectMode = false,
    bool freestanding = false
);

} // namespace zplus::backend::native
