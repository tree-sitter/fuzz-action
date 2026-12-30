#ifdef NDEBUG
#error NDEBUG must not be defined
#endif

#ifndef TS_LANG
#error TS_LANG must be defined
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tree_sitter/api.h>

const TSLanguage *TS_LANG(void);
#ifdef TS_LANG_UNMERGED
const TSLanguage *TS_LANG_UNMERGED(void);
#endif

#ifdef TS_LANG_UNMERGED
#include "mergeable_mask.h"

#define TS_SERIALIZATION_BUFFER_SIZE 1024

typedef bool (*TSScannerOracleRescanFn)(
    void *ctx,
    const bool *valid_symbols,
    TSSymbol *out_symbol,
    uint32_t *out_start_byte,
    uint32_t *out_end_byte,
    char *out_state,
    uint32_t *out_state_len
);

typedef void (*TSScannerOracleCheckFn)(
    const TSLanguage *language,
    const bool *valid_symbols,
    bool orig_found,
    TSSymbol orig_symbol,
    uint32_t orig_start_byte,
    uint32_t orig_end_byte,
    const char *orig_state,
    uint32_t orig_state_len,
    TSScannerOracleRescanFn rescan,
    void *ctx
);

extern void ts_set_scanner_oracle(TSScannerOracleCheckFn fn) __attribute__((weak));

static bool oracle_result_eq(
    bool f1, TSSymbol s1, uint32_t a1, uint32_t b1, const char *st1, uint32_t l1,
    bool f2, TSSymbol s2, uint32_t a2, uint32_t b2, const char *st2, uint32_t l2
) {
    if (f1 != f2) return false;
    if (!f1) return true;
    return s1 == s2 && a1 == a2 && b1 == b2 && l1 == l2 && (l1 == 0 || memcmp(st1, st2, l1) == 0);
}

static const char *oracle_ext_name(uint32_t idx) {
    return idx < EXTERNAL_TOKEN_COUNT ? EXTERNAL_TOKEN_NAMES[idx] : "?";
}

