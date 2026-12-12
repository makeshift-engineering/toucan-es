/*
 * tstore C ABI.
 *
 * The only interface between the tstore storage engine (C++) and the broker
 * (Go, through cgo). The full contract, including semantics, memory ownership
 * and concurrency rules, is docs/contracts/storage-abi.md.
 *
 * This header must stay plain C11: fixed-width integer types, size_t, plain
 * structs and enums only. No C++ types, no STL, no exceptions.
 *
 * Conventions:
 *   - Every function except tstore_abi_version() returns a tstore_status and
 *     takes a trailing tstore_error* that may be NULL. The caller need not
 *     initialise it; it is filled in only on failure.
 *   - Every struct passed by pointer to a single value starts with
 *     uint32_t struct_size, set by the caller to sizeof the struct it was
 *     compiled against. The library reads and writes at most that many bytes,
 *     and treats fields beyond it as zero.
 *   - Array element structs (tstore_tp, tstore_tp_offset, tstore_batch_header,
 *     tstore_aborted_txn) have no struct_size; their layout only changes with a
 *     major version.
 *   - Offsets and timestamps are int64_t. Timestamps are milliseconds since the
 *     Unix epoch. -1 means "none" wherever a value can be absent.
 *   - All memory is allocated by the caller. The library never returns heap
 *     memory, and never retains a caller pointer after a call returns.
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

/* Limit on topic name length, in bytes. */
#define TSTORE_MAX_TOPIC_LEN 249
/* Size of the fixed topic buffer in array element structs. */
#define TSTORE_TOPIC_BUF_SIZE 256
/* Size of tstore_error.message, including the terminating NUL. */
#define TSTORE_ERROR_MESSAGE_SIZE 256
/* Number of buckets in latency histograms (see tstore_engine_stats). */
#define TSTORE_LATENCY_BUCKETS 16

