# conic core の組み立てとテスト（Mac の上）
#   make gen     定義から C のヘッダーと TypeScript を作る（keymap の表も作り直す）
#   make check   作った物が定義・keymap と合っているかだけ確かめる
#   make test    C の単体テスト ＋ wasm を Node で読み込む往復のテスト
#   make sim     build/conic-sim（Mac 用の練習の相手）を作り、見本の台本を流す
#   make wasm    build/conic-core.wasm
#   make typecheck  TypeScript の型の検査（TSC と TS_TYPES を渡す）

CC        ?= cc
WASM_CC   ?= /opt/homebrew/opt/llvm/bin/clang
PYTHON    ?= python3
NODE      ?= $(HOME)/.nvm/versions/node/v22.21.1/bin/node
BUILD     := build

WARN      := -Wall -Wextra -Wpedantic -Werror
CFLAGS    := -std=c11 $(WARN) -O2 -g
INC       := -Icore/include -Icore/gen -Isim

CORE_SRC  := $(sort $(wildcard core/src/*.c))
CORE_HDR  := $(wildcard core/include/conic/*.h) core/gen/conic_schema.h core/src/conic_internal.h
SIM_SRC   := sim/sim_board.c sim/gen/keymap_default.c
TEST_SRC  := $(sort $(wildcard tests/*.c))

WASM_FLAGS := --target=wasm32 -std=c11 $(WARN) -O2 -ffreestanding -nostdlib -fno-builtin \
              -isystem sim/wasm/include $(INC) \
              -Wl,--no-entry -Wl,--strip-all -Wl,-z,stack-size=131072 -Wl,--initial-memory=2097152

.PHONY: typecheck all gen keymap check test test-c test-wasm sim wasm clean

all: gen test sim wasm

gen:
	$(PYTHON) tools/gen.py
	$(PYTHON) tools/keymap_to_c.py

keymap:
	$(PYTHON) tools/keymap_to_c.py

check:
	$(PYTHON) tools/gen.py --check
	$(PYTHON) tools/keymap_to_c.py --check

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/conic-tests: $(CORE_SRC) $(SIM_SRC) $(TEST_SRC) $(CORE_HDR) sim/sim_board.h tests/test.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -Itests $(CORE_SRC) $(SIM_SRC) $(TEST_SRC) -o $@

$(BUILD)/conic-sim: $(CORE_SRC) $(SIM_SRC) sim/cli_main.c $(CORE_HDR) sim/sim_board.h | $(BUILD)
	$(CC) $(CFLAGS) -D_POSIX_C_SOURCE=200809L $(INC) $(CORE_SRC) $(SIM_SRC) sim/cli_main.c -o $@

$(BUILD)/conic-core.wasm: $(CORE_SRC) $(SIM_SRC) sim/wasm_main.c sim/wasm/libc.c $(CORE_HDR) sim/sim_board.h | $(BUILD)
	$(WASM_CC) $(WASM_FLAGS) $(CORE_SRC) $(SIM_SRC) sim/wasm_main.c sim/wasm/libc.c -o $@
	@echo "wasm: $@ $$(wc -c < $@ | tr -d ' ') bytes"

test-c: $(BUILD)/conic-tests
	$(PYTHON) tools/gen.py --check
	./$(BUILD)/conic-tests

test-wasm: $(BUILD)/conic-core.wasm
	$(NODE) --experimental-strip-types --no-warnings tests/wasm_roundtrip.test.ts $(BUILD)/conic-core.wasm

test: test-c test-wasm

sim: $(BUILD)/conic-sim
	./$(BUILD)/conic-sim --script sim/scripts/demo.txt

wasm: $(BUILD)/conic-core.wasm

# TypeScript の型の検査（アプリと同じ strict）。TSC に tsc の場所、TS_TYPES に @types の場所を渡す
#   make typecheck TSC=<アプリ>/node_modules/.bin/tsc TS_TYPES=<アプリ>/node_modules/@types
TSC       ?= tsc
TS_TYPES  ?= node_modules/@types
typecheck:
	$(TSC) --noEmit --strict --noUnusedLocals --noUnusedParameters --skipLibCheck --erasableSyntaxOnly \
	  --verbatimModuleSyntax --target es2022 --module esnext --moduleResolution bundler --allowImportingTsExtensions \
	  --lib es2022,dom,dom.iterable --typeRoots $(TS_TYPES) --types node gen/ts/*.ts tests/wasm_roundtrip.test.ts

clean:
	rm -rf build
