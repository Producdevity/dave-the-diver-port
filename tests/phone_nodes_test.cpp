#include "../src/runtime/ui/phone_apps.h"
#include <cassert>

namespace {
struct Class {
    const char *name;
};
Class object{"Object"}, gameobject{"GameObject"}, component{"Component"}, transform{"Transform"};
Class boolean{"Boolean"};
struct Method {
    Class *owner;
    const char *name;
    unsigned count;
};
Method instantiate{&object, "Instantiate", 3}, find{&transform, "Find", 1};
Method get_gameobject{&component, "get_gameObject", 0};
int root, child, child_gameobject;

void *domain() { return &root; }
void *assembly(void *, const char *) { return &root; }
void *image(void *) { return &root; }
void *class_from_name(void *, const char *, const char *name) {
    for (auto value : {&object, &gameobject, &component, &transform})
        if (!std::strcmp(value->name, name))
            return value;
    assert(false);
    return nullptr;
}
void *next_method(void *owner, void **cursor) {
    assert(owner == &object);
    if (*cursor)
        return nullptr;
    *cursor = &instantiate;
    return &instantiate;
}
const char *method_name(void *entry) { return static_cast<Method *>(entry)->name; }
unsigned param_count(void *entry) { return static_cast<Method *>(entry)->count; }
bool generic(void *) { return false; }
void *param(void *entry, unsigned index) {
    assert(entry == &instantiate && index < 3);
    Class *values[] = {&object, &transform, &boolean};
    return values[index];
}
void *class_from_type(void *value) { return value; }
const char *class_name(void *value) { return static_cast<Class *>(value)->name; }
void *get_method(void *owner, const char *name, int count) {
    assert(owner);
    for (auto entry : {&find, &get_gameobject})
        if (owner == entry->owner && !std::strcmp(name, entry->name) && count == int(entry->count))
            return entry;
    assert(false);
    return nullptr;
}
void *string(const char *value) { return const_cast<char *>(value); }
void *invoke(void *entry, void *self, void **arguments, void **exception) {
    *exception = nullptr;
    if (entry == &find) {
        assert(self == &root && arguments &&
               !std::strcmp(static_cast<char *>(arguments[0]), "child"));
        return &child;
    }
    assert(entry == &get_gameobject && self == &child);
    return &child_gameobject;
}
void *lookup(const char *name) {
    if (!std::strcmp(name, "il2cpp_domain_get"))
        return reinterpret_cast<void *>(domain);
    if (!std::strcmp(name, "il2cpp_domain_assembly_open"))
        return reinterpret_cast<void *>(assembly);
    if (!std::strcmp(name, "il2cpp_assembly_get_image"))
        return reinterpret_cast<void *>(image);
    if (!std::strcmp(name, "il2cpp_class_from_name"))
        return reinterpret_cast<void *>(class_from_name);
    if (!std::strcmp(name, "il2cpp_class_get_methods"))
        return reinterpret_cast<void *>(next_method);
    if (!std::strcmp(name, "il2cpp_method_get_name"))
        return reinterpret_cast<void *>(method_name);
    if (!std::strcmp(name, "il2cpp_method_get_param_count"))
        return reinterpret_cast<void *>(param_count);
    if (!std::strcmp(name, "il2cpp_method_is_generic"))
        return reinterpret_cast<void *>(generic);
    if (!std::strcmp(name, "il2cpp_method_get_param"))
        return reinterpret_cast<void *>(param);
    if (!std::strcmp(name, "il2cpp_class_from_type"))
        return reinterpret_cast<void *>(class_from_type);
    if (!std::strcmp(name, "il2cpp_class_get_name"))
        return reinterpret_cast<void *>(class_name);
    if (!std::strcmp(name, "il2cpp_class_get_method_from_name"))
        return reinterpret_cast<void *>(get_method);
    if (!std::strcmp(name, "il2cpp_string_new"))
        return reinterpret_cast<void *>(string);
    if (!std::strcmp(name, "il2cpp_runtime_invoke"))
        return reinterpret_cast<void *>(invoke);
    assert(false);
    return nullptr;
}
} // namespace

int main() {
    Managed::lookup = lookup;
    assert(!PhoneApps::component_type && !PhoneApps::transform_type);
    assert(PhoneApps::locate(&root, "child", -1) == &child_gameobject);
    assert(PhoneApps::locate(&root, "child", -1) == &child_gameobject);
}
