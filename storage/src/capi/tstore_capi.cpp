// The exported C ABI. Every function is declared in include/tstore/tstore.h
// and specified in docs/contracts/storage-abi.md.
//
// Only tstore_abi_version() is implemented. Every other function returns
// TSTORE_ERR_NOT_IMPLEMENTED, so the Go binding can exercise the whole call
// and error path before the engine exists. Parameters are unnamed until a
// function is implemented.

#include "capi/error.h"
#include "tstore/tstore.h"

using tstore::capi::not_implemented;

extern "C" {

TSTORE_API uint32_t tstore_abi_version(void) TSTORE_NOEXCEPT {
  return TSTORE_ABI_VERSION;
}

// Lifecycle

TSTORE_API tstore_status tstore_open(const tstore_config*, tstore_engine*,
                                     tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_list_partitions(tstore_engine, tstore_tp*, size_t, size_t*,
                                                tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_close(tstore_engine, tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_set_time_ms(tstore_engine, int64_t,
                                            tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

// Partition management

TSTORE_API tstore_status tstore_partition_open(tstore_engine, const char*, size_t, int32_t,
                                               const tstore_partition_config*, tstore_partition*,
                                               tstore_recovery_info*,
                                               tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_partition_update_config(tstore_partition,
                                                        const tstore_partition_config*,
                                                        tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_partition_close(tstore_partition,
                                                tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_partition_delete(tstore_engine, const char*, size_t, int32_t,
                                                 tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_partition_get_info(tstore_partition, tstore_partition_info*,
                                                   tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

// Append and read

TSTORE_API tstore_status tstore_append(tstore_partition, uint8_t*, size_t,
                                       const tstore_append_opts*, tstore_append_result*,
                                       tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_read(tstore_partition, int64_t, int64_t, int32_t, int32_t, uint8_t*,
                                     size_t, tstore_read_result*,
                                     tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_read_region(tstore_partition, int64_t, int64_t, int32_t, int32_t,
                                            tstore_region*, tstore_read_result*,
                                            tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_release_region(tstore_engine, uint64_t,
                                               tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_scan_headers(tstore_partition, int64_t, tstore_batch_header*,
                                             size_t, size_t*, int64_t*,
                                             tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

// Offsets and truncation

TSTORE_API tstore_status tstore_offset_for_timestamp(tstore_partition, int64_t, int64_t*, int64_t*,
                                                     tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_truncate_to(tstore_partition, int64_t, uint32_t,
                                            tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_truncate_fully_and_start_at(tstore_partition, int64_t,
                                                            tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_set_stable_bounds(tstore_partition, int64_t, int64_t,
                                                  tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

// Leader epochs and checkpoints

TSTORE_API tstore_status tstore_epoch_end_offset(tstore_partition, int32_t, int32_t*, int64_t*,
                                                 tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_epoch_assign(tstore_partition, int32_t, int64_t,
                                             tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_checkpoint_hwm(tstore_engine, const tstore_tp_offset*, size_t,
                                               tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_read_hwm_checkpoint(tstore_engine, tstore_tp_offset*, size_t,
                                                    size_t*, tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_flush(tstore_partition, int64_t,
                                      tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

// Transactions

TSTORE_API tstore_status tstore_txnindex_append(tstore_partition, const tstore_aborted_txn*,
                                                tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_aborted_txns(tstore_partition, int64_t, int64_t,
                                             tstore_aborted_txn*, size_t, size_t*,
                                             tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

// Maintenance and stats

TSTORE_API tstore_status tstore_run_retention_once(tstore_engine,
                                                   tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_run_cleaner_once(tstore_engine, tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_get_stats(tstore_engine, tstore_engine_stats*,
                                          tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

TSTORE_API tstore_status tstore_partition_get_stats(tstore_partition, tstore_partition_stats*,
                                                    tstore_error* err) TSTORE_NOEXCEPT {
  return not_implemented(err, __func__);
}

}  // extern "C"
