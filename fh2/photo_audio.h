#pragma once

// Both Horizon PhotoModeScene handlers map these accepted keys to Promo_Zoom.
// In Effects mode the focused control supplies the sound instead.
static int photo_effects_zoom(unsigned state, unsigned key, unsigned accepted) {
    return state == 1 && accepted && (key == 0x4c || key == 0x52);
}
static int suppress_photo_zoom(void *page, unsigned key, unsigned accepted) {
    return page && accepted && (key == 0x4c || key == 0x52) &&
           photo_effects_zoom(*(const unsigned *)((const unsigned char *)page + 0x1194), key, accepted);
}
