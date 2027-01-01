static int add_edit(QueryPlan *plan, size_t offset, size_t removed, const char *replacement) {
    if (plan->count == ARRAY_COUNT(plan->edits) || offset > plan->source_size ||
        removed > plan->source_size - offset) {
        return 0;
    }
    unsigned index = plan->count;
    while (index && plan->edits[index - 1].offset > offset)
        --index;
    if ((index && plan->edits[index - 1].offset + plan->edits[index - 1].removed_size > offset) ||
        (index < plan->count && offset + removed > plan->edits[index].offset)) {
        return 0;
    }
    for (unsigned i = plan->count; i > index; --i)
        plan->edits[i] = plan->edits[i - 1];
    plan->edits[index] = (QueryEdit){offset, removed, replacement};
    ++plan->count;
    return 1;
}

static int replace_fragment(const char *query, QueryPlan *plan, const char *source, const char *replacement) {
    const char *found = text_find_unique(query, plan->source_size, source);
    return found && add_edit(plan, (size_t)(found - query), text_length(source), replacement);
}
