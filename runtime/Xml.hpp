#pragma once
#include <string>
namespace zplus::xml {
bool valid(const std::string& source);
std::string rootName(const std::string& source);
std::string children(const std::string& source, const std::string& path);
std::string findAll(const std::string& source, const std::string& name);
std::string text(const std::string& source, const std::string& path);
std::string attribute(const std::string& source, const std::string& path, const std::string& name);
std::string create(const std::string& root);
std::string setAttribute(const std::string& source, const std::string& path,
                         const std::string& name, const std::string& value);
std::string appendElement(const std::string& source, const std::string& parent,
                          const std::string& name, const std::string& value);
std::string removeAttribute(const std::string& source, const std::string& path,
                            const std::string& name);
std::string serialize(const std::string& source);
}
