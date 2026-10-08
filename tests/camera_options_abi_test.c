#include "../src/runtime/camera_options.h"
#include <assert.h>

static int restored;

static int restore(void *context, const DaveCameraOptions *options) {
    assert(options->component == context);
    assert(options->camera_id == -47);
    assert(options->post_processing == 1 && options->shadows == 0);
    ++restored;
    return 1;
}

int main(void) {
    DaveCameraOptionsState state = {0};
    unsigned char camera = 0, replacement = 0;
    assert(dave_camera_options_record(&state, &camera, -47, 1, 0) == 1);
    assert(state.count == 1);
    assert(state.cameras[0].component == &camera);
    assert(state.cameras[0].camera_id == -47);
    assert(dave_camera_options_record(&state, &camera, -47, 0, 1) == 0);
    assert(dave_camera_options_record(&state, &replacement, -47, 1, 1) == -1);
    assert(dave_camera_options_restore(&state, &camera, restore) == 1);
    assert(restored == 1 && state.count == 0);
    assert(dave_camera_options_restore(&state, &camera, restore) == 0);
    return 0;
}
