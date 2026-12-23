#ifdef NDEBUG
#error NDEBUG must not be defined
#endif

#ifndef TS_LANG
#error TS_LANG must be defined
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <tree_sitter/api.h>

const TSLanguage *TS_LANG(void);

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

static void fuzz_incremental_edit(TSParser *parser, TSTree *tree, const uint8_t *data, size_t len) {
    if (len == 0) {
        return;
    }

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

    ts_tree_delete(new_tree);
    free(edited);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, const size_t len) {
    if (len > UINT32_MAX) return 0;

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
    fuzz_incremental_edit(parser, tree, data, len);

    // Free all of the heap-allocated memory.
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return 0;
}
