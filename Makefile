LANG_NAME ?=
LANG_DIR ?=
TIMEOUT ?= 10
MAX_TIME ?= 60
MAX_LEN ?= 4096
FUZZER_DIR ?= .
CORPUS_DIR ?=

CFLAGS ?= -Og -g -Wall -Wextra -Wno-unused-but-set-variable

.DELETE_ON_ERROR:

fuzz: $(FUZZER_DIR)/fuzzer $(FUZZER_DIR)/dict
	@mkdir -p $(FUZZER_DIR)/artifacts $(FUZZER_DIR)/out
	$(<D)/$(<F) $(FUZZER_DIR)/out $(CORPUS_DIR) \
		-dict=$(word 2,$^) -artifact_prefix=$(FUZZER_DIR)/artifacts/ \
		-timeout=$(TIMEOUT) -max_total_time=$(MAX_TIME) -max_len=$(MAX_LEN)

$(FUZZER_DIR)/dict: $(LANG_DIR)/src/grammar.json dict.jq
	@mkdir -p $(@D)
	jq -rf dict.jq "$<" > $@

$(FUZZER_DIR)/fuzzer: override CFLAGS += -fsanitize=fuzzer,address,undefined -fsanitize-ignorelist=ignorelist.ini
$(FUZZER_DIR)/fuzzer: override CFLAGS += $(shell pkg-config --cflags tree-sitter)
$(FUZZER_DIR)/fuzzer: override LDLIBS += $(shell pkg-config --libs tree-sitter)
$(FUZZER_DIR)/fuzzer: fuzzer.c $(LANG_DIR)/src/parser.c $(wildcard $(LANG_DIR)/src/scanner.c)
	$(eval LANGUAGE = $(if $(LANG_NAME),tree_sitter_$(LANG_NAME),$(error LANG_NAME must be set)))
	@mkdir -p $(@D)
	clang -std=c11 -I$(LANG_DIR)/src -DTS_LANG=$(LANGUAGE) $(CFLAGS) $^ $(LDLIBS) -o $@

.PHONY: fuzz clean
clean:
	@rm -rf $(FUZZER_DIR)/artifacts $(FUZZER_DIR)/out $(FUZZER_DIR)/dict $(FUZZER_DIR)/fuzzer
