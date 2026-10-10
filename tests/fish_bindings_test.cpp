#include "../src/runtime/managed/fish_bindings.h"
#include <cassert>
#include <cstdio>

static void word(std::vector<uint8_t> &bytes, unsigned value) {
    bytes.push_back(uint8_t(value));
    bytes.push_back(uint8_t(value >> 8));
}
static void record(std::vector<uint8_t> &bytes, const char *path, const char *key, int kind, int index) {
    word(bytes, std::strlen(path));
    word(bytes, std::strlen(key));
    bytes.push_back(uint8_t(kind));
    bytes.push_back(0);
    word(bytes, unsigned(index));
    bytes.insert(bytes.end(), path, path + std::strlen(path));
    bytes.insert(bytes.end(), key, key + std::strlen(key));
}
int main(int argc, char **argv) {
    std::vector<uint8_t> valid{'D', 'D', 'F', 'I', 'S', 'H', '0', '1', 3, 0, 0, 0};
    record(valid, "Root/Allocator", "fish/default", 0, -1);
    record(valid, "Root/Allocator", "fish/weighted", 1, 0);
    record(valid, "Root/Allocator", "fish/switch", 2, 7);
    std::vector<FishBindings::Spec> output;
    assert(FishBindings::parse(valid.data(), valid.size(), output));
    assert(output.size() == 3 && output[0].path == "Root/Allocator" && output[0].asset == "fish/default");
    assert(output[0].kind == 0 && output[0].index == -1 && output[2].kind == 2 && output[2].index == 7);
    for (size_t length = 0; length < valid.size(); ++length)
        assert(!FishBindings::parse(valid.data(), length, output) && output.size() == 3);
    assert(!FishBindings::parse(nullptr, valid.size(), output));
    for (auto edit : std::vector<std::pair<size_t, uint8_t>>{{0, 'X'},
                                                             {8, 0},
                                                             {10, 1},
                                                             {12, 0},
                                                             {13, 255},
                                                             {14, 0},
                                                             {16, 3},
                                                             {17, 1},
                                                             {18, 0},
                                                             {20, 0},
                                                             {20, 128}}) {
        auto bytes = valid;
        bytes[edit.first] = edit.second;
        assert(!FishBindings::parse(bytes.data(), bytes.size(), output) && output.size() == 3);
    }
    auto duplicate = valid;
    duplicate[8] = 4;
    record(duplicate, "Root/Allocator", "another/key", 1, 0);
    assert(!FishBindings::parse(duplicate.data(), duplicate.size(), output));
    auto trailing = valid;
    trailing.push_back(0);
    assert(!FishBindings::parse(trailing.data(), trailing.size(), output));
    auto negative = std::vector<uint8_t>{'D', 'D', 'F', 'I', 'S', 'H', '0', '1', 1, 0, 0, 0};
    record(negative, "Root", "fish", 1, -1);
    assert(!FishBindings::parse(negative.data(), negative.size(), output));
    assert(!FishBindings::load("/missing/fish-bindings.bin", output));
    if (argc == 2) {
        assert(FishBindings::load(argv[1], output) && output.size() == 2617);
        std::printf("Original APK bindings: %zu\n", output.size());
    }
    std::puts("Fish binding validation passed");
}
