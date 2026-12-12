# Storage ABI

**Version:** 0.9 (draft) · **Header:** [`storage/include/tstore/tstore.h`](../../storage/include/tstore/tstore.h)

This document specifies the C interface between the tstore storage engine
(C++, `libtstore.a`) and the broker (Go, through cgo). The header is the
machine-readable half of the contract; this document is the other half. Where
they disagree, it is a bug in one of them.

Related contracts: [record-batch.md](record-batch.md) (the bytes that cross
this interface) and [on-disk.md](on-disk.md) (the files the engine writes).

## Contents

- [Design principles](#design-principles)
- [Versioning](#versioning)
- [Conventions](#conventions)
- [Memory ownership](#memory-ownership)
- [Concurrency](#concurrency)
- [Functions](#functions)
- [Data structures](#data-structures)
- [Status codes](#status-codes)
- [Changing this contract](#changing-this-contract)

## Design principles

1. **Plain C.** `tstore.h` compiles as C11 and contains only fixed-width
   integer types, `size_t`, plain structs and enum constants. No C++ types and
   no exceptions cross the boundary.
2. **Opaque handles.** Engines and partitions are identified by 64-bit IDs (a
   slot index plus a generation), wrapped in single-field structs
   (`tstore_engine`, `tstore_partition`) so the two cannot be mixed up. A handle
   used after it was closed returns `TSTORE_ERR_CLOSED` instead of causing
   undefined behaviour. `0` is never a valid handle.
3. **Forward-compatible structs.** Every struct passed by pointer as a single
   value starts with `uint32_t struct_size`. See [Conventions](#conventions).
4. **Batches, not records.** Only whole record batch byte ranges and
   fixed-size header summaries cross the boundary. The broker never decodes
   records on the produce path, and there is never more than one call per
   partition per request.
5. **Caller-owned memory.** Every buffer and result struct is allocated by the
   caller. The engine never returns heap memory the caller must free. The one
   exception is the zero-copy region lease, which is released explicitly.
6. **No callbacks.** The engine never calls into Go. There is no thread-local
   error state, because goroutines move between OS threads between cgo calls;
   errors are returned through a caller-supplied `tstore_error`.
7. **Versioned.** `tstore_abi_version()` reports the interface version and the
   broker checks it at start-up.

## Versioning

`tstore_abi_version()` returns `(major << 16) | minor`. The header defines the
same value as `TSTORE_ABI_VERSION`.

- An **additive** change (a new function, a new field at the end of a
  `struct_size` struct, a new status code or enum value) bumps the minor
  version.
- A **breaking** change (removing or changing a function, reordering fields,
  changing an array element struct, changing the meaning of a value) bumps the
  major version.

At start-up the broker compares the library's version with the version it was
compiled against. It refuses to start if the majors differ or the library's
minor is lower.

The interface version is independent of the library's release version
(`PROJECT_VERSION` in `storage/CMakeLists.txt`).

## Conventions

**Return values.** Every function except `tstore_abi_version()` returns a
`tstore_status` (`int32_t`), `TSTORE_OK` on success.

**Errors.** Every such function takes a trailing `tstore_error* err`, which may
be `NULL` and need not be initialised. On failure, if `err` is not `NULL`, the
engine fills it in:

| Field      | Meaning                                                         |
| ---------- | --------------------------------------------------------------- |
| `code`     | The same status the call returned                               |
| `os_error` | `errno` on POSIX or `GetLastError()` on Windows for I/O errors; otherwise 0 |
| `message`  | Human-readable detail, NUL-terminated, truncated to 255 bytes   |

On success `err` is left untouched.

**`struct_size`.** Single-value structs (configs, options, results, stats)
start with `uint32_t struct_size`, which the caller sets to `sizeof` the struct
it was compiled against. The engine:

- reads at most `struct_size` bytes of an input struct, and treats any field
  beyond it as zero;
- writes at most `struct_size` bytes of an output struct;
- rejects a `NULL` struct pointer, unless the function documents it as
  optional, and a `struct_size` smaller than the struct's first published size,
  with `TSTORE_ERR_INVALID_ARGUMENT`.

New fields are therefore only ever added at the end, and must be designed so
that zero means "behave as before". `reserved*` fields must be zero.

**Array element structs** (`tstore_tp`, `tstore_tp_offset`,
`tstore_batch_header`, `tstore_aborted_txn`) have no `struct_size`. Their layout
only changes with a major version.

**Output arrays.** Functions that fill an array take `buf`, `cap` (in elements)
and `count_out`. If `buf` is too small, the call returns
`TSTORE_ERR_BUFFER_TOO_SMALL` and sets `*count_out` to the required count,
without writing to `buf`. Call again with a larger buffer.

**Offsets and timestamps** are `int64_t`. Timestamps are milliseconds since the
Unix epoch. `-1` means "none" wherever a value can be absent.

**Topic names** are byte strings of 1 to 249 bytes (`TSTORE_MAX_TOPIC_LEN`), not
NUL-terminated. Function arguments pass them as `(const char* topic, size_t
topic_len)`. Array element structs hold them inline in a 256-byte buffer
(`topic` plus `topic_len`, rest zero) so that the arrays contain no pointers.

## Memory ownership

| Object                         | Owner  | Rule |
| ------------------------------ | ------ | ---- |
| Append input `buf`             | Caller | Only accessed during the call. In `LEADER` and `COORDINATOR` mode the engine writes into it (see below). The engine never keeps the pointer; the caller may reuse the buffer as soon as the call returns. |
| Read `dst`                     | Caller | The engine writes at most `cap` bytes. |
| Topic name arguments           | Caller | Only accessed during the call; copied if the engine keeps them. No `C.CString` allocation is needed. |
| Result, info, stats structs    | Caller | Caller-allocated, contain no pointers, so they satisfy the cgo pointer rules. |
| `tstore_config`                | Caller | Contains pointers (`log_dirs` and the strings it points to). cgo callers must place these in C memory or pin them with `runtime.Pinner`. Only accessed during `tstore_open()`. |
| Engine and partition handles   | Engine | Valid until the matching close. Go wraps them in a type with an explicit `Close()`; finalizers are not relied on. |
| Region `handle` (fd or HANDLE) | Engine | Valid until `tstore_release_region()`. The caller must not close it and uses it only for `sendfile(2)` or `TransmitFile`. |

In `LEADER` and `COORDINATOR` mode, `tstore_append()` stamps the batches in
the caller's buffer in place. The bytes it may change, per batch, are:

| Bytes  | Field                  | When                       |
| ------ | ---------------------- | -------------------------- |
| 0–7    | `baseOffset`           | Always                     |
| 12–15  | `partitionLeaderEpoch` | Always                     |
| 17–20  | `crc`                  | With LogAppendTime         |
| 21–22  | `attributes`           | With LogAppendTime         |
| 35–42  | `maxTimestamp`         | With LogAppendTime         |

`FOLLOWER` mode never modifies the buffer.

## Concurrency

| Calls | Rule |
| ----- | ---- |
| `tstore_open`, `tstore_close` | Single caller. No other call on that engine may be in flight. |
| `tstore_partition_open`, `tstore_partition_close`, `tstore_partition_update_config` | Serialised per partition by the caller. |
| `tstore_append`, `tstore_truncate_to`, `tstore_truncate_fully_and_start_at`, `tstore_epoch_assign`, `tstore_txnindex_append`, `tstore_flush` | **Single writer per partition.** The broker holds the partition's append lock. Different partitions may be written concurrently. |
| `tstore_read`, `tstore_read_region`, `tstore_scan_headers`, `tstore_offset_for_timestamp`, `tstore_partition_get_info`, `tstore_epoch_end_offset`, `tstore_aborted_txns` | Any number of concurrent callers, also concurrent with the writer. Each call sees a consistent prefix of the log: everything appended before the call began. |
| `tstore_set_stable_bounds`, `tstore_get_stats`, `tstore_partition_get_stats`, `tstore_release_region` | Any thread, any time. |
| Engine background threads | Internal. They may swap a partition's segment list (copy-on-write), never hold a partition lock across disk I/O, and never call into Go. Their flushes follow the recovery-point rule in `tstore_txnindex_append`. |

**Blocking budget.** Every blocking cgo call occupies an OS thread. The broker
limits concurrent blocking calls (`tstore_append`, `tstore_flush`,
`tstore_partition_open`) per log dir with a semaphore, by default
`2 × GOMAXPROCS`, so the thread count stays bounded during disk stalls.

## Functions

All functions are `TSTORE_API` and `noexcept` when compiled as C++. "E" is a
`tstore_engine`, "P" a `tstore_partition`. The trailing `tstore_error* err` is
omitted from the signatures below.

### Lifecycle

#### `tstore_abi_version() → uint32_t`

Pure. Cannot fail.

#### `tstore_open(const tstore_config*, tstore_engine* engine_out)`

Validates every log dir, takes a lock file (`.lock`) in each, discovers the
partition directories, and starts the background threads. It does **not**
recover partitions; that happens per partition in `tstore_partition_open()`, so
the broker controls the parallelism. Fails with `TSTORE_ERR_IO` if a dir is
unusable or already locked by another process.

#### `tstore_list_partitions(E, tstore_tp* buf, size_t cap, size_t* count_out)`

Partitions discovered on disk at open time, across all log dirs. Uses the
output-array convention.

#### `tstore_close(E)`

Stops the background threads, flushes every partition (subject to the
recovery-point rule in `tstore_txnindex_append`), writes all checkpoint files and
the clean-shutdown marker in each log dir, releases the locks, and
invalidates every handle that came from this engine. Open partitions are closed
implicitly.

#### `tstore_set_time_ms(E, int64_t now_ms)`

Test hook. Sets the engine clock, which drives segment rolling by age,
retention and time-based flushes. Only valid when the engine was opened with
`TSTORE_CLOCK_MANUAL`; otherwise `TSTORE_ERR_INVALID_ARGUMENT`. Time must not go
backwards.

### Partition management

#### `tstore_partition_open(E, topic, topic_len, int32_t partition, const tstore_partition_config*, tstore_partition* partition_out, tstore_recovery_info* recovery_out)`

Creates the partition directory if it does not exist. If the log dir was not
shut down cleanly, or the partition holds an ABORT marker without its
`.txnindex` entry (see `tstore_txnindex_append`), runs crash recovery on the
partition (see
[on-disk.md](on-disk.md#recovery)) and reports what it did in `recovery_out`,
which may be `NULL`. Opening a partition that is already open returns
`TSTORE_ERR_INVALID_ARGUMENT`.

#### `tstore_partition_update_config(P, const tstore_partition_config*)`

Replaces the partition's effective config. Segment settings take effect at the
next roll, retention settings at the next retention pass.

#### `tstore_partition_close(P)`

Flushes the partition and releases the handle.

#### `tstore_partition_delete(E, topic, topic_len, int32_t partition)`

The partition must be closed. Renames its directory for deletion and removes
it asynchronously once every zero-copy lease on it has been released.
`TSTORE_ERR_NOT_FOUND` if the partition does not exist.

#### `tstore_partition_get_info(P, tstore_partition_info* info_out)`

Current `log_start_offset`, `log_end_offset` (LEO), `recovery_point`,
`size_bytes`, `segment_count`, `active_base_offset` and `latest_epoch`.

### Append

#### `tstore_append(P, uint8_t* buf, size_t len, const tstore_append_opts*, tstore_append_result* result_out)`

`buf` holds one or more concatenated record batches. Every batch is
validated before any byte is written; if one fails, nothing is appended
(all-or-nothing). The validation rules are in
[record-batch.md](record-batch.md#validation-on-append).

| Mode          | Offsets                                     | Control batches | Epoch |
| ------------- | ------------------------------------------- | --------------- | ----- |
| `LEADER`      | Assigned from LEO and stamped into `buf`     | Rejected with `TSTORE_ERR_INVALID_RECORD` | `opts.leader_epoch` stamped |
| `COORDINATOR` | As `LEADER`                                  | Accepted        | As `LEADER` |
| `FOLLOWER`    | Kept as sent by the leader. The first `baseOffset` must be at least LEO and each batch must start after the previous one ends, else `TSTORE_ERR_NON_CONTIGUOUS`. Gaps are allowed, because compaction removes whole batches | Accepted | Kept |

With `message.timestamp.type = LogAppendTime`, `LEADER` and `COORDINATOR` mode
also set the timestamp-type attribute bit, set `maxTimestamp` to
`opts.now_ms`, and recompute the CRC.

The append updates the offset and time indexes and the leader-epoch cache, and
may roll to a new segment first. `result_out` reports the assigned offset range,
the maximum timestamp and its offset, the LogAppendTime used (or -1), the batch
count and byte count, the log start offset, and whether a segment rolled.

`opts.skip_crc_check` is non-zero only in benchmarks.

### Read

#### `tstore_read(P, int64_t start_offset, int64_t max_offset_excl, int32_t max_bytes, int32_t min_one_batch, uint8_t* dst, size_t cap, tstore_read_result* result_out)`

Copy mode. Copies whole batches into `dst`:

- starting with the batch that **contains** `start_offset` (so the first batch
  may begin before it);
- including only batches whose last offset is below `max_offset_excl`. The
  broker passes the high watermark, or the last stable offset for
  `read_committed`; both always fall on batch boundaries;
- stopping before `max_bytes` would be exceeded. If the very first batch is
  larger than `max_bytes` and `min_one_batch` is non-zero, it is returned anyway,
  so a consumer with a small fetch size never stalls on a large batch.

`start_offset == LEO` returns 0 bytes and `TSTORE_OK`. A `start_offset` outside
`[log_start_offset, LEO]` returns `TSTORE_ERR_OFFSET_OUT_OF_RANGE`. If `cap` is
too small for what would be returned, the call returns
`TSTORE_ERR_BUFFER_TOO_SMALL` with `required_bytes` set.

`result_out.next_fetch_offset` is the last returned offset plus one, or
`start_offset` if nothing was returned.

#### `tstore_read_region(P, start_offset, max_offset_excl, max_bytes, min_one_batch, tstore_region* region_out, tstore_read_result* result_out)`

Zero-copy mode, same bounds as `tstore_read()`. Instead of copying, returns a
byte range of one segment file (`handle`, `file_position`, `length`) and a
`lease_id`. The range never spans two segments. While the lease is held, the
segment file is not deleted, even if retention or compaction removes it from the
log. `result_out` is filled in as for `tstore_read()`, with `bytes_written`
equal to `length`.

#### `tstore_release_region(E, uint64_t lease_id)`

Releases a lease. Idempotent: releasing an unknown or already-released lease
returns `TSTORE_OK`. The engine never releases a lease on its own, because the
caller may still be sending from the handle: once the lease ends, the file can
be deleted and the descriptor closed and reused for another file. A lease held
longer than `lease_timeout_ms` is logged as a likely leak, with its partition
and age, and stays valid until it is released.

#### `tstore_scan_headers(P, int64_t from_offset, tstore_batch_header* buf, size_t cap, size_t* count_out, int64_t* next_offset_out)`

Header-only iteration, used to rebuild producer state and transaction state
after a restart. Starts with the batch containing `from_offset`, fills up to
`cap` headers, and sets `*next_offset_out` to the offset to continue from.
`*count_out == 0` means the end of the log was reached. Records are never
decoded. Unlike other array functions, a small `cap` is not an error; it just
returns fewer headers.

### Offsets, time and truncation

#### `tstore_offset_for_timestamp(P, int64_t timestamp, int64_t* offset_out, int64_t* timestamp_out)`

Serves `ListOffsets` requests by timestamp: returns the offset
and timestamp of the first **record** whose timestamp is at least `timestamp`,
or -1 and -1 if there is none. The engine uses the time index to find the
starting position, skips batches whose `maxTimestamp` is below `timestamp`, and
decodes (decompressing if needed) only the first batch that qualifies. For
LogAppendTime batches every record has the batch's `maxTimestamp`, so the
result is that batch's base offset.

#### `tstore_truncate_to(P, int64_t offset, uint32_t flags)`

Removes everything at or above `offset`: whole segments, the tails of the
segment and its indexes, and epoch cache entries. Refuses with
`TSTORE_ERR_INVALID_ARGUMENT` to go below the checkpointed high watermark unless
`flags` contains `TSTORE_TRUNCATE_FORCE`. Truncating at or above LEO does
nothing.

#### `tstore_truncate_fully_and_start_at(P, int64_t offset)`

Deletes all data and sets `log_start_offset = LEO = offset`. Used when a
follower has fallen behind the leader's log start.

#### `tstore_set_stable_bounds(P, int64_t hwm, int64_t lso)`

Pushed by the broker whenever the high watermark or last stable offset changes.
Retention only deletes segments that lie wholly below `hwm`. The compaction
cleaner only works below `min(hwm, lso)`.

### Leader epochs and checkpoints

#### `tstore_epoch_end_offset(P, int32_t epoch, int32_t* end_epoch_out, int64_t* end_offset_out)`

Answers `OffsetForLeaderEpoch`: the largest known epoch less than or equal to
`epoch`, and the start offset of the epoch after it, or LEO if it is the latest
epoch. Both outputs are -1 if no such epoch is known. The epoch cache is
maintained automatically from the `partitionLeaderEpoch` of appended batches.

#### `tstore_epoch_assign(P, int32_t epoch, int64_t start_offset)`

Records explicitly that `epoch` starts at `start_offset`, for a leader of an
empty or idle log that has not yet appended in the new epoch.

#### `tstore_checkpoint_hwm(E, const tstore_tp_offset* entries, size_t count)`

Atomically rewrites `replication-offset-checkpoint` in each log dir with the
entries for partitions in that dir (temp file, fsync, rename, fsync of the
directory).

#### `tstore_read_hwm_checkpoint(E, tstore_tp_offset* buf, size_t cap, size_t* count_out)`

Reads `replication-offset-checkpoint` from every log dir, at broker start-up.
Uses the output-array convention.

#### `tstore_flush(P, int64_t up_to_offset)`

fsyncs everything below `up_to_offset`, including the `.txnindex` entries for
the ABORT markers in that range, and advances the recovery point. It never
advances the recovery point past an ABORT marker whose entry is missing (see
`tstore_txnindex_append`). The same rule applies to every flush the engine makes
on its own.

### Transactions

#### `tstore_txnindex_append(P, const tstore_aborted_txn* txn)`

Called by the broker after it appends an ABORT marker, before it releases the
partition's append lock. Appends the entry to the `.txnindex` of the segment
that contains `txn->last_offset`.

Recovery trusts the `.txnindex` files below the recovery point: there, a missing
file means the segment has no aborted transactions (see
[on-disk.md](on-disk.md#txnindex-aborted-transaction-index)). The append lock
does not protect this, because the engine also flushes without it (time-based
flushes, `tstore_partition_close`, `tstore_close`). So the engine guarantees,
on every path that advances the recovery point:

- The recovery point never passes an ABORT marker in the log whose entry has
  not been written by `tstore_txnindex_append`. Advancing past a marker fsyncs
  its entry along with the segment.
- A partition still holding such a marker, for example because
  `tstore_txnindex_append` failed, is recovered from at most the marker's offset
  the next time it is opened. This holds in the same process and after a
  restart, even if the log dir was shut down cleanly. Recovery then rebuilds
  the segment's `.txnindex`.

How the engine tracks these markers, in memory and across a restart, is left to
its design.

If `tstore_txnindex_append` fails, the broker takes the partition offline, as
for `TSTORE_ERR_IO`, and closes its handle. It does not retry the call or append
more batches to the partition. Recovery restores the entry when the partition
is next opened.

#### `tstore_aborted_txns(P, int64_t start_offset, int64_t end_offset, tstore_aborted_txn* buf, size_t cap, size_t* count_out)`

Aborted transactions whose range overlaps `[start_offset, end_offset)`, for the
`AbortedTransactions` field of a `read_committed` Fetch response. Uses the
output-array convention.

### Maintenance and observability

#### `tstore_run_retention_once(E)`, `tstore_run_cleaner_once(E)`

Test hooks that run one retention pass or one compaction pass synchronously. In
production the background threads run them every
`retention_check_interval_ms` and continuously, respectively.

#### `tstore_get_stats(E, tstore_engine_stats*)`, `tstore_partition_get_stats(P, tstore_partition_stats*)`

Cumulative counters since `tstore_open()`, pulled by the broker on each metrics
scrape. Latency histograms have `TSTORE_LATENCY_BUCKETS` (16) buckets; bucket
*i* counts operations that took at most the *i*-th bound, in milliseconds:

```
0.05  0.1  0.25  0.5  1  2.5  5  10  25  50  100  250  500  1000  2500  +Inf
```

## Data structures

Field types are in the header; this section gives meanings that the header
comments do not.

### `tstore_config`

| Field | Meaning |
| ----- | ------- |
| `log_dirs`, `log_dir_count` | Directories holding partition data (`log.dirs`). At least one. |
| `clock_mode` | `TSTORE_CLOCK_SYSTEM`, or `TSTORE_CLOCK_MANUAL` for tests (see `tstore_set_time_ms`). |
| `log_level` | `TSTORE_LOG_*`. The engine logs JSON lines to stderr with the same field names as the broker. Hot paths never log above debug. |
| `cleaner_threads` | Compaction threads. 0 disables compaction. |
| `flush_scheduler_interval_ms` | How often time-based flush policies are checked. |
| `retention_check_interval_ms` | How often retention runs (`log.retention.check.interval.ms`). |
| `cleaner_dedupe_buffer_bytes` | Memory for the compaction cleaner's key-to-offset map. |
| `file_delete_delay_ms` | Delay between removing a segment from the log and deleting its files (`file.delete.delay.ms`). |
| `lease_timeout_ms` | Zero-copy leases held longer than this are logged as likely leaks. They are not released (see `tstore_release_region`). |

### `tstore_partition_config`

The effective topic configuration, resolved by the broker from broker defaults
and topic overrides. Each field corresponds to the topic config named in its
header comment (the names clients use to set it). `-1` means unlimited for `retention_ms` and
`retention_bytes`, and never for `flush_messages` and `flush_ms`.
`min_cleanable_dirty_ratio_permille` is `min.cleanable.dirty.ratio` multiplied
by 1000 (so 0.5 is 500).

### `tstore_batch_header`

One per batch, from `tstore_scan_headers()`. Fields mirror the record batch
header ([record-batch.md](record-batch.md#batch-header)), plus
`file_position` (byte offset of the batch in its segment) and `size_bytes`
(total batch size). For control batches, `control_type` is
`TSTORE_CONTROL_ABORT` or `TSTORE_CONTROL_COMMIT` and `coordinator_epoch` is set;
otherwise they are `TSTORE_CONTROL_NONE` and -1.

## Status codes

Values are stable and never reused. The client error column is the wire
protocol error the broker returns to clients for each status. The names and
codes are fixed by the protocol that existing clients speak.

| Status | Value | Client error (code) | Meaning and handling |
| ------ | ----- | ------------------- | -------------------- |
| `TSTORE_OK` | 0 | `NONE` (0) | |
| `TSTORE_ERR_OFFSET_OUT_OF_RANGE` | 1 | `OFFSET_OUT_OF_RANGE` (1) | Offset outside `[log_start, LEO]`. Consumers apply `auto.offset.reset`; followers truncate or reset. |
| `TSTORE_ERR_CORRUPT` | 2 | `CORRUPT_MESSAGE` (2) | Bad CRC, length or magic. On produce the client resends. |
| `TSTORE_ERR_INVALID_RECORD` | 3 | `INVALID_RECORD` (87) | Malformed batch structure, or a control batch in `LEADER` mode. |
| `TSTORE_ERR_TOO_LARGE` | 4 | `MESSAGE_TOO_LARGE` (10) | Batch larger than `max_message_bytes`. |
| `TSTORE_ERR_UNSUPPORTED_CODEC` | 5 | `UNSUPPORTED_COMPRESSION_TYPE` (76) | Compression codec outside 0–4. |
| `TSTORE_ERR_NOT_FOUND` | 6 | `UNKNOWN_TOPIC_OR_PARTITION` (3) | Partition does not exist. |
| `TSTORE_ERR_IO` | 7 | `KAFKA_STORAGE_ERROR` (56) | Disk error. The broker takes the partition offline; the process keeps running. |
| `TSTORE_ERR_NON_CONTIGUOUS` | 8 | internal | Follower append starts below LEO or batches overlap. The follower refetches or truncates. Never sent to clients. |
| `TSTORE_ERR_BUFFER_TOO_SMALL` | 9 | internal | Retry with the reported size. |
| `TSTORE_ERR_CLOSED` | 10 | `NOT_LEADER_OR_FOLLOWER` (6) | The handle was closed, for example by a leadership change during the call. |
| `TSTORE_ERR_INVALID_ARGUMENT` | 11 | `UNKNOWN_SERVER_ERROR` (-1) | Caller bug. Logged at ERROR. |
| `TSTORE_ERR_INTERNAL` | 12 | `UNKNOWN_SERVER_ERROR` (-1) | Engine bug. Logged at ERROR. |
| `TSTORE_ERR_NOT_IMPLEMENTED` | 13 | `UNKNOWN_SERVER_ERROR` (-1) | The function is declared but not implemented yet. |

No exception ever crosses the boundary: every exported function catches
everything and turns it into a status. Corrupt data on disk is reported as a
status, never by aborting the process.

## Changing this contract

A change to this document or to `tstore.h` is made in one pull request that
updates, together, the header, this document, the Go interfaces in
`internal/storage`, the in-memory fake, and the conformance suite. It needs
approval from the storage engine owner and the broker owner. After 1.0, a
breaking change keeps the old symbol available, deprecated, for one release
cycle unless everyone agrees otherwise.

## Differences from the original plan

These choices refine the function catalogue in the project's planning guide.
Each is open for review before 1.0.

| Change | Reason |
| ------ | ------ |
| Output structs also start with `struct_size` (the plan required it for inputs only). | Without it, a newer library writing a grown result struct would overflow an older caller's buffer. |
| `skip_crc_check` instead of `verify_crc`. | A zero-filled (older or partly initialised) options struct must mean "verify". |
| Topic names in array elements are inline 256-byte buffers, not pointers. | Arrays of structs containing Go pointers cannot be passed through cgo. Topic names are at most 249 bytes. |
| `tstore_region.handle` is an `int64_t` native handle rather than an `int` fd. | It must hold a Windows `HANDLE` as well as a POSIX fd. |
| `tstore_truncate_to` takes `flags` (`TSTORE_TRUNCATE_FORCE`). | The plan mentions a force option without a parameter for it. |
| `tstore_partition_get_info`, `tstore_get_stats`, `tstore_partition_get_stats`. | `tstore_partition_info` and `tstore_partition_stats` are struct names; C does not allow a function with the same name. |
| `tstore_error` has an `os_error` field. | Disk errors are hard to diagnose without the OS error code. |
| `tstore_offset_for_timestamp` finds the first matching record, not the first matching batch. | That is what clients expect from `ListOffsets`: the offset of the record, not of the batch around it. |
| A follower append may start above LEO; it must not start below it. | Compaction removes whole batches, so a compacted leader log has offset gaps that followers must replicate. |
| Zero-copy leases are never force-released; `lease_timeout_ms` only logs. | A force-released handle could be closed and reused for another file while the broker is still sending from it, so a consumer would receive the wrong bytes. |
