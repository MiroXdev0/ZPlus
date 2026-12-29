#pragma once
#include <cstdint>
#include <string>
namespace zplus::archive {
std::string list(const std::string& path);
std::string read(const std::string& path, const std::string& name, std::int64_t limit);
void add(const std::string& path, const std::string& name, const std::string& hex, bool overwrite);
bool remove(const std::string& path, const std::string& name);
void extract(const std::string& path, const std::string& destination, const std::string& name,
             bool overwrite, std::int64_t entryLimit);
}
