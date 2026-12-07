# Developer and CI entry points. `make help` lists the targets.
#
# Storage targets take a CMake preset from storage/CMakePresets.json:
#   PRESET=asan make storage storage-test

PRESET ?= dev

CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy
RUN_CLANG_TIDY ?= run-clang-tidy

STORAGE_BUILD := storage/build/$(PRESET)

# Tracked and new (not ignored) C and C++ files under storage/.
STORAGE_SOURCES = $(shell git ls-files --cached --others --exclude-standard -- \
	'storage/*.c' 'storage/*.cc' 'storage/*.cpp' 'storage/*.h' 'storage/*.hpp')

# Targets run one at a time even under `make -j`: `make bootstrap storage`
# must not configure the same build directory twice in parallel. Ninja
# parallelizes the builds themselves.
.NOTPARALLEL:

.DEFAULT_GOAL := help

.PHONY: help
help:
	@echo "Usage: make <target> [PRESET=<preset>]   (default PRESET=dev)"
	@echo
	@echo "  bootstrap     check tools, fetch vcpkg dependencies, install the pre-commit hook"
	@echo "  storage       configure, build and install tstore into storage/build/install/<preset>"
	@echo "  storage-test  build and run the unit and golden tests"
	@echo "  golden        build and run the golden corpus tests only"
	@echo "  fmt           format C and C++ sources under storage/ in place"
	@echo "  fmt-check     fail if any source under storage/ is not formatted"
	@echo "  lint          run clang-tidy over storage/ sources"

.PHONY: bootstrap
bootstrap:
	scripts/bootstrap.sh $(PRESET)

# Configure once per preset; rerun when the presets or the manifest change.
# Later changes to CMakeLists.txt are picked up by `cmake --build` itself.
$(STORAGE_BUILD)/CMakeCache.txt: storage/CMakePresets.json storage/vcpkg.json
	cd storage && cmake --preset $(PRESET)
	@touch $@

.PHONY: storage-build
storage-build: $(STORAGE_BUILD)/CMakeCache.txt
	cd storage && cmake --build --preset $(PRESET)

.PHONY: storage
storage: storage-build
	cd storage && cmake --install build/$(PRESET)

.PHONY: storage-test
storage-test: storage-build
	cd storage && ctest --preset $(PRESET)

.PHONY: golden
golden: storage-build
	cd storage && ctest --preset $(PRESET) -L golden

.PHONY: fmt
fmt:
	$(CLANG_FORMAT) -i $(STORAGE_SOURCES)

.PHONY: fmt-check
fmt-check:
	$(CLANG_FORMAT) --dry-run --Werror $(STORAGE_SOURCES)

.PHONY: lint
lint: $(STORAGE_BUILD)/CMakeCache.txt
	$(RUN_CLANG_TIDY) -quiet -p $(STORAGE_BUILD) -clang-tidy-binary $(CLANG_TIDY) \
		'/storage/(src|tests|tools)/'