#ifdef __cplusplus
extern "C" {
#endif

/* Status codes */

typedef int32_t tstore_status;

/* Values are stable: never renumber or reuse one. */
enum {
  TSTORE_OK = 0,
  TSTORE_ERR_OFFSET_OUT_OF_RANGE = 1, /* offset outside [log_start, LEO] */
  TSTORE_ERR_CORRUPT = 2,             /* bad CRC, length or magic */
  TSTORE_ERR_INVALID_RECORD = 3,      /* malformed batch, or a control batch from a client */
  TSTORE_ERR_TOO_LARGE = 4,           /* batch larger than max_message_bytes */
  TSTORE_ERR_UNSUPPORTED_CODEC = 5,   /* compression codec outside 0..4 */
  TSTORE_ERR_NOT_FOUND = 6,           /* partition or lease does not exist */
  TSTORE_ERR_IO = 7,                  /* disk error; see tstore_error.os_error */
  TSTORE_ERR_NON_CONTIGUOUS = 8,      /* follower append starts below LEO or overlaps */
  TSTORE_ERR_BUFFER_TOO_SMALL = 9,    /* output buffer too small; required size reported */
  TSTORE_ERR_CLOSED = 10,             /* handle closed, or closed during the call */
  TSTORE_ERR_INVALID_ARGUMENT = 11,   /* caller error: bad handle, NULL, out-of-range value */
  TSTORE_ERR_INTERNAL = 12,           /* bug in tstore */
  TSTORE_ERR_NOT_IMPLEMENTED = 13     /* function exists but is not implemented yet */
};

/* Error details, filled in when a call fails and the caller passed one. */
typedef struct tstore_error {
  tstore_status code;                      /* same value the call returned */
  int32_t os_error;                        /* errno / GetLastError(), or 0 */
  char message[TSTORE_ERROR_MESSAGE_SIZE]; /* NUL-terminated, may be truncated */
} tstore_error;

/* Handles                                                                   */

/*
 * Opaque handles: a slot index plus a generation, never a pointer. A handle
 * used after it was closed returns TSTORE_ERR_CLOSED. The value 0 is never a
 * valid handle.
 */
typedef struct tstore_engine {
  uint64_t id;
} tstore_engine;

typedef struct tstore_partition {
  uint64_t id;
} tstore_partition;

enum { /* tstore_config.clock_mode */
       TSTORE_CLOCK_SYSTEM = 0,
       TSTORE_CLOCK_MANUAL = 1 /* time only moves through tstore_set_time_ms() */
};

enum { /* tstore_config.log_level */
       TSTORE_LOG_TRACE = 0,
       TSTORE_LOG_DEBUG = 1,
       TSTORE_LOG_INFO = 2,
       TSTORE_LOG_WARN = 3,
       TSTORE_LOG_ERROR = 4,
       TSTORE_LOG_OFF = 5
};

enum { /* tstore_partition_config.timestamp_type */
       TSTORE_TIMESTAMP_CREATE_TIME = 0,
       TSTORE_TIMESTAMP_LOG_APPEND_TIME = 1
};

enum { /* tstore_partition_config.cleanup_policy, bit flags */
       TSTORE_CLEANUP_DELETE = 1u << 0,
       TSTORE_CLEANUP_COMPACT = 1u << 1
};

enum {                                /* tstore_append_opts.mode */
       TSTORE_APPEND_LEADER = 0,      /* assign offsets, stamp epoch; client batches only */
       TSTORE_APPEND_COORDINATOR = 1, /* as LEADER, and control batches are allowed */
       TSTORE_APPEND_FOLLOWER = 2     /* keep the leader's offsets; must not start below LEO */
};

enum {                                 /* tstore_truncate_to() flags */
       TSTORE_TRUNCATE_FORCE = 1u << 0 /* allow truncating below the checkpointed HWM */
};

enum { /* tstore_batch_header.control_type */
       TSTORE_CONTROL_NONE = -1,
       TSTORE_CONTROL_ABORT = 0,
       TSTORE_CONTROL_COMMIT = 1
};

/* Configuration */

/* A byte string that is not NUL-terminated. */
typedef struct tstore_str {
  const char* data;
  size_t len;
} tstore_str;

/*
 * Engine configuration for tstore_open(). log_dirs points to log_dir_count
 * strings. Because this struct contains pointers, cgo callers must place the
 * array and the strings in C memory or pin them (runtime.Pinner).
 */
typedef struct tstore_config {
  uint32_t struct_size;
  uint32_t log_dir_count;
  const tstore_str* log_dirs;
  int32_t clock_mode;                  /* TSTORE_CLOCK_* */
  int32_t log_level;                   /* TSTORE_LOG_* */
  int32_t cleaner_threads;             /* 0 disables the compaction cleaner */
  int32_t reserved0;                   /* must be 0 */
  int64_t flush_scheduler_interval_ms; /* how often time-based flushes are checked */
  int64_t retention_check_interval_ms; /* how often retention runs */
  int64_t cleaner_dedupe_buffer_bytes; /* memory for the compaction key map */
  int64_t file_delete_delay_ms;        /* delay before deleting removed segments */
  int64_t lease_timeout_ms;            /* log zero-copy leases held longer than this */
} tstore_config;

/*
 * Effective topic configuration, resolved by the broker and pushed to the
 * engine. Each field's comment names the topic config it comes from.
 */
typedef struct tstore_partition_config {
  uint32_t struct_size;
  int32_t timestamp_type;                     /* message.timestamp.type: TSTORE_TIMESTAMP_* */
  int32_t index_interval_bytes;               /* index.interval.bytes */
  int32_t index_max_bytes;                    /* segment.index.bytes */
  int32_t max_message_bytes;                  /* max.message.bytes */
  uint32_t cleanup_policy;                    /* cleanup.policy: TSTORE_CLEANUP_* flags */
  int32_t min_cleanable_dirty_ratio_permille; /* min.cleanable.dirty.ratio x 1000 */
  int32_t reserved0;                          /* must be 0 */
  int64_t segment_bytes;                      /* segment.bytes */
  int64_t segment_ms;                         /* segment.ms */
  int64_t retention_ms;                       /* retention.ms, -1 = unlimited */
  int64_t retention_bytes;                    /* retention.bytes, -1 = unlimited */
  int64_t delete_retention_ms;                /* delete.retention.ms */
  int64_t min_compaction_lag_ms;              /* min.compaction.lag.ms */
  int64_t flush_messages;                     /* flush.messages, -1 = never */
  int64_t flush_ms;                           /* flush.ms, -1 = never */
} tstore_partition_config;

/* topic holds topic_len bytes; the rest of the buffer is zero. */
typedef struct tstore_tp {
  char topic[TSTORE_TOPIC_BUF_SIZE];
  uint32_t topic_len;
  int32_t partition;
} tstore_tp;

typedef struct tstore_tp_offset {
  tstore_tp tp;
  int64_t offset;
} tstore_tp_offset;

/* Results and records */

typedef struct tstore_recovery_info {
  uint32_t struct_size;
  int32_t recovered; /* 1 if recovery ran, 0 if the log was clean */
  int64_t segments_scanned;
  int64_t bytes_truncated;
  int64_t duration_ms;
} tstore_recovery_info;

typedef struct tstore_partition_info {
  uint32_t struct_size;
  int32_t latest_epoch; /* -1 if no epoch is known */
  int64_t log_start_offset;
  int64_t log_end_offset; /* LEO: the next offset to be written */
  int64_t recovery_point; /* everything below is flushed */
  int64_t size_bytes;
  int64_t segment_count;
  int64_t active_base_offset;
} tstore_partition_info;

typedef struct tstore_append_opts {
  uint32_t struct_size;
  int32_t mode;           /* TSTORE_APPEND_* */
  int32_t leader_epoch;   /* stamped into partitionLeaderEpoch in LEADER/COORDINATOR mode */
  int32_t skip_crc_check; /* 0 = verify every batch CRC (always, outside benchmarks) */
  int64_t now_ms;         /* LogAppendTime value; ignored in FOLLOWER mode */
} tstore_append_opts;

typedef struct tstore_append_result {
  uint32_t struct_size;
  int32_t batch_count;
  int32_t rolled; /* 1 if a new segment was started */
  int32_t reserved0;
  int64_t first_offset;
  int64_t last_offset;
  int64_t max_timestamp;
  int64_t offset_of_max_timestamp;
  int64_t log_append_time_ms; /* -1 unless LogAppendTime was applied */
  int64_t bytes;
  int64_t log_start_offset;
} tstore_append_result;

typedef struct tstore_read_result {
  uint32_t struct_size;
  uint32_t reserved0;
  size_t bytes_written;
  size_t required_bytes;           /* set with TSTORE_ERR_BUFFER_TOO_SMALL */
  int64_t first_batch_base_offset; /* -1 if nothing was returned */
  int64_t next_fetch_offset;       /* last returned offset + 1, or start_offset */
  int64_t log_start_offset;
  int64_t log_end_offset;
} tstore_read_result;

/*
 * A leased byte range of a segment file for zero-copy sends. handle is a POSIX
 * file descriptor, or a Windows HANDLE cast to int64_t. It is owned by tstore
 * and stays valid until tstore_release_region(); the caller must not close it.
 */
typedef struct tstore_region {
  uint32_t struct_size;
  uint32_t reserved0;
  int64_t handle;
  int64_t file_position;
  int64_t length;
  uint64_t lease_id;
} tstore_region;

/* Summary of one record batch header, without decoding its records. */
typedef struct tstore_batch_header {
  int64_t base_offset;
  int64_t last_offset;
  int64_t base_timestamp;
  int64_t max_timestamp;
  int64_t producer_id;
  int64_t file_position;
  int32_t size_bytes;
  int32_t partition_leader_epoch;
  int32_t base_sequence;
  int32_t record_count;
  int32_t coordinator_epoch; /* control batches only, else -1 */
  int16_t attributes;
  int16_t producer_epoch;
  int16_t control_type; /* TSTORE_CONTROL_* */
  int16_t reserved0;
} tstore_batch_header;

/* An aborted transaction's offset range, as stored in .txnindex. */
typedef struct tstore_aborted_txn {
  int64_t producer_id;
  int64_t first_offset;
  int64_t last_offset;
  int64_t last_stable_offset;
} tstore_aborted_txn;

/*
 * Counters are cumulative since tstore_open(). Latency histogram bucket i
 * counts operations that took at most the i-th bound in
 * storage-abi.md; the last bucket is unbounded.
 */
typedef struct tstore_engine_stats {
  uint32_t struct_size;
  uint32_t reserved0;
  int64_t partitions_open;
  int64_t appends_total;
  int64_t append_bytes_total;
  int64_t reads_total;
  int64_t read_bytes_total;
  int64_t segment_rolls_total;
  int64_t index_entries_total;
  int64_t flushes_total;
  int64_t flush_latency_buckets[TSTORE_LATENCY_BUCKETS];
  int64_t recoveries_total;
  int64_t recovery_bytes_truncated_total;
  int64_t retention_segments_deleted_total;
  int64_t cleaner_runs_total;
  int64_t cleaner_bytes_reclaimed_total;
  int64_t live_leases;
} tstore_engine_stats;

typedef struct tstore_partition_stats {
  uint32_t struct_size;
  uint32_t reserved0;
  int64_t appends_total;
  int64_t append_bytes_total;
  int64_t reads_total;
  int64_t read_bytes_total;
  int64_t segment_rolls_total;
  int64_t live_leases;
} tstore_partition_stats;

/* Returns (major << 16) | minor of the ABI the library was built with. */
TSTORE_API uint32_t tstore_abi_version(void) TSTORE_NOEXCEPT;

/*
 * Validates the log dirs, takes a lock file in each, discovers partitions and
 * starts background threads. Does not recover partitions; that happens in
 * tstore_partition_open().
 */
TSTORE_API tstore_status tstore_open(const tstore_config* config, tstore_engine* engine_out,
                                     tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Lists partitions found on disk. If cap is too small, returns
 * TSTORE_ERR_BUFFER_TOO_SMALL with the required count in *count_out.
 */
TSTORE_API tstore_status tstore_list_partitions(tstore_engine engine, tstore_tp* buf, size_t cap,
                                                size_t* count_out,
                                                tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Stops background threads, flushes, writes checkpoints and the clean-shutdown
 * marker, and invalidates every handle from this engine.
 */
TSTORE_API tstore_status tstore_close(tstore_engine engine, tstore_error* err) TSTORE_NOEXCEPT;

/* Test hook: sets the engine clock. Only valid with TSTORE_CLOCK_MANUAL. */
TSTORE_API tstore_status tstore_set_time_ms(tstore_engine engine, int64_t now_ms,
                                            tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Opens a partition, creating its directory if absent. Runs crash recovery if
 * the log dir was not shut down cleanly, or if the partition holds an ABORT
 * marker without its .txnindex entry (see tstore_txnindex_append).
 * recovery_out may be NULL.
 */
TSTORE_API tstore_status tstore_partition_open(tstore_engine engine, const char* topic,
                                               size_t topic_len, int32_t partition,
                                               const tstore_partition_config* config,
                                               tstore_partition* partition_out,
                                               tstore_recovery_info* recovery_out,
                                               tstore_error* err) TSTORE_NOEXCEPT;

/* Applies a new effective config; takes effect at the next roll or retention pass. */
TSTORE_API tstore_status tstore_partition_update_config(tstore_partition partition,
                                                        const tstore_partition_config* config,
                                                        tstore_error* err) TSTORE_NOEXCEPT;

/* Flushes and releases the handle. */
TSTORE_API tstore_status tstore_partition_close(tstore_partition partition,
                                                tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Deletes a partition: its directory is renamed for deletion and removed
 * asynchronously once all zero-copy leases on it are released. The partition
 * must be closed first.
 */
TSTORE_API tstore_status tstore_partition_delete(tstore_engine engine, const char* topic,
                                                 size_t topic_len, int32_t partition,
                                                 tstore_error* err) TSTORE_NOEXCEPT;

TSTORE_API tstore_status tstore_partition_get_info(tstore_partition partition,
                                                   tstore_partition_info* info_out,
                                                   tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Appends one or more concatenated record batches. Validation is
 * all-or-nothing before any byte is written. In LEADER and COORDINATOR mode
 * the batches in buf are stamped in place (baseOffset, partitionLeaderEpoch,
 * and with LogAppendTime the attributes, maxTimestamp and CRC).
 */
TSTORE_API tstore_status tstore_append(tstore_partition partition, uint8_t* buf, size_t len,
                                       const tstore_append_opts* opts,
                                       tstore_append_result* result_out,
                                       tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Copies whole batches into dst, starting with the batch that contains
 * start_offset and including only batches whose last offset is below
 * max_offset_excl. If the first batch exceeds max_bytes and min_one_batch is
 * non-zero, it is returned anyway.
 */
TSTORE_API tstore_status tstore_read(tstore_partition partition, int64_t start_offset,
                                     int64_t max_offset_excl, int32_t max_bytes,
                                     int32_t min_one_batch, uint8_t* dst, size_t cap,
                                     tstore_read_result* result_out,
                                     tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Zero-copy variant of tstore_read(): leases the byte range instead of copying
 * it. The segment file is not deleted while the lease is held.
 */
TSTORE_API tstore_status tstore_read_region(tstore_partition partition, int64_t start_offset,
                                            int64_t max_offset_excl, int32_t max_bytes,
                                            int32_t min_one_batch, tstore_region* region_out,
                                            tstore_read_result* result_out,
                                            tstore_error* err) TSTORE_NOEXCEPT;

/* Releases a lease. Idempotent. */
TSTORE_API tstore_status tstore_release_region(tstore_engine engine, uint64_t lease_id,
                                               tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Header-only iteration from the batch containing from_offset. Fills up to cap
 * headers; *next_offset_out is where to continue. A count of 0 means the end
 * of the log.
 */
TSTORE_API tstore_status tstore_scan_headers(tstore_partition partition, int64_t from_offset,
                                             tstore_batch_header* buf, size_t cap,
                                             size_t* count_out, int64_t* next_offset_out,
                                             tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Offset and timestamp of the first record whose timestamp >= timestamp
 * (what a ListOffsets request by timestamp returns). Both are -1 if there is none.
 */
TSTORE_API tstore_status tstore_offset_for_timestamp(tstore_partition partition, int64_t timestamp,
                                                     int64_t* offset_out, int64_t* timestamp_out,
                                                     tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Removes everything at or above offset. Refuses to go below the checkpointed
 * high watermark unless flags contains TSTORE_TRUNCATE_FORCE.
 */
TSTORE_API tstore_status tstore_truncate_to(tstore_partition partition, int64_t offset,
                                            uint32_t flags, tstore_error* err) TSTORE_NOEXCEPT;

/* Deletes all data and sets log_start = LEO = offset. */
TSTORE_API tstore_status tstore_truncate_fully_and_start_at(tstore_partition partition,
                                                            int64_t offset,
                                                            tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Pushes the current high watermark and last stable offset. Retention only
 * deletes segments wholly below hwm; compaction only works below min(hwm, lso).
 */
TSTORE_API tstore_status tstore_set_stable_bounds(tstore_partition partition, int64_t hwm,
                                                  int64_t lso, tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Answers OffsetForLeaderEpoch: the largest known epoch <= epoch and the start
 * offset of the epoch after it, or LEO if it is the latest. Both are -1 if no
 * such epoch is known.
 */
TSTORE_API tstore_status tstore_epoch_end_offset(tstore_partition partition, int32_t epoch,
                                                 int32_t* end_epoch_out, int64_t* end_offset_out,
                                                 tstore_error* err) TSTORE_NOEXCEPT;

/* Records that epoch starts at start_offset (becoming leader of an idle log). */
TSTORE_API tstore_status tstore_epoch_assign(tstore_partition partition, int32_t epoch,
                                             int64_t start_offset,
                                             tstore_error* err) TSTORE_NOEXCEPT;

/* Atomically rewrites replication-offset-checkpoint in every log dir. */
TSTORE_API tstore_status tstore_checkpoint_hwm(tstore_engine engine,
                                               const tstore_tp_offset* entries, size_t count,
                                               tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Reads replication-offset-checkpoint from every log dir. Same
 * TSTORE_ERR_BUFFER_TOO_SMALL convention as tstore_list_partitions().
 */
TSTORE_API tstore_status tstore_read_hwm_checkpoint(tstore_engine engine, tstore_tp_offset* buf,
                                                    size_t cap, size_t* count_out,
                                                    tstore_error* err) TSTORE_NOEXCEPT;

/*
 * fsyncs everything below up_to_offset and advances the recovery point, never
 * past an ABORT marker whose .txnindex entry is missing.
 */
TSTORE_API tstore_status tstore_flush(tstore_partition partition, int64_t up_to_offset,
                                      tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Records an aborted transaction in the .txnindex of the segment holding
 * last_offset. Called after appending the ABORT marker, before releasing the
 * partition's append lock. No flush, by the broker or the engine, moves the
 * recovery point past a marker until its entry is written. If this call fails,
 * the broker takes the partition offline and closes it; the next open recovers
 * the partition and rebuilds the entry.
 */
TSTORE_API tstore_status tstore_txnindex_append(tstore_partition partition,
                                                const tstore_aborted_txn* txn,
                                                tstore_error* err) TSTORE_NOEXCEPT;

/*
 * Aborted transactions overlapping [start_offset, end_offset). Same
 * TSTORE_ERR_BUFFER_TOO_SMALL convention as tstore_list_partitions().
 */
TSTORE_API tstore_status tstore_aborted_txns(tstore_partition partition, int64_t start_offset,
                                             int64_t end_offset, tstore_aborted_txn* buf,
                                             size_t cap, size_t* count_out,
                                             tstore_error* err) TSTORE_NOEXCEPT;

/* Test hooks: run one retention or compaction pass now, synchronously. */
TSTORE_API tstore_status tstore_run_retention_once(tstore_engine engine,
                                                   tstore_error* err) TSTORE_NOEXCEPT;
TSTORE_API tstore_status tstore_run_cleaner_once(tstore_engine engine,
                                                 tstore_error* err) TSTORE_NOEXCEPT;

TSTORE_API tstore_status tstore_get_stats(tstore_engine engine, tstore_engine_stats* stats_out,
                                          tstore_error* err) TSTORE_NOEXCEPT;
TSTORE_API tstore_status tstore_partition_get_stats(tstore_partition partition,
                                                    tstore_partition_stats* stats_out,
                                                    tstore_error* err) TSTORE_NOEXCEPT;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* TSTORE_TSTORE_H_ */
