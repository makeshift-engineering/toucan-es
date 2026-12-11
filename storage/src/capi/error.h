// Error reporting across the C ABI: filling tstore_error, and turning C++
// exceptions into a tstore_status. See "Conventions" and "Status codes" in
// docs/contracts/storage-abi.md.
#ifndef TSTORE_CAPI_ERROR_H_
#define TSTORE_CAPI_ERROR_H_

#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "tstore/tstore.h"

namespace tstore::capi {

// An error that carries the status to report across the ABI. Engine code
// throws it when a failure is easier to report from deep in a call stack than
// to return; guard() turns it into that status.
class Error : public std::runtime_error {
 public:
  Error(tstore_status code, const std::string& message, int32_t os_error = 0)
      : std::runtime_error(message), code_(code), os_error_(os_error) {}

  [[nodiscard]] tstore_status code() const noexcept {
    return code_;
  }
  [[nodiscard]] int32_t os_error() const noexcept {
    return os_error_;
  }

 private:
  tstore_status code_;
  int32_t os_error_;
};

// Fills *err, if err is not null, with code, os_error and the message
// "<function>: <detail>", truncated to fit and always NUL-terminated. Returns
// code, so a failing call can end with `return set_error(...)`. Never call it
// with TSTORE_OK: on success err must be left untouched.
tstore_status set_error(tstore_error* err, tstore_status code, std::string_view function,
                        std::string_view detail, int32_t os_error = 0) noexcept;

inline tstore_status not_implemented(tstore_error* err, std::string_view function) noexcept {
  return set_error(err, TSTORE_ERR_NOT_IMPLEMENTED, function, "not implemented");
}

// Runs body, the implementation of an exported function, so that no exception
// crosses the ABI. body returns a tstore_status and should fill err, with
// set_error, for the failures it returns; if it returns one without doing so,
// guard fills err with "no detail" rather than leave it stale. Exceptions map
// to:
//   Error                          its own code and os_error
//   std::system_error (OS errors)  TSTORE_ERR_IO, with the error number
//   std::bad_alloc, anything else  TSTORE_ERR_INTERNAL
//
// Callers need not initialise *err, so err->code is saved and restored as raw
// bytes: reading it as an integer before it is written would be undefined.
template <typename Body>
tstore_status guard(tstore_error* err, std::string_view function, Body&& body) noexcept {
  try {
    std::array<unsigned char, sizeof(tstore_status)> saved{};
    if (err != nullptr) {
      std::memcpy(saved.data(), &err->code, saved.size());
      err->code = TSTORE_OK;
    }
    const tstore_status status = std::forward<Body>(body)();
    if (err != nullptr) {
      if (status == TSTORE_OK) {
        std::memcpy(&err->code, saved.data(), saved.size());
      } else if (err->code != status) {
        return set_error(err, status, function, "no detail");
      }
    }
    return status;
  } catch (const Error& e) {
    return set_error(err, e.code(), function, e.what(), e.os_error());
  } catch (const std::bad_alloc&) {
    return set_error(err, TSTORE_ERR_INTERNAL, function, "out of memory");
  } catch (const std::system_error& e) {
    const std::error_category& category = e.code().category();
    if (category == std::system_category() || category == std::generic_category()) {
      return set_error(err, TSTORE_ERR_IO, function, e.what(), e.code().value());
    }
    return set_error(err, TSTORE_ERR_INTERNAL, function, e.what());
  } catch (const std::exception& e) {
    return set_error(err, TSTORE_ERR_INTERNAL, function, e.what());
  } catch (...) {
    return set_error(err, TSTORE_ERR_INTERNAL, function, "unknown exception");
  }
}

}  // namespace tstore::capi

#endif  // TSTORE_CAPI_ERROR_H_
