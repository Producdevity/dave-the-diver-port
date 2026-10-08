#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void *component;
    int32_t camera_id;
    uint8_t post_processing, shadows;
} DaveCameraOptions;

typedef struct {
    DaveCameraOptions cameras[64];
    size_t count;
} DaveCameraOptionsState;

int32_t dave_camera_options_record(DaveCameraOptionsState *, void *, int32_t, uint8_t, uint8_t);
size_t dave_camera_options_restore(DaveCameraOptionsState *, void *,
    int (*)(void *, const DaveCameraOptions *));

#ifdef __cplusplus
}
#endif
