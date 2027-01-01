#pragma once
// Construct a new UI record over the same result-set row. The factory owns
// the initial reference. Never shallow-copy native properties or listeners.
typedef unsigned char *CarRow;
typedef void **(*CatalogFactory)(void *, void *, void *);
static CarRow catalog_copy(CatalogFactory factory, CarRow row, unsigned state) {
    CarRow copy = NULL;
    factory(&copy, row + 0x40, row + 0x48);
    if (copy) {
        copy[state] = row[state];
        copy[state + 1] = row[state + 1];
        *(int *)(copy + state + 16) = *(int *)(row + state + 16);
    }
    return copy;
}
static CarRow *catalog_items(CarRow storage) {
    CarRow array = *(CarRow *)(storage + 0x28);
    return array ? *(CarRow **)(array + 0x28) : NULL;
}
// FM5 and FH2 move selected records to the front. Snapshot the order before
// selection, then restore only those positions in the regular portion.
static inline void catalog_recommend(CarRow list, void *arg, void (*native)(void *), CarRow table,
                                     CatalogFactory factory, unsigned state, void (*drop)(void *)) {
    CarRow storage = list ? *(CarRow *)(list + 0x50) : NULL;
    unsigned n = storage ? *(unsigned *)(storage + 0x30) : 0;
    CarRow *before = NULL;
    if (n && n <= 32768 && catalog_items(storage)) {
        before = HeapAlloc(GetProcessHeap(), 0, n * sizeof(*before));
        if (before) memory_copy(before, catalog_items(storage), n * sizeof(*before));
    }
    native(arg);
    if (!before) return;
    if (storage == *(CarRow *)(list + 0x50) && n == *(unsigned *)(storage + 0x30)) {
        CarRow *rows = catalog_items(storage);
        unsigned k = 0;
        while (rows && k < n && rows[k] && *(CarRow *)rows[k] == table && rows[k][state + 20])
            ++k;
        // Verify this is a move and the remaining records kept their order.
        unsigned j = k;
        for (unsigned i = 0; i < n && k; ++i) {
            if (j < n && before[i] == rows[j]) {
                ++j;
                continue;
            }
            unsigned r = 0;
            while (r < k && rows[r] != before[i])
                ++r;
            if (r == k) k = 0;
        }
        if (k && j == n) {
            unsigned pos = k;
            for (unsigned i = 0; i < n; ++i) {
                CarRow row = before[i];
                if (!row || *(CarRow *)row != table || !row[state + 20]) {
                    ++pos;
                    continue;
                }
                CarRow copy = catalog_copy(factory, row, state);
                if (!copy) continue;
                ((void (*)(void *, unsigned, void *))(*(void ***)list)[8])(list, pos++, copy);
                drop(copy);
            }
        }
    }
    HeapFree(GetProcessHeap(), 0, before);
}

// FM6 sorts marked records to the front of its temporary filtered list.
static inline void catalog_append(CarRow storage, CarRow table, CatalogFactory factory,
                                  void (*append)(void *, void *), void (*drop)(void *)) {
    unsigned n = storage ? *(unsigned *)(storage + 0x30) : 0;
    if (!n || n > 32768 || !catalog_items(storage)) return;
    for (unsigned i = 0; i < n; ++i) {
        // Append can reallocate the backing array.
        CarRow row = catalog_items(storage)[i];
        if (!row || *(CarRow *)row != table || !row[0x64]) continue;
        CarRow copy = catalog_copy(factory, row, 0x50);
        if (!copy) continue;
        append(storage, copy);
        drop(copy);
    }
}
