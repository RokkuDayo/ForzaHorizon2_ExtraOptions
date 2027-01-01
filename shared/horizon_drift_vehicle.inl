static CameraView camera_type(void *camera) {
    void *vtable;
    if (!memory_read_pointer(camera, &vtable)) {
        return 0;
    }
    for (unsigned index = 0; index < ARRAY_COUNT(camera_vtables); ++index) {
        if (vtable == image + camera_vtables[index]) {
            return (CameraView)(index + 1);
        }
    }
    return 0;
}

static void *car_body(void *camera, float velocity[4], float axis[4]) {
    void *target, *vtable, *body, *getter;
    if (!memory_read_pointer((unsigned char *)camera + 8, &target)) {
        return 0;
    }
    // Predicted targets wrap the same car; use its actual world velocity.
    for (unsigned depth = 0; depth < 3; ++depth) {
        if (!memory_read_pointer(target, &vtable)) {
            return 0;
        }
        if (vtable == image + TARGET_PREDICTED_VTABLE) {
            if (!memory_read_pointer((unsigned char *)target + 8, &target)) {
                return 0;
            }
            continue;
        }
        if ((vtable != image + TARGET_CAR_VTABLE && vtable != image + TARGET_PLAYER_CAR_VTABLE) ||
            !memory_read_pointer((unsigned char *)target + CAR_BODY_OFFSET, &body) || !body ||
            !memory_read_pointer((unsigned char *)vtable + 0x10, &getter) ||
            getter != image + NATIVE_CAR_VELOCITY) {
            return 0;
        }
        ((VectorGetter)getter)(target, velocity);
        if (!float_is_finite(velocity[0]) || !float_is_finite(velocity[1]) || !float_is_finite(velocity[2])) {
            return NULL;
        }
        if (axis) {
            if (!memory_read_pointer((unsigned char *)vtable + 0x20, &getter) ||
                getter != image + NATIVE_CAR_AXIS) {
                return NULL;
            }
            ((AxisGetter)getter)(target, axis, 2);
            if (!float_is_finite(axis[0]) || !float_is_finite(axis[1]) || !float_is_finite(axis[2])) {
                return NULL;
            }
        }
        return body;
    }
    return 0;
}
