#include "capi/error.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace tstore::capi {

tstore_status set_error(tstore_error* err, tstore_status code, std::string_view function,
                        std::string_view detail, int32_t os_error) noexcept {
  if (err == nullptr) {
    return code;
  }
  err->code = code;
  err->os_error = os_error;

  // Assemble the message in place: no allocation, so this cannot fail.
  constexpr std::size_t kCapacity = sizeof(err->message) - 1;  // room for the NUL
  std::size_t length = 0;
  const auto append = [&](std::string_view text) {
    const std::size_t n = std::min(text.size(), kCapacity - length);
    if (n > 0) {
      std::memcpy(err->message + length, text.data(), n);
      length += n;
    }
  };
  if (!function.empty()) {
    append(function);
    append(": ");
  }
  append(detail);
  err->message[length] = '\0';
  return code;
}

}  // namespace tstore::capi
