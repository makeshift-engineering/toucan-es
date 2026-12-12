# Development and CI image for Toucan ES.
#
# Every tool that affects a build is pinned to an exact version. Pins name
# builds from the release's base repository
# (dl.fedoraproject.org/pub/fedora/linux/releases/45/Everything/), which never
# changes during the release. Do not pin a build that only exists in the
# updates repository: it is deleted when a newer update replaces it.
#
# GCC is the exception. Its runtime libraries (libgcc, libstdc++) are already
# in the base image, so the compiler must be built from the same sources. It is
# pinned by upstream version only, and dnf picks the build that matches the
# image.
#
# To update a tool, pick a version from those repository listings (or the
# upstream release page for CMake), rebuild the image, and run
# `make bootstrap storage storage-test` inside it.
#
# The build context is the repository root, so the vcpkg commit can be read
# from storage/vcpkg.json.

ARG FEDORA_IMAGE=fedora:45@sha256:a7d72ba2745b100a3351087472e5ee7b2450af7cf331e7673007e3817612839c

# Extract the vcpkg builtin-baseline in a separate stage, so that editing
# storage/vcpkg.json invalidates the vcpkg layer only when the baseline changes.
FROM ${FEDORA_IMAGE} AS vcpkg-baseline
COPY storage/vcpkg.json /tmp/vcpkg.json
RUN sed -n 's/.*"builtin-baseline"[[:space:]]*:[[:space:]]*"\([0-9a-f]\{40\}\)".*/\1/p' \
        /tmp/vcpkg.json > /baseline \
 && test -s /baseline

FROM ${FEDORA_IMAGE}

# Read by scripts/bootstrap.sh to warn when a host clang-format differs from
# the one in this image.
ARG GCC_VERSION=16.2.1
ARG LLVM_VERSION=23.1.2-2.fc45
ARG GO_VERSION=1.25.1
ARG GOLANGCI_LINT_VERSION=2.12.2

RUN dnf install -y --setopt=install_weak_deps=False \
        gcc-${GCC_VERSION} \
        gcc-c++-${GCC_VERSION} \
        clang-${LLVM_VERSION} \
        clang-tools-extra-${LLVM_VERSION} \
        compiler-rt-${LLVM_VERSION} \
        llvm-${LLVM_VERSION} \
        lldb-${LLVM_VERSION} \
        ninja-build-1.13.2-6.fc45 \
        pkgconf-pkg-config-2.5.1-2.fc45 \
        ccache-4.13.6-3.fc45 \
        gcovr-8.6-3.fc45 \
        gdb-17.2-6.fc45 \
        strace-7.2-1.fc45 \
        perf-7.2.11-300.fc45 \
        curl diffutils findutils git-core git-lfs make procps-ng python3 \
        shadow-utils sudo tar unzip which zip \
 && dnf clean all

# CMake from Kitware: Fedora 45 ships 4.3, and the project needs 4.5.
RUN case "$(uname -m)" in \
        x86_64)  arch=x86_64;  sha=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d ;; \
        aarch64) arch=aarch64; sha=3bec208f11ed96c173032eeaf97937c54dd246acefee22acd7794a6b4e70d536 ;; \
        *) echo "unsupported architecture: $(uname -m)" >&2; exit 1 ;; \
    esac \
 && curl -fsSL -o /tmp/cmake.tar.gz \
        "https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-linux-${arch}.tar.gz" \
 && echo "${sha}  /tmp/cmake.tar.gz" | sha256sum -c - \
 && mkdir /opt/cmake \
 && tar -xzf /tmp/cmake.tar.gz -C /opt/cmake --strip-components=1 \
 && rm /tmp/cmake.tar.gz

# Go toolchain and golangci-lint (pinned by version and checksum).
RUN case "$(uname -m)" in \
        x86_64)  go_arch=amd64; go_sha=7716a0d940a0f6ae8e1f3b3f4f36299dc53e31b16840dbd171254312c41ca12e; lint_sha=8df580d2670fed8fa984aac0507099af8df275e665215f5c7a2ae3943893a553 ;; \
        aarch64) go_arch=arm64; go_sha=65a3e34fb2126f55b34e1edfc709121660e1be2dee6bdf405fc399a63a95a87d; lint_sha=44cd40a8c76c86755375adfeea52cfd3533cb43d7bd647771e0ae065e166df3a ;; \
        *) echo "unsupported architecture: $(uname -m)" >&2; exit 1 ;; \
    esac \
 && curl -fsSL -o /tmp/go.tar.gz \
        "https://go.dev/dl/go${GO_VERSION}.linux-${go_arch}.tar.gz" \
 && echo "${go_sha}  /tmp/go.tar.gz" | sha256sum -c - \
 && tar -xzf /tmp/go.tar.gz -C /usr/local \
 && rm /tmp/go.tar.gz \
 && curl -fsSL -o /tmp/golangci-lint.tar.gz \
        "https://github.com/golangci/golangci-lint/releases/download/v${GOLANGCI_LINT_VERSION}/golangci-lint-${GOLANGCI_LINT_VERSION}-linux-${go_arch}.tar.gz" \
 && echo "${lint_sha}  /tmp/golangci-lint.tar.gz" | sha256sum -c - \
 && tar -xzf /tmp/golangci-lint.tar.gz -C /usr/local/bin --strip-components=1 \
        "golangci-lint-${GOLANGCI_LINT_VERSION}-linux-${go_arch}/golangci-lint" \
 && rm /tmp/golangci-lint.tar.gz

# vcpkg at the manifest's builtin-baseline. The vcpkg tool binary that
# bootstrap-vcpkg.sh downloads is pinned by that same commit.
ENV VCPKG_ROOT=/opt/vcpkg \
    VCPKG_DISABLE_METRICS=1
COPY --from=vcpkg-baseline /baseline /tmp/vcpkg-baseline
RUN git init -q "${VCPKG_ROOT}" \
 && git -C "${VCPKG_ROOT}" remote add origin https://github.com/microsoft/vcpkg.git \
 && git -C "${VCPKG_ROOT}" fetch -q --depth 1 origin "$(cat /tmp/vcpkg-baseline)" \
 && git -C "${VCPKG_ROOT}" checkout -q FETCH_HEAD \
 && "${VCPKG_ROOT}/bootstrap-vcpkg.sh" -disableMetrics \
 && rm /tmp/vcpkg-baseline

# Non-root user for the devcontainer. CI runs the image as root.
# The cache directories are mount points for persistent volumes; creating them
# here gives new volumes the right owner.
RUN useradd --create-home --uid 1000 --shell /bin/bash dev \
 && echo 'dev ALL=(ALL) NOPASSWD:ALL' > /etc/sudoers.d/dev \
 && chmod 0440 /etc/sudoers.d/dev \
 && mkdir -p /home/dev/.cache/vcpkg /home/dev/.cache/ccache /home/dev/.cache/go-build \
 && chown -R dev:dev /home/dev/.cache "${VCPKG_ROOT}" \
 && git config --system --add safe.directory "${VCPKG_ROOT}"

ENV PATH=/usr/local/go/bin:/opt/cmake/bin:${PATH} \
    CMAKE_C_COMPILER_LAUNCHER=ccache \
    CMAKE_CXX_COMPILER_LAUNCHER=ccache
