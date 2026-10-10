#pragma once
#include "phone_apps.h"
#include <algorithm>
#include <cmath>
namespace PhoneViewport {
using namespace Managed;
using SceneObjects::gameobject;
static bool alive(void *object) {
    SceneObjects::initialize();
    if (!object)
        return false;
    void *args[] = {object};
    return *static_cast<bool *>(
        SceneObjects::unbox(call(method(SceneObjects::object_type, "op_Implicit", 1), nullptr, args)));
}
template <class T> static T value(void *object, const char *name) {
    return *static_cast<T *>(SceneObjects::unbox(call(method(klass(object), name, 0), object)));
}
struct Matrix {
    float values[16];
};
struct Point {
    float x, y, z;
};
static uintptr_t camera_handle;
static Matrix previous;
static void restore() {
    if (!camera_handle)
        return;
    auto camera = PhoneApps::target(camera_handle);
    if (alive(camera)) {
        void *args[] = {&previous};
        call(method(klass(camera), "set_projectionMatrix", 1), camera, args);
    }
    PhoneApps::release(camera_handle);
    camera_handle = 0;
    std::fprintf(stderr, "Phone viewport restored\n");
}
static void apply() {
    PhoneApps::initialize();
    if (camera_handle) {
        std::fprintf(stderr, "Phone viewport rejected already_applied=1\n");
        return;
    }
    auto owner = call(method(type("Assembly-CSharp", "", "DavePhoneConroller"), "get_Current", 0), nullptr);
    if (!alive(owner) || !value<bool>(owner, "get_IsOpened")) {
        std::fprintf(stderr, "Phone viewport rejected opened=0\n");
        return;
    }
    auto camera = read(owner, "m_PhoneCamera");
    if (!alive(camera) || value<int>(camera, "get_cullingMask") != 65568) {
        std::fprintf(stderr, "Phone viewport rejected camera=1\n");
        return;
    }
    auto screen = type("UnityEngine.CoreModule", "UnityEngine", "Screen");
    auto width_box = call(method(screen, "get_width", 0), nullptr),
         height_box = call(method(screen, "get_height", 0), nullptr);
    int width = *static_cast<int *>(api<void *(*)(void *)>("il2cpp_object_unbox")(width_box));
    int height = *static_cast<int *>(api<void *(*)(void *)>("il2cpp_object_unbox")(height_box));
    if (width < 320 || height < 240 || width >= height * 16 / 9) {
        std::fprintf(stderr, "Phone viewport rejected aspect=%dx%d\n", width, height);
        return;
    }
    auto root = call(method(PhoneApps::transform_type, "get_root", 0), PhoneApps::transform(owner));
    void *find_args[] = {PhoneApps::string("DavePhone/Root/Bone_Phone/Canvas/UIRoot")};
    auto rect = call(method(PhoneApps::transform_type, "Find", 1), root, find_args);
    if (!alive(rect))
        fail("phone viewport root");
    auto points = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new")(
        type("UnityEngine.CoreModule", "UnityEngine", "Vector3"), 4);
    auto held = PhoneApps::retain(points);
    void *corner_args[] = {points};
    call(method(type("UnityEngine.CoreModule", "UnityEngine", "RectTransform"), "GetWorldCorners", 1), rect,
         corner_args);
    auto xyz = reinterpret_cast<float *>(static_cast<char *>(points) + 32);
    Point corners[4];
    auto projection = signature(klass(camera), "WorldToScreenPoint", {"Vector3"});
    for (unsigned i = 0; i < 4; ++i) {
        void *args[] = {xyz + 3 * i};
        auto result = call(projection, camera, args);
        corners[i] = *static_cast<Point *>(api<void *(*)(void *)>("il2cpp_object_unbox")(result));
    }
    PhoneApps::release(held);
    float low = corners[0].y, high = corners[0].y;
    for (auto point : corners) {
        if (!std::isfinite(point.y) || point.z <= 0)
            fail("phone viewport projection");
        low = std::min(low, point.y);
        high = std::max(high, point.y);
    }
    if (high - low > height - 48 || high - low < height * .35f) {
        std::fprintf(stderr, "Phone viewport rejected bounds=%.3f,%.3f\n", low, high);
        return;
    }
    const float shift = (height - (low + high)) / height;
    previous = value<Matrix>(camera, "get_projectionMatrix");
    auto corrected = previous;
    for (unsigned column = 0; column < 4; ++column)
        corrected.values[column * 4 + 1] += shift * previous.values[column * 4 + 3];
    camera_handle = PhoneApps::retain(camera);
    void *args[] = {&corrected};
    call(method(klass(camera), "set_projectionMatrix", 1), camera, args);
    std::fprintf(
        stderr, "Phone viewport applied native=%dx%d shift_ndc=%.6f original_y=%.3f,%.3f scale_unchanged=1\n",
        width, height, shift, low, high);
}
static void poll() {
    static unsigned opened_polls;
    const char *profile = std::getenv("DAVE_DISPLAY_PROFILE");
    if (!camera_handle && (!profile || std::strcmp(profile, "handheld")))
        return;
    auto owner = call(method(type("Assembly-CSharp", "", "DavePhoneConroller"), "get_Current", 0), nullptr);
    if (!alive(owner) || !value<bool>(owner, "get_IsOpened")) {
        opened_polls = 0;
        restore();
        return;
    }
    if (!camera_handle && ++opened_polls == 4)
        apply();
}
} // namespace PhoneViewport
