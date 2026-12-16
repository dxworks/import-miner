# make            build for this machine   -> build/native/import-miner
# make test       build and run the test suite
# make dist       cross-build all release binaries with zig -> build/dist/
CC     ?= cc
CFLAGS ?= -O2
OUT    ?= build/native
EXE    ?= $(OUT)/import-miner
WARN    = -Wall -Wextra

TS       = vendor/tree-sitter
GRAMMARS = $(notdir $(wildcard vendor/grammars/*))
OBJS     = $(patsubst src/%.c,$(OUT)/%.o,$(wildcard src/*.c)) $(OUT)/tree-sitter.o $(GRAMMARS:%=$(OUT)/grammar-%.o)

# zig target triple for each release binary
PLATFORMS = darwin-arm64 darwin-amd64 linux-arm64 linux-amd64 windows-amd64
triple_darwin-arm64  = aarch64-macos.11.0
triple_darwin-amd64  = x86_64-macos.11.0
triple_linux-arm64   = aarch64-linux-musl
triple_linux-amd64   = x86_64-linux-musl
triple_windows-amd64 = x86_64-windows-gnu

.PHONY: all test dist clean $(PLATFORMS)
all: $(EXE)

$(EXE): $(OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS) -lpthread

$(OUT)/%.o: src/%.c $(wildcard src/*.h)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) -std=gnu11 -I$(TS)/include -c $< -o $@

$(OUT)/tree-sitter.o: $(TS)/src/lib.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -w -std=gnu11 -I$(TS)/include -I$(TS)/src -c $< -o $@

# parser.c and scanner.c of a grammar, compiled as one unit
$(OUT)/grammar-%.o: vendor/grammars/%/parser.c
	@mkdir -p $(OUT)
	printf '#include "%s"\n' $(notdir $(wildcard $(dir $<)parser.c $(dir $<)scanner.c)) | $(CC) $(CFLAGS) -w -std=gnu11 -I$(dir $<) -x c -c - -o $@

test: $(EXE)
	python3 tests/run.py $(EXE)

dist: $(PLATFORMS)

$(PLATFORMS):
	$(MAKE) OUT=build/$@ CC="zig cc -target $(triple_$@)" LDFLAGS=-s \
	  EXE=build/dist/import-miner-$@$(if $(findstring windows,$@),.exe)
	@rm -f build/dist/*.lib

clean:
	rm -rf build
