#include <stdio.h>

#include "tstore/tstore.h"

int main(void) {
  const uint32_t version = tstore_abi_version();
  if (version != TSTORE_ABI_VERSION) {
    fprintf(stderr, "tstore_abi_version() = 0x%08x, header says 0x%08x\n", (unsigned)version,
            (unsigned)TSTORE_ABI_VERSION);
    return 1;
  }
  return 0;
}
