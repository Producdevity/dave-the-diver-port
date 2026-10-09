#pragma once
#include <jnivm/bytebuffer.h>

class IntBuffer : public jnivm::Object {
public:
    std::shared_ptr<jnivm::Array<jint>> storage;
    jint position = 0, limit = 0;
};

static void* directBufferAddress(JNIEnv* jni, jobject buffer) {
    auto value = jnivm::JNITypes<std::shared_ptr<jnivm::Object>>::JNICast(jnivm::ENV::FromJNIEnv(jni), buffer);
    auto direct = std::dynamic_pointer_cast<jnivm::ByteBuffer>(value);
    return direct ? direct->buffer : nullptr;
}
static jlong directBufferCapacity(JNIEnv* jni, jobject buffer) {
    auto value = jnivm::JNITypes<std::shared_ptr<jnivm::Object>>::JNICast(jnivm::ENV::FromJNIEnv(jni), buffer);
    auto direct = std::dynamic_pointer_cast<jnivm::ByteBuffer>(value);
    return direct ? direct->capacity : -1;
}
static void registerIntBuffer(jnivm::ENV* env) {
    auto type = env->GetClass<IntBuffer>("java/nio/IntBuffer");
    type->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/nio/Buffer")}; };
    type->Hook(env, "allocate", [](jnivm::ENV* e, jint count) -> std::shared_ptr<IntBuffer> {
        if (count < 0) { javaError(e, "java/lang/IllegalArgumentException", "negative buffer capacity"); return nullptr; }
        try {
            auto value = std::make_shared<IntBuffer>();
            value->clazz = e->GetClass("java/nio/IntBuffer");
            value->storage = std::make_shared<jnivm::Array<jint>>(count);
            std::fill_n(static_cast<jint*>(value->storage->getArray()), count, 0);
            value->limit = count;
            std::fprintf(stderr, "IntBuffer.allocate capacity=%d\n", count);
            return value;
        } catch (const std::bad_alloc&) {
            javaError(e, "java/lang/OutOfMemoryError", "integer buffer allocation"); return nullptr;
        }
    });
    type->HookInstanceFunction(env, "array", [](IntBuffer* self) { return self->storage; });
    type->HookInstanceFunction(env, "arrayOffset", []() -> jint { return 0; });
    type->HookInstanceFunction(env, "hasArray", []() -> jboolean { return JNI_TRUE; });
    type->HookInstanceFunction(env, "isDirect", []() -> jboolean { return JNI_FALSE; });
    type->HookInstanceFunction(env, "isReadOnly", []() -> jboolean { return JNI_FALSE; });
    type->HookInstanceFunction(env, "capacity", [](IntBuffer* self) -> jint { return self->storage->getSize(); });
    type->HookInstanceFunction(env, "position", [](IntBuffer* self) -> jint { return self->position; });
    type->HookInstanceFunction(env, "limit", [](IntBuffer* self) -> jint { return self->limit; });
    type->HookInstanceFunction(env, "remaining", [](IntBuffer* self) -> jint { return self->limit - self->position; });
    type->HookInstanceFunction(env, "hasRemaining", [](IntBuffer* self) -> jboolean { return self->position < self->limit; });
    type->HookInstanceFunction(env, "get", [](jnivm::ENV* e, IntBuffer* self, jint index) -> jint {
        if (index < 0 || index >= self->limit) { javaError(e, "java/lang/IndexOutOfBoundsException", "integer buffer index"); return 0; }
        return (*self->storage)[index];
    });
    type->HookInstanceFunction(env, "get", [](jnivm::ENV* e, IntBuffer* self) -> jint {
        if (self->position == self->limit) { javaError(e, "java/nio/BufferUnderflowException", "integer buffer exhausted"); return 0; }
        return (*self->storage)[self->position++];
    });
    type->HookInstanceFunction(env, "put", [](jnivm::ENV* e, IntBuffer* self, jint index, jint value) -> std::shared_ptr<IntBuffer> {
        if (index < 0 || index >= self->limit) { javaError(e, "java/lang/IndexOutOfBoundsException", "integer buffer index"); return nullptr; }
        (*self->storage)[index] = value;
        return std::static_pointer_cast<IntBuffer>(self->shared_from_this());
    });
    type->HookInstanceFunction(env, "put", [](jnivm::ENV* e, IntBuffer* self, jint value) -> std::shared_ptr<IntBuffer> {
        if (self->position == self->limit) { javaError(e, "java/nio/BufferOverflowException", "integer buffer full"); return nullptr; }
        (*self->storage)[self->position++] = value;
        return std::static_pointer_cast<IntBuffer>(self->shared_from_this());
    });
    type->HookInstanceFunction(env, "position", [](jnivm::ENV* e, IntBuffer* self, jint position) -> std::shared_ptr<IntBuffer> {
        if (position < 0 || position > self->limit) { javaError(e, "java/lang/IllegalArgumentException", "integer buffer position"); return nullptr; }
        self->position = position;
        return std::static_pointer_cast<IntBuffer>(self->shared_from_this());
    });
    type->HookInstanceFunction(env, "limit", [](jnivm::ENV* e, IntBuffer* self, jint limit) -> std::shared_ptr<IntBuffer> {
        if (limit < 0 || limit > self->storage->getSize()) { javaError(e, "java/lang/IllegalArgumentException", "integer buffer limit"); return nullptr; }
        self->limit = limit;
        self->position = std::min(self->position, limit);
        return std::static_pointer_cast<IntBuffer>(self->shared_from_this());
    });
    for (const char* name : {"clear", "flip", "rewind"})
        type->HookInstanceFunction(env, name, [name](IntBuffer* self) {
            if (!std::strcmp(name, "clear")) self->limit = self->storage->getSize();
            if (!std::strcmp(name, "flip")) self->limit = self->position;
            self->position = 0;
            return std::static_pointer_cast<IntBuffer>(self->shared_from_this());
        });
    for (const char* name : {"java/nio/BufferUnderflowException", "java/nio/BufferOverflowException"})
        env->GetClass(name)->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/RuntimeException")}; };
}
