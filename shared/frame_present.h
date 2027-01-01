#pragma once

// Frame and Frame11 use mode 1 for half-rate presentation. The getter
// reads this field for pacing as well. Preserve all other modes.
static void frame_present_mode(unsigned char *frame, unsigned mode) {
    *(unsigned *)(frame + 0xa0) = mode == 1 ? 0 : mode;
}
