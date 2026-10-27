#include "../src/runtime/managed/scene_window.h"
#include <cassert>
#include <sys/wait.h>

static bool live, active;
static void* current;
static void* replacement;
static unsigned freed, searches;
struct TestLayer { float top, bottom; bool loaded, required; int id; };
static TestLayer layers[] = {{-47, -134, false, false, 2}, {0, -47, true, false, 1}, {-134, -260, false, false, 3}};
static int cache, loader, player, layer_count = 3, chosen_layer;
static float player_depth;
static bool admission_case, changing;
static unsigned admissions;
static void* find_field(void*, const char* name) { return const_cast<char*>(name); }
static void get_field(void* object, void* field, void* output) {
    const auto name = static_cast<const char*>(field);
    if (!std::strcmp(name, "m_CharacterDepth")) { *static_cast<void**>(output) = &player; return; }
    auto& layer = *static_cast<TestLayer*>(object);
    if (!std::strcmp(name, "SceneName")) *static_cast<void**>(output) = object;
    else if (!std::strcmp(name, "TopYCoord")) *static_cast<float*>(output) = layer.top;
    else if (!std::strcmp(name, "BottomYCoord")) *static_cast<float*>(output) = layer.bottom;
    else if (!std::strcmp(name, "PreloadAndNotUnloadable")) *static_cast<bool*>(output) = layer.required;
    else if (!std::strcmp(name, "SceneID")) { *static_cast<int*>(output) = layer.id; chosen_layer = layer.id; }
    else assert(false);
}
[[maybe_unused]] static bool refuse_room() { ++admissions; return false; }
[[maybe_unused]] static bool refuse_room(unsigned) { return refuse_room(); }
static int string_length;
static const uint16_t* string_characters;
static void* object_class(void*) { return reinterpret_cast<void*>(1); }
static void* find_method(void*, const char* name, int) { return const_cast<char*>(name); }
static void* get_target(uintptr_t handle) {
    if (admission_case && handle == 123) return &cache;
    assert(handle == 17 || handle == 18);
    return handle == 17 ? current : replacement;
}
static void free_handle(uintptr_t handle) {
    assert(handle == 17 || handle == 18);
    ++freed;
}
static uintptr_t weak_handle(void* object, bool track) {
    assert(object == replacement && !track);
    return 18;
}
static void* invoke(void* entry, void* self, void** args, void** exception) {
    *exception = nullptr;
    auto name = static_cast<const char*>(entry);
    if (admission_case) {
        if (!std::strcmp(name, "get_IsChangingScene")) return &changing;
        if (!std::strcmp(name, "get_Count")) return &layer_count;
        if (!std::strcmp(name, "get_Item")) return &layers[*static_cast<int*>(args[0])];
        if (!std::strcmp(name, "GetSceneByName")) return args[0];
        if (!std::strcmp(name, "get_isLoaded")) return &static_cast<TestLayer*>(self)->loaded;
        if (!std::strcmp(name, "get_BreathHandler")) return &player;
        if (!std::strcmp(name, "GetcurrentPlayerDepth")) return &player_depth;
    }
    if (!std::strcmp(name, "op_Implicit"))
        return &live;
    if (!std::strcmp(name, "get_activeInHierarchy"))
        return &active;
    if (!std::strcmp(name, "get_gameObject"))
        return self;
    if (!std::strcmp(name, "FindObjectOfType")) {
        ++searches;
        return replacement;
    }
    assert(false);
    return nullptr;
}
static void* identity(void* value) { return value; }
static void* assembly(void*, const char*) { return reinterpret_cast<void*>(1); }
static void* class_named(void*, const char*, const char*) { return reinterpret_cast<void*>(1); }
static void* next_method(void*, void** cursor) {
    if (*cursor)
        return nullptr;
    *cursor = reinterpret_cast<void*>(1);
    return const_cast<char*>("FindObjectOfType");
}
static const char* name_of(void* value) { return static_cast<const char*>(value); }
static unsigned parameter_count(void*) { return 2; }
static bool not_generic(void*) { return false; }
static void* parameter(void*, unsigned index) { return const_cast<char*>(index ? "Boolean" : "Type"); }
static int length_of(void*) { return string_length; }
static const uint16_t* characters_of(void*) { return string_characters; }
static void* domain() { return reinterpret_cast<void*>(1); }

static void* lookup(const char* name) {
#define API(symbol, function)                                                                                          \
    if (!std::strcmp(name, symbol))                                                                                    \
    return reinterpret_cast<void*>(function)
    API("il2cpp_object_get_class", object_class);
    API("il2cpp_class_get_method_from_name", find_method);
    API("il2cpp_class_get_field_from_name", find_field);
    API("il2cpp_field_get_value", get_field);
    API("il2cpp_gchandle_get_target", get_target);
    API("il2cpp_gchandle_free", free_handle);
    API("il2cpp_gchandle_new_weakref", weak_handle);
    API("il2cpp_runtime_invoke", invoke);
    API("il2cpp_object_unbox", identity);
    API("il2cpp_domain_get", domain);
    API("il2cpp_domain_assembly_open", assembly);
    API("il2cpp_assembly_get_image", identity);
    API("il2cpp_class_from_name", class_named);
    API("il2cpp_class_get_methods", next_method);
    API("il2cpp_method_get_name", name_of);
    API("il2cpp_method_get_param_count", parameter_count);
    API("il2cpp_method_is_generic", not_generic);
    API("il2cpp_method_get_param", parameter);
    API("il2cpp_class_from_type", identity);
    API("il2cpp_class_get_name", name_of);
    API("il2cpp_class_get_type", identity);
    API("il2cpp_type_get_object", identity);
    API("il2cpp_string_length", length_of);
    API("il2cpp_string_chars", characters_of);
#undef API
    assert(false);
    return nullptr;
}

