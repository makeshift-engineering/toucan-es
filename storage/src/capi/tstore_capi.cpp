#include "tstore/tstore.h"

extern "C" {

TSTORE_API uint32_t tstore_abi_version(void) TSTORE_NOEXCEPT {
  return TSTORE_ABI_VERSION;
}

}  // extern "C"
