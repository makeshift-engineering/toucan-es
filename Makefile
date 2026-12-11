# Developer and CI entry points. `make help` lists the targets.
#
# Storage targets take a CMake preset from storage/CMakePresets.json:
#   PRESET=asan make storage storage-test

PRESET ?= dev

CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy
RUN_CLANG_TIDY ?= run-clang-tidy

# Set to a git revision (CI uses the pull request's base branch) to lint only
# the C and C++ sources changed since it. Empty lints every source.
LINT_BASE ?=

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
	@echo "  coverage      run the tests with the coverage preset and write a line coverage report"
	@echo "  fmt           format C and C++ sources under storage/ in place"
	@echo "  fmt-check     fail if any source under storage/ is not formatted"
	@echo "  lint          run clang-tidy over storage/ sources (LINT_BASE=<rev>: changed ones only)"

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

# Always uses the coverage preset, whatever PRESET is. Counters from earlier
# runs are cleared first, so the report covers this run only.
COVERAGE_BUILD := storage/build/coverage

.PHONY: coverage
coverage:
	@if [ -d $(COVERAGE_BUILD) ]; then find $(COVERAGE_BUILD) -name '*.gcda' -delete; fi
	$(MAKE) --no-print-directory PRESET=coverage storage-test
	@mkdir -p $(COVERAGE_BUILD)/report
	cd storage && gcovr --root . --filter src/ --txt --print-summary \
		--html-details build/coverage/report/index.html build/coverage
	@echo "coverage: open $(COVERAGE_BUILD)/report/index.html"

.PHONY: fmt
fmt:
	$(CLANG_FORMAT) -i $(STORAGE_SOURCES)

.PHONY: fmt-check
fmt-check:
	$(CLANG_FORMAT) --dry-run --Werror $(STORAGE_SOURCES)

# Depends on the build so compile_commands.json reflects the current CMake files.
# run-clang-tidy treats each file argument as a regex matched against the paths
# in compile_commands.json. Headers are checked through the sources that include
# them, and their diagnostics are reported (clang-tidy's default header filter).
RUN_TIDY = $(RUN_CLANG_TIDY) -quiet -p $(STORAGE_BUILD) -clang-tidy-binary $(CLANG_TIDY)
LINT_ALL = '/storage/(src|tests|tools)/'

# With LINT_BASE, only sources changed since it are linted. A changed header can
# affect any source, so it means linting everything, and so does a LINT_BASE git
# cannot diff against (for example, a commit missing after a force-push).
.PHONY: lint
lint: storage-build
ifeq ($(LINT_BASE),)
	$(RUN_TIDY) $(LINT_ALL)
else
	@if ! files=$$(git diff --name-only --diff-filter=ACMR --merge-base $(LINT_BASE) -- \
			'storage/*.c' 'storage/*.cc' 'storage/*.cpp' 'storage/*.h' 'storage/*.hpp'); then \
		echo "lint: cannot diff against $(LINT_BASE); linting every source"; \
		$(RUN_TIDY) $(LINT_ALL); \
	elif [ -z "$$files" ]; then \
		echo "lint: no C or C++ files changed since $(LINT_BASE)"; \
	elif printf '%s\n' $$files | grep -qE '\.(h|hpp)$$'; then \
		echo "lint: headers changed since $(LINT_BASE); linting every source"; \
		$(RUN_TIDY) $(LINT_ALL); \
	else \
		echo "lint:" $$files; \
		$(RUN_TIDY) $$files; \
	fi
endif
