#pragma once

#include "compiler/ir/IR.hpp"

#include <string>
#include <vector>

namespace zplus::runtime {


class Runtime {

public:


    Runtime() = default;


    void initialize();


    // Entry priority: main(), generated entry, start(), then the first function.
    int execute(
        const zplus::ir::Module& module,
        const std::vector<std::string>& arguments = {}
    );


    // Legacy textual bytecode entry point.
    int executeBytecode(
        const std::string& bytecode
    );
};


// Convenience wrapper for callers that do not need a Runtime instance.
int execute(
    const zplus::ir::Module& module
);

int executeBytecode(
    const std::string& bytecode
);

void initialize();

} // namespace zplus::runtime