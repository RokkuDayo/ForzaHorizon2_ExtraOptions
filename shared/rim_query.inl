static int plan_query(const char *query, QueryPlan *plan) {
    if (!query) {
        return 0;
    }
    size_t length = 0;
    while (length < QUERY_CAPACITY && query[length]) {
        ++length;
    }
    if (length == QUERY_CAPACITY) {
        return 0;
    }
    *plan = (QueryPlan){.source_size = length};
    size_t prefix = sizeof(category_prefix) - 1;
    size_t order = sizeof(category_order) - 1;
    if (length >= prefix + order && memory_equal(query, category_prefix, prefix) &&
        memory_equal(query + length - order, category_order, order) &&
        text_find(query, length, category_source) && !text_find(query, length, " UNION ")) {
        return add_edit(plan, length - order, 0, extra_categories);
    }
    prefix = sizeof(rims_prefix) - 1;
    order = sizeof(rims_order) - 1;
    if (length < prefix + order || !memory_equal(query, rims_prefix, prefix) ||
        !memory_equal(query + length - order, rims_order, order)) {
        return 0;
    }
    if (text_find(query, length - order, rims_filter)) {
        return replace_fragment(query, plan, rims_filter, all_rims_filter) &&
               replace_fragment(query, plan, rims_order, all_rims_order);
    }
    return text_find(query, length - order, stock_join_source) && plan_stock_query(query, plan);
}

static size_t edit_query(const char *query, const QueryPlan *plan, char *output, size_t capacity) {
    size_t read = 0, written = 0;
    for (unsigned i = 0; i < plan->count; ++i) {
        const QueryEdit *edit = &plan->edits[i];
        size_t unchanged = edit->offset - read;
        size_t replacement = text_length(edit->replacement);
        if (unchanged >= capacity - written || replacement >= capacity - written - unchanged) return 0;
        memory_copy(output + written, query + read, unchanged);
        written += unchanged;
        memory_copy(output + written, edit->replacement, replacement);
        written += replacement;
        read = edit->offset + edit->removed_size;
    }
    size_t tail = plan->source_size - read;
    if (tail >= capacity - written) return 0;
    memory_copy(output + written, query + read, tail + 1);
    return written + tail;
}

static void load_rim_query(void *collection, const char *query, void *database) {
    QueryPlan edit;
    if (!plan_query(query, &edit)) {
        original_load(collection, query, database);
        return;
    }
    char *combined = allocate(QUERY_CAPACITY);
    if (!combined) {
        original_load(collection, query, database);
        return;
    }
    int changed = edit_query(query, &edit, combined, QUERY_CAPACITY) != 0;
    if (changed && edit.stock_names && !prepare_stock_names(database)) {
        changed = 0;
    }
    // The native loader copies the SQL before preparing the statement.
    original_load(collection, changed ? combined : query, database);
    free_query(combined);
}