static void scanner_oracle_check(
    const TSLanguage *language,
    const bool *valid_symbols,
    bool orig_found,
    TSSymbol orig_symbol,
    uint32_t orig_start_byte,
    uint32_t orig_end_byte,
    const char *orig_state,
    uint32_t orig_state_len,
    TSScannerOracleRescanFn rescan,
    void *ctx
) {
    if (language != TS_LANG_UNMERGED()) return;

    uint32_t n = EXTERNAL_TOKEN_COUNT;
    bool probe[EXTERNAL_TOKEN_COUNT > 0 ? EXTERNAL_TOKEN_COUNT : 1];
    TSSymbol psym = 0;
    uint32_t pstart = 0, pend = 0, pslen = 0;
    char pstate[TS_SERIALIZATION_BUFFER_SIZE];

    // Broaden: when the original scan matched an external token, enabling all
    // mergeable externals must return the exact same token, span, and state.
    if (orig_found) {
        bool changed = false;
        for (uint32_t i = 0; i < n; i++) {
            probe[i] = valid_symbols[i] || MERGEABLE_MASK[i];
            if (probe[i] != valid_symbols[i]) changed = true;
        }
        if (changed) {
            bool pfound = rescan(ctx, probe, &psym, &pstart, &pend, pstate, &pslen);
            if (!oracle_result_eq(orig_found, orig_symbol, orig_start_byte, orig_end_byte, orig_state, orig_state_len,
                                  pfound, psym, pstart, pend, pstate, pslen)) {
                const char *culprit = "<combination>";
                for (uint32_t i = 0; i < n; i++) {
                    if (!valid_symbols[i] && MERGEABLE_MASK[i]) {
                        memcpy(probe, valid_symbols, n * sizeof(bool));
                        probe[i] = true;
                        TSSymbol s2 = 0;
                        uint32_t a2 = 0, b2 = 0, l2 = 0;
                        char st2[TS_SERIALIZATION_BUFFER_SIZE];
                        bool f2 = rescan(ctx, probe, &s2, &a2, &b2, st2, &l2);
                        if (!oracle_result_eq(orig_found, orig_symbol, orig_start_byte, orig_end_byte, orig_state,
                                              orig_state_len, f2, s2, a2, b2, st2, l2)) {
                            culprit = oracle_ext_name(i);
                            pfound = f2; psym = s2; pstart = a2; pend = b2; pslen = l2;
                            break;
                        }
                    }
                }
                fprintf(stderr,
                        "mergeable_externals oracle (broaden): enabling `%s` changed scan result: "
                        "expected `%s` [%u..%u] (state=%uB), got %s [%u..%u] (state=%uB)\n",
                        culprit, oracle_ext_name(orig_symbol), orig_start_byte, orig_end_byte, orig_state_len,
                        pfound ? oracle_ext_name(psym) : "<none>", pstart, pend, pslen);
                assert(false);
            }
        }
    }

    // Narrow: when the original scan did not return a mergeable token, disabling
    // all mergeable externals must produce the exact same result.
    if (!orig_found || (orig_symbol < n && !MERGEABLE_MASK[orig_symbol])) {
        bool changed = false;
        for (uint32_t i = 0; i < n; i++) {
            probe[i] = valid_symbols[i] && !MERGEABLE_MASK[i];
            if (probe[i] != valid_symbols[i]) changed = true;
        }
        if (changed) {
            bool pfound = rescan(ctx, probe, &psym, &pstart, &pend, pstate, &pslen);
            if (!oracle_result_eq(orig_found, orig_symbol, orig_start_byte, orig_end_byte, orig_state, orig_state_len,
                                  pfound, psym, pstart, pend, pstate, pslen)) {
                const char *culprit = "<combination>";
                for (uint32_t i = 0; i < n; i++) {
                    if (valid_symbols[i] && MERGEABLE_MASK[i]) {
                        memcpy(probe, valid_symbols, n * sizeof(bool));
                        probe[i] = false;
                        TSSymbol s2 = 0;
                        uint32_t a2 = 0, b2 = 0, l2 = 0;
                        char st2[TS_SERIALIZATION_BUFFER_SIZE];
                        bool f2 = rescan(ctx, probe, &s2, &a2, &b2, st2, &l2);
                        if (!oracle_result_eq(orig_found, orig_symbol, orig_start_byte, orig_end_byte, orig_state,
                                              orig_state_len, f2, s2, a2, b2, st2, l2)) {
                            culprit = oracle_ext_name(i);
                            pfound = f2; psym = s2; pstart = a2; pend = b2; pslen = l2;
                            break;
                        }
                    }
                }
                fprintf(stderr,
                        "mergeable_externals oracle (narrow): disabling `%s` changed scan result: "
                        "expected %s [%u..%u] (state=%uB), got %s [%u..%u] (state=%uB)\n",
                        culprit, orig_found ? oracle_ext_name(orig_symbol) : "<none>", orig_start_byte, orig_end_byte,
                        orig_state_len, pfound ? oracle_ext_name(psym) : "<none>", pstart, pend, pslen);
                assert(false);
            }
        }
    }
}
#endif

typedef struct {
    uint32_t start_byte;
    uint32_t end_byte;
    TSPoint start_point;
    TSPoint end_point;
    uint32_t expected_children;
    uint32_t expected_named_children;
    uint32_t seen_children;
    uint32_t seen_named_children;
    uint32_t prev_child_end_byte;
    TSPoint prev_child_end_point;
    bool has_prev_child;
    bool has_error;
} Frame;

typedef struct {
    Frame *items;
    size_t len;
    size_t cap;
} FrameStack;

static void frame_stack_push(FrameStack *stack, Frame frame) {
    if (stack->len == stack->cap) {
        size_t new_cap = stack->cap ? stack->cap * 2 : 16;
        Frame *new_items = realloc(stack->items, new_cap * sizeof(Frame));
        assert(new_items != NULL);
        stack->items = new_items;
        stack->cap = new_cap;
    }
    stack->items[stack->len++] = frame;
}

