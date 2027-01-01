/* Sample once per player simulation step. Photo Mode uses the first driver
   to decide the new state, but applies it to the entire field. */
static int lights_edge(int down) {
    static int held;
    int pressed = down && !held;
    held = down;
    return pressed;
}
static Byte driving_lights(Byte *car, float dt) {
    if (dt > 0 && *(unsigned *)(car + 0x4de8) != 1) {
        void *sim = pointer(pointer(pointer(image, 0x1ddace0), 0x48), 0xd0);
        void *drivers = pointer(sim, 0x370);
        if (drivers && drivers != pointer(sim, 0x378) && pointer(pointer(drivers, 0), 0x28) == car &&
            lights_edge(binding_pressed(lights_pad, lights_key))) {
            Byte on = !car[0x50b2];
            ((void (*)(Byte *, Byte))(image + 0xd44dc8))(car, on);
            ((void (*)(Byte *, Byte, Byte))(image + 0x5c5c80))(car, on, 1);
        }
    }
    return ((Byte (*)(Byte *, float))(image + 0x59ab88))(car, dt);
}
static int setup_headlights(void) {
    if (!lights_pad && !lights_key) return 1;
    return matches(0xd44dc8, "\x80\xb9\xbc\x50\x00\x00\x00", 7) &&
           matches(0x5c5c80, "\x48\x83\xec\x28\x33\xc0", 6) && matches(0x19a81d, "\xe8\x66\x03\x40\x00", 5) &&
           drift_call(0x19a81d, relay + 1088, driving_lights, 0);
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_lights_test(int down) {
    return lights_pad == 0x80 && lights_key == VK_F3 && lights_edge(down);
}
#endif
