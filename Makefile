LANG_NAME ?=
LANG_DIR ?=
TIMEOUT ?= 10
MAX_TIME ?= 60
MAX_LEN ?= 4096
FUZZER_DIR ?= .
CORPUS_DIR ?=
TREE_SITTER ?= tree-sitter
DIFF_UNMERGED ?= auto

CFLAGS ?= -Og -g -Wall -Wextra -Wno-unused-but-set-variable
SAN_FLAGS = -fsanitize=address,undefined -fsanitize-ignorelist=ignorelist.ini
PKG_CFLAGS = $(shell pkg-config --cflags tree-sitter)
PKG_LDLIBS = $(shell pkg-config --libs tree-sitter)
LANGUAGE = $(if $(LANG_NAME),tree_sitter_$(LANG_NAME),$(error LANG_NAME must be set))

ifeq ($(DIFF_UNMERGED),auto)
  ifneq ($(LANG_DIR),)
    HAS_MERGEABLE := $(shell jq -r '((.mergeable_externals // []) | length > 0)' "$(LANG_DIR)/src/grammar.json" 2>/dev/null)
  endif
else ifneq ($(filter 1 true yes,$(DIFF_UNMERGED)),)
  HAS_MERGEABLE := true
endif

.DELETE_ON_ERROR:

fuzz: $(FUZZER_DIR)/fuzzer $(FUZZER_DIR)/dict
	@mkdir -p $(FUZZER_DIR)/artifacts $(FUZZER_DIR)/out
	$(<D)/$(<F) $(FUZZER_DIR)/out $(CORPUS_DIR) \
		-dict=$(word 2,$^) -artifact_prefix=$(FUZZER_DIR)/artifacts/ \
		-timeout=$(TIMEOUT) -max_total_time=$(MAX_TIME) -max_len=$(MAX_LEN)

$(FUZZER_DIR)/dict: $(LANG_DIR)/src/grammar.json dict.jq
	@mkdir -p $(@D)
	jq -rf dict.jq "$<" > $@

$(FUZZER_DIR)/unmerged/parser.c: $(LANG_DIR)/src/grammar.json
	@mkdir -p $(@D)
	$(TREE_SITTER) generate --no-merge-externals "$<" -o "$(@D)"

$(FUZZER_DIR)/unmerged/parser.o: $(FUZZER_DIR)/unmerged/parser.c
	clang -std=c11 -I$(@D) -D$(LANGUAGE)=$(LANGUAGE)_unmerged $(CFLAGS) $(SAN_FLAGS) -c "$<" -o "$@"

$(FUZZER_DIR)/unmerged/mergeable_mask.h: $(LANG_DIR)/src/grammar.json mergeable.jq
	@mkdir -p $(@D)
	jq -rf mergeable.jq "$<" > $@

FUZZER_DEPS = fuzzer.c $(LANG_DIR)/src/parser.c $(wildcard $(LANG_DIR)/src/scanner.c)
FUZZER_HDRS =
FUZZER_DEFS = -DTS_LANG=$(LANGUAGE)

ifeq ($(HAS_MERGEABLE),true)
  FUZZER_DEPS += $(FUZZER_DIR)/unmerged/parser.o
  FUZZER_HDRS += $(FUZZER_DIR)/unmerged/mergeable_mask.h
  FUZZER_DEFS += -DTS_LANG_UNMERGED=$(LANGUAGE)_unmerged -I$(FUZZER_DIR)/unmerged
endif

$(FUZZER_DIR)/fuzzer: $(FUZZER_DEPS) $(FUZZER_HDRS)
	@mkdir -p $(@D)
	clang -std=c11 -I$(LANG_DIR)/src $(FUZZER_DEFS) $(CFLAGS) -fsanitize=fuzzer $(SAN_FLAGS) $(PKG_CFLAGS) $(FUZZER_DEPS) $(PKG_LDLIBS) $(LDLIBS) -o $@

.PHONY: fuzz clean
clean:
	@rm -rf $(FUZZER_DIR)/artifacts $(FUZZER_DIR)/out $(FUZZER_DIR)/dict $(FUZZER_DIR)/fuzzer $(FUZZER_DIR)/unmerged