static Frame frame_stack_pop(FrameStack *stack) {
    assert(stack->len > 0);
    return stack->items[--stack->len];
}

static Frame *frame_stack_top(FrameStack *stack) {
    assert(stack->len > 0);
    return &stack->items[stack->len - 1];
}

static bool point_eq(TSPoint a, TSPoint b) { return a.row == b.row && a.column == b.column; }

static bool point_le(TSPoint a, TSPoint b) { return a.row < b.row || (a.row == b.row && a.column <= b.column); }

static bool point_lt(TSPoint a, TSPoint b) { return a.row < b.row || (a.row == b.row && a.column < b.column); }

// 64-bit FNV-1a
static uint64_t hash_bytes(const uint8_t *data, size_t len) {
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static uint64_t next_u64(uint64_t *state) {
    uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

static TSPoint point_advance(TSPoint point, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (data[i] == '\n') {
            point.row++;
            point.column = 0;
        } else {
            point.column++;
        }
    }
    return point;
}

static void validate_changed_ranges(const TSTree *old_tree, const TSTree *new_tree, size_t new_len) {
    uint32_t count = 0;
    TSRange *ranges = ts_tree_get_changed_ranges(old_tree, new_tree, &count);
    if (count > 0) assert(ranges != NULL);
    for (uint32_t i = 0; i < count; i++) {
        assert(ranges[i].start_byte <= ranges[i].end_byte && ranges[i].end_byte <= new_len);
        assert(point_le(ranges[i].start_point, ranges[i].end_point));
        if (i > 0) {
            assert(ranges[i - 1].end_byte <= ranges[i].start_byte);
            assert(point_le(ranges[i - 1].end_point, ranges[i].start_point));
        }
    }
    free(ranges);
}

static void check_byte_lookup(TSNode root, uint32_t byte) {
    TSNode node = ts_node_descendant_for_byte_range(root, byte, byte);
    assert(!ts_node_is_null(node));
    assert(ts_node_start_byte(node) <= byte && byte <= ts_node_end_byte(node));

    TSNode named = ts_node_named_descendant_for_byte_range(root, byte, byte);
    assert(!ts_node_is_null(named));
    assert(ts_node_start_byte(named) <= byte && byte <= ts_node_end_byte(named));
    assert(ts_node_is_named(named) || ts_node_eq(named, root));
}

static void validate_tree(const TSTree *tree, size_t len) {
    const TSLanguage *lang = ts_tree_language(tree);
    assert(lang != NULL);
    uint32_t symbol_count = ts_language_symbol_count(lang);
    uint32_t field_count = ts_language_field_count(lang);

    TSNode root = ts_tree_root_node(tree);
    assert(!ts_node_is_null(root));

    TSTreeCursor cursor = ts_tree_cursor_new(root);
    FrameStack stack = {0};
    uint32_t visited = 0;
    bool reached_root = false;

    while (!reached_root) {
        TSNode node = ts_tree_cursor_current_node(&cursor);
        assert(!ts_node_is_null(node));
        assert(ts_node_language(node) == lang);
        assert(ts_tree_cursor_current_depth(&cursor) == stack.len);
        assert(ts_tree_cursor_current_descendant_index(&cursor) == visited);
        visited++;

        assert(ts_node_type(node) != NULL);
        assert(ts_node_grammar_type(node) != NULL);
        assert(ts_node_is_error(node) || ts_node_symbol(node) < symbol_count);

        uint32_t start_byte = ts_node_start_byte(node);
        uint32_t end_byte = ts_node_end_byte(node);
        TSPoint start_point = ts_node_start_point(node);
        TSPoint end_point = ts_node_end_point(node);
        assert(start_byte <= end_byte && end_byte <= len);
        assert(point_le(start_point, end_point));
        if (start_byte == end_byte) {
            assert(point_eq(start_point, end_point));
        } else {
            assert(point_lt(start_point, end_point));
            if (start_point.row == end_point.row) {
                assert(end_point.column - start_point.column == end_byte - start_byte);
            }
        }

        bool is_missing = ts_node_is_missing(node);
        bool is_error = ts_node_is_error(node);
        bool has_error = ts_node_has_error(node);
        if (is_missing) assert(start_byte == end_byte && has_error);
        if (is_error) assert(has_error);

        TSFieldId field_id = ts_tree_cursor_current_field_id(&cursor);
        const char *field_name = ts_tree_cursor_current_field_name(&cursor);
        assert((field_id != 0) == (field_name != NULL));
        assert(field_id <= field_count);

        uint32_t child_count = ts_node_child_count(node);
        uint32_t named_child_count = ts_node_named_child_count(node);
        assert(named_child_count <= child_count);
        if (stack.len > 0) {
            Frame *parent = frame_stack_top(&stack);
            assert(parent->start_byte <= start_byte && end_byte <= parent->end_byte);
            assert(point_le(parent->start_point, start_point) && point_le(end_point, parent->end_point));
            if (parent->has_prev_child) {
                assert(parent->prev_child_end_byte <= start_byte);
                assert(point_le(parent->prev_child_end_point, start_point));
            }
            parent->prev_child_end_byte = end_byte;
            parent->prev_child_end_point = end_point;
            parent->has_prev_child = true;
            parent->seen_children++;
            if (ts_node_is_named(node)) {
                parent->seen_named_children++;
            }
            if (has_error) {
                assert(parent->has_error);
            }
        }

        if (ts_tree_cursor_goto_first_child(&cursor)) {
            assert(child_count > 0);
            // clang-format off
            frame_stack_push(
                &stack,
                (Frame){
                     .start_byte = start_byte,
                     .end_byte = end_byte,
                     .start_point = start_point,
                     .end_point = end_point,
                     .expected_children = child_count,
                     .expected_named_children = named_child_count,
                     .has_error = has_error,
                }
            );
            // clang-format on
            continue;
        }

        assert(child_count == 0 && named_child_count == 0);
        while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
            if (!ts_tree_cursor_goto_parent(&cursor)) {
                assert(stack.len == 0);
                reached_root = true;
                break;
            }
            Frame finished = frame_stack_pop(&stack);
            assert(finished.seen_children == finished.expected_children);
            assert(finished.seen_named_children == finished.expected_named_children);
        }
    }

    assert(visited == ts_node_descendant_count(root));
    free(stack.items);
    ts_tree_cursor_delete(&cursor);

    char *sexp = ts_node_string(root);
    assert(sexp != NULL);
    free(sexp);

    uint32_t root_start = ts_node_start_byte(root);
    uint32_t root_end = ts_node_end_byte(root);
    check_byte_lookup(root, root_start);
    check_byte_lookup(root, root_start + (root_end - root_start) / 2);
    check_byte_lookup(root, root_end);
}

