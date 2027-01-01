static float speed_squared(void *car) {
    unsigned char *target = (unsigned char *)car + CAR_TARGET;
    void *vtable;
    uintptr_t getter;
    if (!memory_read_pointer(target, &vtable) || vtable != game_image + TARGET_VTABLE ||
        !memory_read((unsigned char *)vtable + 0x10, &getter, sizeof(getter)) ||
        getter != (uintptr_t)game_image + VELOCITY_GETTER) {
        return -1.0f;
    }
    _Alignas(16) float velocity[4] = {0};
    ((VelocityGetter)(game_image + VELOCITY_GETTER))(target, velocity);
    float sum = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!float_is_finite(velocity[i])) {
            return -1.0f;
        }
        sum += velocity[i] * velocity[i];
    }
    return sum;
}
