#include "Xml.hpp"
#include "StandardLibrary.hpp"
#include "Json.hpp"
#include <pugixml.hpp>
#include <stdexcept>
#include <vector>

namespace zplus::xml {
namespace {
constexpr std::size_t maximumDocumentBytes = 8 * 1024 * 1024;
constexpr std::size_t maximumNodes = 500000;
constexpr std::size_t maximumDepth = 256;

pugi::xml_document parse(const std::string& source) {
    if (source.size() > maximumDocumentBytes) throw std::length_error("XML document exceeds 8 MiB limit");
    if (!zplus::stdlib::stringIsValidUtf8(source)) throw std::invalid_argument("XML input must be valid UTF-8");
    if (source.find("<!DOCTYPE") != std::string::npos || source.find("<!doctype") != std::string::npos)
        throw std::invalid_argument("XML document type declarations are disabled for security");
    pugi::xml_document document;
    const auto result = document.load_buffer(source.data(), source.size(), pugi::parse_default | pugi::parse_ws_pcdata,
                                             pugi::encoding_utf8);
    if (!result) throw std::invalid_argument("XML parse error at byte " +
        std::to_string(result.offset) + ": " + result.description());
    std::vector<std::pair<pugi::xml_node, std::size_t>> stack;
    for (auto node = document.first_child(); node; node = node.next_sibling()) stack.emplace_back(node, 1);
    std::size_t nodes = 0;
    while (!stack.empty()) {
        const auto [node, depth] = stack.back(); stack.pop_back();
        if (++nodes > maximumNodes) throw std::length_error("XML node limit exceeded");
        if (depth > maximumDepth) throw std::length_error("XML nesting depth exceeds 256");
        for (auto child = node.first_child(); child; child = child.next_sibling()) stack.emplace_back(child, depth + 1);
    }
    return document;
}

pugi::xml_node find(pugi::xml_document& document, const std::string& path) {
    if (path.empty() || path == "/") return document.document_element();
    pugi::xml_node node = document.document_element();
    std::size_t start = path.front() == '/' ? 1 : 0;
    if (node && start < path.size()) {
        const auto end = path.find('/', start);
        const std::string first = path.substr(start, end == std::string::npos ? end : end - start);
        if (first == node.name()) {
            if (end == std::string::npos) return node;
            start = end + 1;
        }
    }
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const std::string part = path.substr(start, end == std::string::npos ? end : end - start);
        if (part.empty()) throw std::invalid_argument("XML path contains an empty element name");
        node = node.child(part.c_str());
        if (!node) return {};
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return node;
}

std::string output(pugi::xml_document& document) {
    std::string result;
    struct Writer final : pugi::xml_writer {
        std::string& out;
        explicit Writer(std::string& target) : out(target) {}
        void write(const void* data, std::size_t size) override { out.append(static_cast<const char*>(data), size); }
    } sink(result);
    document.save(sink, "", pugi::format_raw, pugi::encoding_utf8);
    return result;
}

void validateName(const std::string& name) {
    if (name.empty() || name.size() > 1024) throw std::invalid_argument("XML name must contain 1 to 1024 bytes");
    pugi::xml_document probe;
    const std::string candidate = "<" + name + "/>";
    const auto result = probe.load_buffer(candidate.data(), candidate.size(), pugi::parse_default, pugi::encoding_utf8);
    if (!result || !probe.document_element() || name != probe.document_element().name() ||
        probe.document_element().next_sibling())
        throw std::invalid_argument("invalid XML element or attribute name");
}
void validateText(const std::string& value) {
    if (!zplus::stdlib::stringIsValidUtf8(value) || value.find('\0') != std::string::npos)
        throw std::invalid_argument("XML text and attribute values must be valid UTF-8 without NUL");
}
}

bool valid(const std::string& source) { try { (void)parse(source); return true; } catch (...) { return false; } }
std::string rootName(const std::string& source) { auto d = parse(source); auto root=d.document_element(); if (!root) throw std::invalid_argument("XML document has no root element"); return root.name(); }
std::string children(const std::string& source,const std::string& path) { auto d=parse(source);auto n=find(d,path);if(!n)throw std::out_of_range("XML element path was not found");zplus::json::Value::Array values;for(auto child=n.first_child();child;child=child.next_sibling())if(child.type()==pugi::node_element)values.push_back(zplus::json::Value{std::string(child.name())});return zplus::json::serialize(zplus::json::Value{std::move(values)}); }
std::string findAll(const std::string& source, const std::string& name) {
    if (name.empty()) throw std::invalid_argument("XML search name cannot be empty");
    auto document = parse(source);
    zplus::json::Value::Array values;
    std::vector<pugi::xml_node> stack;
    if (auto root = document.document_element()) stack.push_back(root);
    while (!stack.empty()) {
        auto node = stack.back(); stack.pop_back();
        if (node.type() == pugi::node_element && name == node.name()) {
            pugi::xml_document fragmentDocument;
            fragmentDocument.append_copy(node);
            std::string fragment;
            struct Writer final : pugi::xml_writer {
                std::string& out;
                explicit Writer(std::string& target) : out(target) {}
                void write(const void* data, std::size_t size) override {
                    out.append(static_cast<const char*>(data), size);
                }
            } writer(fragment);
            fragmentDocument.save(writer, "", pugi::format_raw, pugi::encoding_utf8);
            values.push_back(zplus::json::Value{std::move(fragment)});
        }
        for (auto child = node.last_child(); child; child = child.previous_sibling())
            if (child.type() == pugi::node_element) stack.push_back(child);
    }
    return zplus::json::serialize(zplus::json::Value{std::move(values)});
}
std::string text(const std::string& source, const std::string& path) { auto d=parse(source); auto n=find(d,path); if(!n) throw std::out_of_range("XML element path was not found"); return n.text().get(); }
std::string attribute(const std::string& source,const std::string& path,const std::string& name) { auto d=parse(source); auto n=find(d,path); if(!n) throw std::out_of_range("XML element path was not found"); auto a=n.attribute(name.c_str()); if(!a) throw std::out_of_range("XML attribute was not found"); return a.value(); }
std::string create(const std::string& root) { validateName(root); pugi::xml_document d; d.append_child(root.c_str()); return output(d); }
std::string setAttribute(const std::string& source,const std::string& path,const std::string& name,const std::string& value) { validateName(name); validateText(value); auto d=parse(source); auto n=find(d,path); if(!n) throw std::out_of_range("XML element path was not found"); auto a=n.attribute(name.c_str()); if(!a) a=n.append_attribute(name.c_str()); if(!a.set_value(value.c_str())) throw std::invalid_argument("XML attribute value is invalid"); return output(d); }
std::string appendElement(const std::string& source,const std::string& parent,const std::string& name,const std::string& value) { validateName(name); validateText(value); auto d=parse(source); auto n=find(d,parent); if(!n) throw std::out_of_range("XML parent path was not found"); auto child=n.append_child(name.c_str()); if(!child || !child.append_child(pugi::node_pcdata).set_value(value.c_str())) throw std::invalid_argument("could not append XML element"); return output(d); }
std::string removeAttribute(const std::string& source,const std::string& path,const std::string& name) { auto d=parse(source); auto n=find(d,path); if(!n) throw std::out_of_range("XML element path was not found"); auto a=n.attribute(name.c_str()); if(!a) throw std::out_of_range("XML attribute was not found"); n.remove_attribute(a); return output(d); }
std::string serialize(const std::string& source) { auto d=parse(source); return output(d); }
}
