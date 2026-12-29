#include "IR.hpp"

#include <sstream>
#include <stdexcept>
#include <utility>

namespace zplus::ir {


BasicBlock& IRBuilder::createBlock(
    Function& function,
    const std::string& prefix
) const {

    const std::string label =
        nextLabel(prefix);

    return function.createBlock(label);
}


std::string IRBuilder::nextTemporary() const {

    std::ostringstream stream;

    stream
        << "%"
        << temporaryCounter_++;

    return stream.str();
}


std::string IRBuilder::nextLabel(
    const std::string& prefix
) const {

    std::ostringstream stream;

    stream
        << prefix
        << "."
        << labelCounter_++;

    return stream.str();
}

} // namespace zplus::ir