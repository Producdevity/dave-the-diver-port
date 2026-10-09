#pragma once
#include <tinyxml2.h>
#include <map>
#include <set>
#include <variant>
#include <optional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>
#include <cstring>
#include <cerrno>
#include <charconv>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

namespace preferences {
using Value = std::variant<bool, int32_t, int64_t, float, std::string, std::set<std::string>>;
using Values = std::map<std::string, Value>;
using Changes = std::map<std::string, std::optional<Value>>;

template<class T> T integer(const char* text) {
    if (!text) throw std::runtime_error("Missing preferences number");
    T value{};
    const char* end = text + std::strlen(text);
    auto parsed = std::from_chars(text, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) throw std::runtime_error("Invalid preferences number");
    return value;
}

inline bool equalValue(const Value& left, const Value& right) {
    if (left.index() != right.index()) return false;
    if (const auto a = std::get_if<float>(&left)) {
        const auto b = std::get_if<float>(&right);
        return std::memcmp(a, b, sizeof(float)) == 0;
    }
    return left == right;
}
inline bool equalValues(const Values& left, const Values& right) {
    if (left.size() != right.size()) return false;
    auto a = left.begin(), b = right.begin();
    for (; a != left.end(); ++a, ++b)
        if (a->first != b->first || !equalValue(a->second, b->second)) return false;
    return true;
}

inline bool xmlText(const std::string& text) {
    for (unsigned char c : text) if (c < 32 && c != '\t' && c != '\n' && c != '\r') return false;
    return true;
}

class Store {
    std::string path;
    std::mutex mutex;
    Values values;
    bool dirty = false;
    size_t commit_count = 0, write_count = 0, skip_count = 0;
    void profile() {
        if (++commit_count % 300 == 0 && getenv("DAVE_PREFERENCES_PROFILE"))
            fprintf(stderr, "Preferences persistence commits=%zu writes=%zu unchanged=%zu\n", commit_count, write_count, skip_count);
    }

    bool save() {
        tinyxml2::XMLDocument document;
        document.InsertEndChild(document.NewDeclaration());
        auto root = document.NewElement("map");
        document.InsertEndChild(root);
        for (const auto& item : values) {
            if (!xmlText(item.first)) return false;
            static const char* tags[] = {"boolean", "int", "long", "float", "string", "set"};
            auto element = document.NewElement(tags[item.second.index()]);
            element->SetAttribute("name", item.first.c_str());
            bool valid = true;
            std::visit([&](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, std::string>) {
                    valid = xmlText(value);
                    element->SetText(value.c_str());
                } else if constexpr (std::is_same_v<T, std::set<std::string>>) {
                    for (const auto& text : value) {
                        valid = valid && xmlText(text);
                        auto child = document.NewElement("string");
                        child->SetText(text.c_str());
                        element->InsertEndChild(child);
                    }
                } else if constexpr (std::is_same_v<T, float>) element->SetAttribute("value", static_cast<double>(value));
                else element->SetAttribute("value", value);
            }, item.second);
            if (!valid) return false;
            root->InsertEndChild(element);
        }
        tinyxml2::XMLPrinter printer(nullptr, true);
        document.Print(&printer);
        std::string bytes;
        for (const char* c = printer.CStr(); *c; ++c) {
            if (*c == '\r') bytes += "&#13;";
            else if (*c == '\n') bytes += "&#10;";
            else if (*c == '\t') bytes += "&#9;";
            else bytes += *c;
        }
        std::string temporary = path + ".tmp.XXXXXX";
        int fd = mkstemp(temporary.data());
        if (fd < 0) return false;
        FILE* file = fdopen(fd, "wb");
        if (!file) { close(fd); unlink(temporary.c_str()); return false; }
        bool ok = fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size() && fflush(file) == 0 && fsync(fd) == 0;
        if (fclose(file)) ok = false;
        if (ok) ok = rename(temporary.c_str(), path.c_str()) == 0;
        if (!ok) { unlink(temporary.c_str()); return false; }
        int directory = open(path.substr(0, path.find_last_of('/')).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (directory < 0) return false;
        ok = fsync(directory) == 0;
        close(directory);
        return ok;
    }

public:
    explicit Store(std::string filename) : path(std::move(filename)) {
        struct stat status{};
        if (stat(path.c_str(), &status)) {
            if (errno == ENOENT) { dirty = true; return; }
            throw std::runtime_error("Cannot inspect preferences file");
        }
        tinyxml2::XMLDocument document;
        if (document.LoadFile(path.c_str()) != tinyxml2::XML_SUCCESS) throw std::runtime_error("Cannot parse preferences XML");
        auto root = document.RootElement();
        if (!root || std::strcmp(root->Name(), "map")) throw std::runtime_error("Invalid preferences root");
        for (auto e = root->FirstChildElement(); e; e = e->NextSiblingElement()) {
            const char* name = e->Attribute("name");
            if (!name || values.count(name)) throw std::runtime_error("Invalid preferences key");
            std::string tag = e->Name();
            Value value;
            auto result = tinyxml2::XML_SUCCESS;
            if (tag == "boolean") {
                const char* v = e->Attribute("value");
                if (!v || (std::strcmp(v, "true") && std::strcmp(v, "false"))) throw std::runtime_error("Invalid preferences boolean");
                value = std::strcmp(v, "true") == 0;
            }
            else if (tag == "int") value = integer<int32_t>(e->Attribute("value"));
            else if (tag == "long") value = integer<int64_t>(e->Attribute("value"));
            else if (tag == "float") { float v = 0; result = e->QueryFloatAttribute("value", &v); value = v; }
            else if (tag == "string") value = std::string(e->GetText() ? e->GetText() : "");
            else if (tag == "set") {
                std::set<std::string> strings;
                for (auto child = e->FirstChildElement(); child; child = child->NextSiblingElement()) {
                    if (std::strcmp(child->Name(), "string")) throw std::runtime_error("Invalid preferences set");
                    strings.emplace(child->GetText() ? child->GetText() : "");
                }
                value = std::move(strings);
            } else throw std::runtime_error("Unknown preferences type");
            if (result != tinyxml2::XML_SUCCESS) throw std::runtime_error("Invalid preferences value");
            values.emplace(name, std::move(value));
        }
    }
    std::optional<Value> get(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex);
        auto found = values.find(key);
        return found == values.end() ? std::nullopt : std::optional<Value>(found->second);
    }
    Values snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return values;
    }
    bool commit(const Changes& changes, bool clear) {
        std::lock_guard<std::mutex> lock(mutex);
        Values previous = values;
        if (clear) values.clear();
        for (const auto& item : changes) {
            if (item.second) values[item.first] = *item.second;
            else values.erase(item.first);
        }
        dirty = dirty || !equalValues(values, previous);
        if (!dirty) { ++skip_count; profile(); return true; }
        ++write_count; profile();
        if (!save()) return false;
        dirty = false;
        return true;
    }
};
}
