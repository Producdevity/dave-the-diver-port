#include "../src/runtime/ui/typography.h"
#include <cassert>
#include <limits>
#include <sys/wait.h>
#include <vector>

static void* result;
static void* original_font(void*, int, void*) { return result; }
static std::map<uintptr_t, void*> handles;
static uintptr_t next_handle;
static unsigned released;
static uintptr_t weak(void* object, bool) { handles[++next_handle] = object; return next_handle; }
static void* target(uintptr_t handle) { return handles.at(handle); }
static void release(uintptr_t handle) { assert(handles.erase(handle) == 1); ++released; }

static void shared_scale() {
    alignas(void*) char descriptor[112]{};
    alignas(float) char data[24]{};
    auto value = reinterpret_cast<float*>(data + 16);
    *reinterpret_cast<void**>(descriptor + 104) = data;
    result = descriptor;
    Typography::original_font = original_font;
    Typography::weak = weak;
    Typography::target = target;
    Typography::release = release;
    *value = 1;
    assert(Typography::font(nullptr, 0, nullptr) == descriptor && *value == 1.5f);
    Typography::font(nullptr, 0, nullptr);
    assert(*value == 1.5f && handles.size() == 1);
    *value = 0.5f;
    Typography::font(nullptr, 1, nullptr);
    assert(*value == 0.75f && handles.size() == 1);
    handles.begin()->second = nullptr;
    *value = 1;
    Typography::font(nullptr, 0, nullptr);
    assert(*value == 1.5f && handles.size() == 1 && released == 1);
    for (float invalid : {0.0f, -1.0f, 4.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        auto child = fork();
        assert(child >= 0);
        if (!child) { *value = invalid; Typography::font(nullptr, 0, nullptr); _exit(1); }
        int status = 0;
        assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 91);
    }
    *reinterpret_cast<void**>(descriptor + 104) = nullptr;
    assert(Typography::font(nullptr, 0, nullptr) == descriptor);
    result = nullptr;
    assert(Typography::font(nullptr, 0, nullptr) == nullptr);
}

static std::vector<unsigned char> string(const std::u16string& text) {
    std::vector<unsigned char> data(20 + text.size() * 2);
    const int length = int(text.size());
    std::memcpy(data.data() + 16, &length, sizeof(length));
    std::memcpy(data.data() + 20, text.data(), text.size() * 2);
    return data;
}
static std::vector<unsigned char> name, replacement;
static void* object_name(void*, void*) { return name.data(); }
static void* new_string(const uint16_t* text, int length) {
    replacement = string(std::u16string(reinterpret_cast<const char16_t*>(text), length));
    return replacement.data();
}
static void dialogue_scope() {
    Typography::object_name = object_name;
    Typography::new_string = new_string;
    auto source = string(u"<size=24>Hello 世界</size>");
    name = string(u"OtherText");
    assert(Typography::text(nullptr, source.data()) == source.data());
    name = string(u"VisualizerImageText");
    auto changed = Typography::text(nullptr, source.data());
    assert(changed == replacement.data());
    const auto expected = string(u"<size=48>Hello 世界</size>");
    assert(replacement == expected);
    auto large = string(u"<size=60>Large</size>");
    assert(Typography::text(nullptr, large.data()) == large.data());
    assert(Typography::text(nullptr, nullptr) == nullptr);
}

int main() {
    shared_scale();
    dialogue_scope();
    std::u16string sizes = u"<size=8>A</size><size=47>B</size><size=48>C</size><size=64>D</size>";
    assert(Typography::dialogue_sizes(sizes));
    assert(sizes == u"<size=48>A</size><size=48>B</size><size=48>C</size><size=64>D</size>");
    assert(!Typography::dialogue_sizes(sizes));
    std::u16string invalid = u"<size=> <size=7> <size=24%> <size=-24> <size=12 <size=12345>";
    const auto original = invalid;
    assert(!Typography::dialogue_sizes(invalid) && invalid == original);
    std::puts("PASS font idempotence, recycled references, dialogue scope and UTF16 markup");
}