#ifdef TS_LANG_UNMERGED
static void report_tree_divergence(const char *reason, TSNode root_m, TSNode root_u) {
    char *sexp_m = ts_node_string(root_m);
    char *sexp_u = ts_node_string(root_u);
    fprintf(stderr, "mergeable_externals divergence: %s\n  merged:   %s\n  unmerged: %s\n", reason,
            sexp_m ? sexp_m : "<null>", sexp_u ? sexp_u : "<null>");
    free(sexp_m);
    free(sexp_u);
}

static void compare_trees(const TSTree *merged, const TSTree *unmerged) {
    TSNode root_m = ts_tree_root_node(merged);
    TSNode root_u = ts_tree_root_node(unmerged);

    bool err_m = ts_node_has_error(root_m);
    bool err_u = ts_node_has_error(root_u);
    if (err_m != err_u) {
        report_tree_divergence(err_m ? "merged tree has error but unmerged tree does not"
                                     : "unmerged tree has error but merged tree does not",
                               root_m, root_u);
        assert(err_m == err_u);
    }

    // Both trees contain syntax errors. state merging may legitimately perform extra
    // reductions before error recovery, so don't compare error-recovery subtrees.
    if (err_m) return;

    TSTreeCursor cur_m = ts_tree_cursor_new(root_m);
    TSTreeCursor cur_u = ts_tree_cursor_new(root_u);
    bool done = false;

    while (!done) {
        TSNode nm = ts_tree_cursor_current_node(&cur_m);
        TSNode nu = ts_tree_cursor_current_node(&cur_u);

        const char *type_m = ts_node_type(nm);
        const char *type_u = ts_node_type(nu);
        const char *field_m = ts_tree_cursor_current_field_name(&cur_m);
        const char *field_u = ts_tree_cursor_current_field_name(&cur_u);

        bool fields_eq = (field_m == NULL && field_u == NULL) ||
                         (field_m != NULL && field_u != NULL && strcmp(field_m, field_u) == 0);
        bool same = strcmp(type_m, type_u) == 0 && ts_node_is_named(nm) == ts_node_is_named(nu) &&
                    ts_node_is_extra(nm) == ts_node_is_extra(nu) && ts_node_start_byte(nm) == ts_node_start_byte(nu) &&
                    ts_node_end_byte(nm) == ts_node_end_byte(nu) &&
                    point_eq(ts_node_start_point(nm), ts_node_start_point(nu)) &&
                    point_eq(ts_node_end_point(nm), ts_node_end_point(nu)) && fields_eq &&
                    ts_node_child_count(nm) == ts_node_child_count(nu);
        if (!same) {
            report_tree_divergence("CST mismatch on error-free parse", root_m, root_u);
            assert(same);
        }

        bool child_m = ts_tree_cursor_goto_first_child(&cur_m);
        bool child_u = ts_tree_cursor_goto_first_child(&cur_u);
        assert(child_m == child_u);
        if (child_m) continue;

        for (;;) {
            bool sib_m = ts_tree_cursor_goto_next_sibling(&cur_m);
            bool sib_u = ts_tree_cursor_goto_next_sibling(&cur_u);
            assert(sib_m == sib_u);

            if (sib_m) break;

            bool par_m = ts_tree_cursor_goto_parent(&cur_m);
            bool par_u = ts_tree_cursor_goto_parent(&cur_u);
            assert(par_m == par_u);
            if (!par_m) {
                done = true;
                break;
            }
        }
    }

    ts_tree_cursor_delete(&cur_m);
    ts_tree_cursor_delete(&cur_u);
}
#endif

