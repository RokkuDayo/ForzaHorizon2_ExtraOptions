#pragma once
// FH2's nearest disk grids. Both Motorsport generators bake the density
// into the cache comparison, cache update and float used for grid spacing.
static const wchar_t *const sample_words[] = {NULL, L"256", L"512", L"1024", L"2048", L"4096"};
typedef struct {
    unsigned offset[3], before[3], after[3];
} SamplePlan;
static int sample_plan(unsigned char *base, int preset, SamplePlan *plan) {
    static const unsigned density[] = {0, 580, 1165, 2316, 4627, 9269};
    if (preset <= 0 || (unsigned)preset >= ARRAY_COUNT(density)) return 0;
    for (unsigned i = 0; i < 3; i++)
        memory_copy(plan->before + i, base + plan->offset[i], 4);
    unsigned old = plan->before[0];
    float grid;
    memory_copy(&grid, plan->before + 2, 4);
    if ((old != 295 && old != 587 && old != 1170) || old != plan->before[1] || grid != (float)old) return 0;
    plan->after[0] = plan->after[1] = density[preset];
    grid = (float)density[preset];
    memory_copy(plan->after + 2, &grid, 4);
    return 1;
}
