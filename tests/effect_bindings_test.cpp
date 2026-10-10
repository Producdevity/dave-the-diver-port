#include "../src/runtime/managed/effects.h"
#include <cassert>

static void word(std::vector<uint8_t> &bytes, unsigned value) {
    bytes.push_back(uint8_t(value));
    bytes.push_back(uint8_t(value >> 8));
}

static void record(std::vector<uint8_t> &bytes, const char *name, const char *key, unsigned count) {
    word(bytes, std::strlen(name));
    word(bytes, std::strlen(key));
    word(bytes, count);
    word(bytes, count >> 16);
    bytes.insert(bytes.end(), name, name + std::strlen(name));
    bytes.insert(bytes.end(), key, key + std::strlen(key));
}

int main(int argc, char **argv) {
    std::vector<uint8_t> valid{'D', 'D', 'E', 'F', 'X', '0', '0', '1', 2, 0, 0, 0};
    record(valid, "Splash", "Assets/Effects/Splash.prefab", 8);
    record(valid, "Bubble", "Assets/Effects/Bubble.prefab", 512);
    std::vector<EffectBindings::Spec> output;
    assert(EffectBindings::parse(valid.data(), valid.size(), output));
    assert(output.size() == 2 && output[0].name == "Splash" && output[0].count == 8);
    assert(output[1].key == "Assets/Effects/Bubble.prefab" && output[1].count == 512);
    for (size_t length = 0; length < valid.size(); ++length)
        assert(!EffectBindings::parse(valid.data(), length, output) && output.size() == 2);
    assert(!EffectBindings::parse(nullptr, valid.size(), output));
    for (auto edit : std::vector<std::pair<size_t, uint8_t>>{
             {0, 'X'}, {8, 0}, {10, 1}, {12, 0}, {13, 255}, {14, 0},
             {16, 0}, {17, 3}, {18, 1}, {20, 0}, {20, 128}, {26, 'X'}}) {
        auto bytes = valid;
        bytes[edit.first] = edit.second;
        assert(!EffectBindings::parse(bytes.data(), bytes.size(), output) && output.size() == 2);
    }
    auto duplicate = valid;
    duplicate[8] = 3;
    record(duplicate, "Splash", "Assets/Other/Splash.prefab", 1);
    assert(!EffectBindings::parse(duplicate.data(), duplicate.size(), output));
    auto trailing = valid;
    trailing.push_back(0);
    assert(!EffectBindings::parse(trailing.data(), trailing.size(), output));
    for (const char *key : {"Assets/Other.prefab", "Other/Splash.prefab", "Assets/../Splash.prefab",
                            "Assets/Effects\\Splash.prefab"}) {
        std::vector<uint8_t> bytes{'D', 'D', 'E', 'F', 'X', '0', '0', '1', 1, 0, 0, 0};
        record(bytes, "Splash", key, 1);
        assert(!EffectBindings::parse(bytes.data(), bytes.size(), output));
    }
    assert(!EffectBindings::load("/missing/effects-bindings.bin", output));
    SceneEffects::poll(60);
    SceneEffects::shutdown();
    assert(!Managed::lookup && SceneEffects::states.empty());
    if (argc == 2) {
        assert(EffectBindings::load(argv[1], output) && output.size() == 50);
        std::printf("Original APK effect bindings: %zu\n", output.size());
    }
    std::puts("Effect binding validation passed");
}