// clang-format off
static void fuzz_incremental_edit(
    TSParser *parser,
    TSTree *tree,
#ifdef TS_LANG_UNMERGED
    TSParser *unmerged_parser,
    TSTree *unmerged_tree,
#endif
    const uint8_t *data,
    size_t len
) {
    // clang-format on
    if (len == 0) return;

    uint64_t rng = hash_bytes(data, len);
    unsigned mode = (unsigned)(next_u64(&rng) % 3); // 0 = delete, 1 = insert, 2 = replace

    size_t start = 0;
    size_t old_len = 0;
    size_t ins_start = 0;
    size_t ins_len = 0;

    if (mode == 0) {
        // Delete a non-empty slice [start, start + old_len).
        start = (size_t)(next_u64(&rng) % len);
        old_len = 1 + (size_t)(next_u64(&rng) % (len - start));
    } else if (mode == 1) {
        // Insert a non-empty slice copied from data at start (0..len inclusive).
        start = (size_t)(next_u64(&rng) % (len + 1));
        ins_start = (size_t)(next_u64(&rng) % len);
        ins_len = 1 + (size_t)(next_u64(&rng) % (len - ins_start));
        if (ins_len > UINT32_MAX - len) ins_len = UINT32_MAX - len;
    } else {
        // Replace a non-empty slice [start, start + old_len) with a slice from data.
        start = (size_t)(next_u64(&rng) % len);
        old_len = 1 + (size_t)(next_u64(&rng) % (len - start));
        ins_start = (size_t)(next_u64(&rng) % len);
        ins_len = 1 + (size_t)(next_u64(&rng) % (len - ins_start));
        if (ins_len > UINT32_MAX - (len - old_len)) ins_len = UINT32_MAX - (len - old_len);
    }

    size_t tail_len = len - (start + old_len);
    size_t new_len = start + ins_len + tail_len;
    uint8_t *edited = malloc(new_len ? new_len : 1);
    assert(edited != NULL);
    if (start > 0) memcpy(edited, data, start);
    if (ins_len > 0) memcpy(edited + start, data + ins_start, ins_len);
    if (tail_len > 0) memcpy(edited + start + ins_len, data + start + old_len, tail_len);

    TSPoint start_point = point_advance((TSPoint){0, 0}, data, start);
    TSPoint old_end_point = point_advance(start_point, data + start, old_len);
    TSPoint new_end_point = point_advance(start_point, data + ins_start, ins_len);

    TSInputEdit edit = {
        .start_byte = (uint32_t)start,
        .old_end_byte = (uint32_t)(start + old_len),
        .new_end_byte = (uint32_t)(start + ins_len),
        .start_point = start_point,
        .old_end_point = old_end_point,
        .new_end_point = new_end_point,
    };

    ts_tree_edit(tree, &edit);
    TSTree *new_tree = ts_parser_parse_string(parser, tree, (const char *)edited, (uint32_t)new_len);
    assert(new_tree != NULL);

    validate_tree(new_tree, new_len);
    validate_changed_ranges(tree, new_tree, new_len);

#ifdef TS_LANG_UNMERGED
    ts_tree_edit(unmerged_tree, &edit);
    TSTree *new_unmerged_tree =
        ts_parser_parse_string(unmerged_parser, unmerged_tree, (const char *)edited, (uint32_t)new_len);
    assert(new_unmerged_tree != NULL);

    validate_tree(new_unmerged_tree, new_len);
    compare_trees(new_tree, new_unmerged_tree);
    ts_tree_delete(new_unmerged_tree);
#endif

    ts_tree_delete(new_tree);
    free(edited);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, const size_t len) {
    if (len > UINT32_MAX) return 0;

#ifdef TS_LANG_UNMERGED
    static bool oracle_initialized = false;
    if (!oracle_initialized) {
        if (ts_set_scanner_oracle) ts_set_scanner_oracle(scanner_oracle_check);
        oracle_initialized = true;
    }
#endif

    // Create a parser.
    TSParser *parser = ts_parser_new();
    assert(parser != NULL);

    // Set the parser's language.
    bool language_set = ts_parser_set_language(parser, TS_LANG());
    assert(language_set);

    // Build a syntax tree based on source code stored in a string.
    TSTree *tree = ts_parser_parse_string(parser, NULL, (const char *)data, (uint32_t)len);
    assert(tree != NULL);

    validate_tree(tree, len);
#ifdef TS_LANG_UNMERGED
    TSParser *unmerged_parser = ts_parser_new();
    assert(unmerged_parser != NULL);
    bool unmerged_set = ts_parser_set_language(unmerged_parser, TS_LANG_UNMERGED());
    assert(unmerged_set);

    TSTree *unmerged_tree = ts_parser_parse_string(unmerged_parser, NULL, (const char *)data, (uint32_t)len);
    assert(unmerged_tree != NULL);

    validate_tree(unmerged_tree, len);

    compare_trees(tree, unmerged_tree);
    fuzz_incremental_edit(parser, tree, unmerged_parser, unmerged_tree, data, len);

    ts_tree_delete(unmerged_tree);
    ts_parser_delete(unmerged_parser);
#else
    fuzz_incremental_edit(parser, tree, data, len);
#endif

    // Free all of the heap-allocated memory.
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return 0;
}
