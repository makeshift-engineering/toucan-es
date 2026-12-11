// struct_size handling for the single-value structs in tstore.h. The rules are
// in "Conventions" in docs/contracts/storage-abi.md: the library reads and
// writes at most struct_size bytes, treats fields beyond it as zero, and
// rejects a NULL struct or a struct_size below the struct's first published
// size. Callers report a false return as TSTORE_ERR_INVALID_ARGUMENT.
#ifndef TSTORE_CAPI_STRUCT_IO_H_
#define TSTORE_CAPI_STRUCT_IO_H_

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace tstore::capi {

// The size a struct had in the first ABI version that published it. Every
// struct in tstore.h was first published in 0.9, at its current size. When a
// release adds fields to one, specialize this for it with the old size, so
// callers compiled against the old header keep working.
template <typename T>
inline constexpr std::uint32_t kFirstPublishedSize = sizeof(T);

template <typename T>
concept AbiStruct =
    std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T> && requires(T value) {
      { value.struct_size } -> std::same_as<std::uint32_t&>;
    };

// Copies the caller's input struct *in into *out, which is the full size of
// this library's version. Fields the caller's version lacks are zero. Returns
// false, leaving *out unspecified, if in is null or in->struct_size is too
// small. out is the library's own struct and must not be null.
template <AbiStruct T>
[[nodiscard]] bool load_struct(const T* in, T* out) noexcept {
  static_assert(offsetof(T, struct_size) == 0, "struct_size must be the first field");
  if (in == nullptr) {
    return false;
  }
  std::uint32_t size = 0;
  std::memcpy(&size, in, sizeof size);
  if (size < kFirstPublishedSize<T>) {
    return false;
  }
  *out = T{};
  std::memcpy(out, in, std::min<std::size_t>(size, sizeof(T)));
  return true;
}

// Writes value into the caller's output struct *out, at most out->struct_size
// bytes of it. out->struct_size keeps the caller's value. Returns false,
// writing nothing, if out is null or out->struct_size is too small.
template <AbiStruct T>
[[nodiscard]] bool store_struct(const T& value, T* out) noexcept {
  static_assert(offsetof(T, struct_size) == 0, "struct_size must be the first field");
  if (out == nullptr) {
    return false;
  }
  std::uint32_t size = 0;
  std::memcpy(&size, out, sizeof size);
  if (size < kFirstPublishedSize<T>) {
    return false;
  }
  T copy = value;
  copy.struct_size = size;
  std::memcpy(out, &copy, std::min<std::size_t>(size, sizeof(T)));
  return true;
}

}  // namespace tstore::capi

#endif  // TSTORE_CAPI_STRUCT_IO_H_
