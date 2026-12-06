/*
 * tstore C ABI.
 *
 * This header must stay plain C11: fixed-width integer types, size_t, plain
 * structs and enums only. No C++ types, no STL, no exceptions.
 */
#ifndef TSTORE_TSTORE_H_
#define TSTORE_TSTORE_H_

#include <stddef.h>
#include <stdint.h>

/*
 * TSTORE_API marks the exported entry points. The library is compiled with
 * hidden visibility, so anything without this marker stays internal.
 */
#if defined(_WIN32)
#define TSTORE_API
#elif defined(__GNUC__) || defined(__clang__)
#define TSTORE_API __attribute__((visibility("default")))
#else
#define TSTORE_API
#endif

/* Exported functions never throw across the ABI. */
#ifdef __cplusplus
#define TSTORE_NOEXCEPT noexcept
#else
#define TSTORE_NOEXCEPT
#endif

/*
 * Version of this C interface, independent of the library's release version
 * (PROJECT_VERSION in CMakeLists.txt). Bump the minor version for additive
 * changes and the major version for breaking ones. Go refuses to start on a
 * different major or an older minor.
 */
#define TSTORE_ABI_VERSION_MAJOR 0u
#define TSTORE_ABI_VERSION_MINOR 9u
#define TSTORE_ABI_VERSION ((TSTORE_ABI_VERSION_MAJOR << 16) | TSTORE_ABI_VERSION_MINOR)

#ifdef __cplusplus
extern "C" {
#endif

/* Returns (major << 16) | minor of the ABI the library was built with. */
TSTORE_API uint32_t tstore_abi_version(void) TSTORE_NOEXCEPT;

#ifdef __cplusplus
}  /* extern "C" */
#endif

#endif /* TSTORE_TSTORE_H_ */