static void weak_lifetimes() {
    SceneObjects::object_type = SceneObjects::gameobject_type = SceneObjects::component_type =
        reinterpret_cast<void*>(1);
    replacement = reinterpret_cast<void*>(2);
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        current = scenario == 1 ? nullptr : reinterpret_cast<void*>(3);
        live = scenario != 2;
        active = scenario != 3;
        freed = searches = 0;
        uintptr_t weak = 17;
        auto result = SceneWindow::active_reference(weak, "PlayerCharacter");
        const bool reuse = scenario == 0;
        assert(result == (reuse ? current : replacement));
        assert(weak == (reuse ? 17u : 18u));
        assert(freed == (reuse ? 0u : 1u) && searches == (reuse ? 0u : 1u));
        SceneWindow::clear_reference(weak);
        assert(weak == 0 && freed == (reuse ? 1u : 2u));
    }
    current = replacement = nullptr;
    freed = searches = 0;
    uintptr_t weak = 17;
    assert(SceneWindow::active_reference(weak, "PlayerCharacter") == nullptr);
    assert(weak == 0 && freed == 1 && searches == 1);
}

static void identifier_guards() {
    const uint16_t ascii[] = {'A', '0', '2', 'a'};
    string_length = 4;
    string_characters = ascii;
    assert(SceneObjects::text(reinterpret_cast<void*>(1)) == "A02a");
    assert(SceneObjects::text(nullptr).empty());
    for (int invalid : {-1, 4097, 0}) {
        auto child = fork();
        assert(child >= 0);
        if (!child) {
            const uint16_t unicode[] = {0x20ac};
            string_length = invalid ? invalid : 1;
            string_characters = unicode;
            SceneObjects::text(reinterpret_cast<void*>(1));
            _exit(1);
        }
        int status = 0;
        assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 91);
    }
}
static void region_admission() {
    admission_case = live = active = SceneWindow::enabled = true;
    changing = false;
    current = &loader; replacement = &player;
    SceneWindow::loader_weak = 17; SceneWindow::player_weak = 18;
    SceneResidency::initial_cache = 123;
    SceneResidency::cache_generation = SceneWindow::cache_seen = 7;
    SceneWindow::pending = 0;
    SceneWindow::before_load = refuse_room;
    unsigned frame = 15;
    for (auto depth : {28.f, 54.f, 4.f, 300.f, 145.f}) {
        player_depth = depth; admissions = 0; chosen_layer = 0;
        SceneWindow::poll(frame); frame += 15;
        const bool approaching = depth == 28.f || depth == 54.f || depth == 145.f;
        assert(admissions == (approaching ? 1u : 0u));
        if (approaching) assert(chosen_layer == 2);
    }
    changing = true; player_depth = 54; admissions = 0;
    SceneWindow::poll(frame); frame += 15; assert(admissions == 0);
    changing = false; layers[1].loaded = false;
    SceneWindow::poll(frame); assert(admissions == 0);
    layers[1].loaded = true;
    admission_case = SceneWindow::enabled = false;
    SceneWindow::before_load = nullptr;
    SceneWindow::loader_weak = SceneWindow::player_weak = SceneResidency::initial_cache = 0;
}

bool scene_state_shared(uintptr_t, unsigned, uintptr_t);
static void polling_cadence() {
    using namespace std::chrono;
    const steady_clock::time_point start{};
    for (auto step : {nanoseconds(16666667), nanoseconds(33333333)}) {
        SceneWindow::PollCadence cadence;
        for (unsigned frame = 0; frame < 180; ++frame)
            assert(cadence.due(frame, start + step * frame) == (frame % 15 == 0));
    }
    SceneWindow::PollCadence cadence;
    bool admitted = false, old_admitted = false;
    for (unsigned frame = 0; frame < 20; ++frame) {
        const float depth = 3.f + frame * 3.4f;
        const bool inside = depth <= 52.f;
        const bool needs_room = depth > 23.f;
        if (cadence.due(frame, start + milliseconds(500) * frame) && inside && needs_room)
            admitted = true;
        if (frame % 15 == 0 && inside && needs_room)
            old_admitted = true;
    }
    assert(admitted && !old_admitted);
    SceneWindow::PollCadence gap;
    assert(gap.due(0, start));
    assert(!gap.due(1, start + milliseconds(499)));
    assert(gap.due(2, start + milliseconds(500)));
    assert(!gap.due(3, start + milliseconds(999)));
    assert(gap.due(4, start + seconds(30)));
    assert(gap.due(0, start + seconds(30)));
}
int main() {
    Managed::lookup = lookup;
    weak_lifetimes();
    identifier_guards();
    polling_cadence();
    region_admission();
    SceneResidency::initial_cache = 123;
    SceneResidency::cache_generation = 7;
    SceneWindow::pending = 456;
    assert(scene_state_shared(123, 7, 456));
    SceneResidency::initial_cache = SceneWindow::pending = 0;
    assert(scene_state_shared(0, 7, 0));
    std::puts("PASS scene object reuse, unloaded/destroyed/inactive references and identifier bounds");
}
