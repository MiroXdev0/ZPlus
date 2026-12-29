#pragma once

#include "compiler/ir/IR.hpp"

#include <string>
#include <stdexcept>
#include <utility>
#include <vector>

namespace zplus::runtime {

struct RuntimeStackFrame {
    std::string name;
    std::string sourceFile;
    int line = 0;
    int column = 0;
};

class RuntimeDiagnostic final : public std::runtime_error {
public:
    RuntimeDiagnostic(
        const std::string& message,
        zplus::ast::Location location,
        std::vector<RuntimeStackFrame> frames,
        std::vector<std::string> sourceFiles
    )
        : std::runtime_error(message),
          location(std::move(location)),
          frames(std::move(frames)),
          sourceFiles(std::move(sourceFiles)) {}

    zplus::ast::Location location;
    std::vector<RuntimeStackFrame> frames;
    std::vector<std::string> sourceFiles;
};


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
