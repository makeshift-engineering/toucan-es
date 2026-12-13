# Developer and CI entry points. `make help` lists the targets.
#
# Storage targets take a CMake preset from storage/CMakePresets.json:
#   PRESET=asan make storage storage-test

PRESET ?= dev

GO ?= go
GOLANGCI_LINT ?= golangci-lint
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

# Tracked and new (not ignored) Go files.
GO_SOURCES = $(shell git ls-files --cached --others --exclude-standard -- '*.go')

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
	@echo "  fmt           format C, C++ and Go sources in place"
	@echo "  fmt-check     fail if any C, C++ or Go source is not formatted"
	@echo "  lint          run clang-tidy over storage/ sources (LINT_BASE=<rev>: changed ones only)"
	@echo "  go-test       run Go unit tests with -race -short"
	@echo "  go-lint       run gofmt, golangci-lint and package dependency checks"
	@echo "  check-deps    verify pkg/ does not import internal/ and cgo stays in internal/storage/tstore"
	@echo "  gen           run go generate"
	@echo "  check-gen     run make gen and fail if generated files differ"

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
	@if [ -n "$(GO_SOURCES)" ]; then gofmt -w $(GO_SOURCES); fi

.PHONY: fmt-check
fmt-check:
	$(CLANG_FORMAT) --dry-run --Werror $(STORAGE_SOURCES)
	@if [ -n "$(GO_SOURCES)" ]; then \
		unformatted=$$(gofmt -l $(GO_SOURCES)) || exit $$?; \
		if [ -n "$$unformatted" ]; then echo "$$unformatted"; exit 1; fi; \
	fi

.PHONY: go-test
go-test:
	@if [ -n "$(GO_SOURCES)" ]; then $(GO) test -race -short ./...; else echo "go-test: no Go packages yet"; fi

.PHONY: check-deps
check-deps:
	@if [ -d pkg ]; then \
		pkgs=$$($(GO) list ./pkg/...) || exit $$?; \
		for p in $$pkgs; do \
			deps=$$($(GO) list -f '{{join .Deps "\n"}}' "$$p") || exit $$?; \
			if printf '%s\n' "$$deps" | grep -q '^github\.com/makeshift-engineering/toucan-es/internal/'; then \
				echo "check-deps: $$p imports internal/" >&2; exit 1; \
			fi; \
		done; \
	fi
	@if [ -n "$(GO_SOURCES)" ]; then \
		cgo_list=$$($(GO) list -f '{{if .CgoFiles}}{{.ImportPath}}{{end}}' ./...) || exit $$?; \
		cgo_pkgs=$$(printf '%s\n' "$$cgo_list" | grep -v '^$$' | grep -v '^github\.com/makeshift-engineering/toucan-es/internal/storage/tstore$$' || true); \
		if [ -n "$$cgo_pkgs" ]; then \
			echo "check-deps: cgo outside internal/storage/tstore: $$cgo_pkgs" >&2; exit 1; \
		fi; \
	fi

.PHONY: go-lint
go-lint: fmt-check check-deps
	@if [ -n "$(GO_SOURCES)" ]; then $(GOLANGCI_LINT) run ./...; fi

.PHONY: gen
gen:
	@if [ -n "$(GO_SOURCES)" ]; then $(GO) generate ./...; else echo "gen: no Go packages yet"; fi

.PHONY: check-gen
check-gen: gen
	@if [ -n "$$(git status --porcelain)" ]; then \
		echo "check-gen: generated files are out of date" >&2; \
		git status --short >&2; \
		exit 1; \
	fi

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
