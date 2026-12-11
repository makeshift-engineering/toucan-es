# On-disk formats

**Version:** 0.9 (draft)

Every file under a log dir is written by the tstore storage engine. This
document specifies each of them and how a partition is recovered after a crash.

Segment and index files use the same layout as Apache Kafka's, so the golden
corpus of segments captured from a Kafka broker can be used to test tstore, and
existing tools can inspect our segments (see
[Compatibility checks](#compatibility-checks)).

Related contracts: [record-batch.md](record-batch.md) (the contents of `.log`
files) and [storage-abi.md](storage-abi.md) (the calls that write these files).

## Contents

- [Layout](#layout)
- [Ownership](#ownership)
- [Common rules](#common-rules)
- [Segment files](#segment-files)
- [Checkpoint files](#checkpoint-files)
- [Other files](#other-files)
- [Recovery](#recovery)
- [Compatibility checks](#compatibility-checks)

## Layout

```
<log dir>/
├── meta.properties
├── .lock
├── .clean_shutdown                      only between a clean shutdown and the next open
├── recovery-point-offset-checkpoint
├── replication-offset-checkpoint
├── log-start-offset-checkpoint
├── cleaner-offset-checkpoint
└── <topic>-<partition>/
    ├── 00000000000000000000.log
    ├── 00000000000000000000.index
    ├── 00000000000000000000.timeindex
    ├── 00000000000000000000.txnindex    only if the segment has aborted transactions
    ├── 00000000000000052381.log         next segment, base offset 52381
    ├── …
    ├── leader-epoch-checkpoint
    └── partition.metadata
```

A partition directory is named `<topic>-<partition>`, for example `orders-3`.
Internal topics (`__consumer_offsets`, `__transaction_state`,
`__cluster_metadata`) use ordinary partition directories.

## Ownership

The storage engine owns the format of every file below. Some files hold values
that only the broker knows; the broker supplies those values through the
storage ABI and never writes the files itself.

| File | Value supplied by | Through |
| ---- | ----------------- | ------- |
| `meta.properties` | Broker | Written when the log dir is formatted |
| `recovery-point-offset-checkpoint` | Storage engine | Flushes |
| `replication-offset-checkpoint` | Broker (high watermarks) | `tstore_checkpoint_hwm` |
| `log-start-offset-checkpoint` | Storage engine | Retention and truncation |
| `cleaner-offset-checkpoint` | Storage engine | Compaction |
| `*.log`, `*.index`, `*.timeindex` | Storage engine | `tstore_append` |
| `*.txnindex` | Broker (aborted transactions) | `tstore_txnindex_append` |
| `leader-epoch-checkpoint` | Broker (epochs) | Appended batches, `tstore_epoch_assign` |
| `partition.metadata` | Broker (topic ID) | Partition creation |

The broker writes the Raft `quorum-state` file and metadata snapshot
(`*.checkpoint`) files inside `__cluster_metadata-0/` itself; they are not part
of this contract. tstore ignores files it does not recognise, such as the
`*.snapshot` files in the golden corpus's partition directories.

## Common rules

- **Byte order.** All binary integers are big-endian.
- **Segment names.** The base offset (the first offset the segment can hold),
  zero-padded to 20 decimal digits, plus the extension.
- **Atomic replacement.** Checkpoint and metadata files are never edited in
  place. A new version is written to `<name>.tmp`, fsynced, renamed over the old
  file, and then the directory is fsynced.
- **Text files** use `\n` line endings and UTF-8.
- **Temporary suffixes.** `.deleted` marks a segment file waiting for
  asynchronous deletion. `.cleaned` and `.swap` mark files written by an
  in-progress compaction. A partition directory being deleted is renamed to
  `<topic>-<partition>.<id>-delete`, where `<id>` is a random 32-character hex
  string. Recovery finishes or discards all of these (see [Recovery](#recovery)).

## Segment files

A partition's log is a sequence of segments ordered by base offset. Only the
last one, the **active segment**, is appended to. A new segment is started
(**rolled**) when the active one would exceed `segment.bytes`, is older than
`segment.ms`, or one of its indexes is full.

### `.log`

Record batches ([record-batch.md](record-batch.md)) concatenated with
no padding and no file header. Append-only; the only other change is
truncation of the tail. Positions within a segment are `int32`, so a segment is
at most 2 GiB.

### `.index` (offset index)

A sparse map from offset to file position in the `.log`. Fixed 8-byte entries:

| Offset | Size | Field            | Type  |
| ------ | ---- | ---------------- | ----- |
| 0      | 4    | `relativeOffset` | int32 |
| 4      | 4    | `position`       | int32 |

`relativeOffset` is an offset minus the segment's base offset.

**When entries are written.** The engine counts bytes appended since the last
entry. Before appending a batch, if that count exceeds `index.interval.bytes`,
it adds an entry for the batch about to be written, `(last offset of the batch,
position where the batch starts)`, and resets the count. The batch's size is
then added to the count. The first batches of a segment therefore have no entry.

**Lookup** of the batch containing offset *o*:

1. Pick the segment with the largest base offset ≤ *o*.
2. Binary-search the index for the last entry whose offset ≤ *o*; start at its
   position, or at position 0 if there is none.
3. Scan batch headers forward until a batch's last offset ≥ *o*.

**Preallocation.** The active segment's index file is created at
`segment.index.bytes` (rounded down to a whole number of entries) and filled
with zeros as it grows, so it can be memory-mapped. When the segment is rolled
or the engine shuts down cleanly, the file is trimmed to its last entry. A
zero-filled tail therefore means an unclean shutdown, and the index is rebuilt.
A full index forces a roll.

### `.timeindex` (time index)

A sparse map from timestamp to offset. Fixed 12-byte entries:

| Offset | Size | Field            | Type  |
| ------ | ---- | ---------------- | ----- |
| 0      | 8    | `timestamp`      | int64 |
| 8      | 4    | `relativeOffset` | int32 |

The engine tracks the largest timestamp seen in the segment and the offset of
the batch that holds it. Whenever an offset index entry is written, a time
index entry `(largest timestamp so far, its offset)` is also written, but only
if that timestamp is larger than the previous entry's: timestamps in the file
are strictly increasing. When the segment is rolled, a final entry for its
largest timestamp is added if it is not already there. Preallocation and
trimming work as for `.index`.

The timestamp is the batch's `maxTimestamp`, which under LogAppendTime is the
time the broker appended it.

### `.txnindex` (aborted transaction index)

The aborted transactions whose ABORT marker is in this segment. Fixed 34-byte
entries, append-only, created only when the first entry is written:

| Offset | Size | Field              | Type  |
| ------ | ---- | ------------------ | ----- |
| 0      | 2    | `version`          | int16 (0) |
| 2      | 8    | `producerId`       | int64 |
| 10     | 8    | `firstOffset`      | int64 |
| 18     | 8    | `lastOffset`       | int64 |
| 26     | 8    | `lastStableOffset` | int64 |

Offsets are absolute, not relative. `firstOffset` is the offset of the
transaction's first batch, `lastOffset` is the offset of its ABORT marker, and
`lastStableOffset` is the last stable offset right after the marker: the first
offset of the earliest transaction still open, or `lastOffset + 1` if none is.

**A missing file is an empty index.** A segment without aborted transactions
has no `.txnindex`, so a missing file is valid and never by itself a reason to
rebuild. A `.txnindex` is rebuilt only when:

- recovery rebuilds it for an unflushed segment (see [Recovery](#recovery)), or
- the file is damaged: its size is not a whole number of entries, an entry's
  `version` is not 0, or entries' `lastOffset` values do not increase or fall
  outside the segment.

**Rebuilding.** An ABORT marker carries the producer ID but not the offset
where its transaction began, which can lie in an earlier segment. So a
segment's `.txnindex` cannot be rebuilt from that segment alone. The engine
scans batch headers forward from the log start offset to the end of the last
segment being rebuilt, reading the control record of each control batch, and
keeps, per producer ID, the first offset of that producer's open transaction:

- A transactional, non-control batch from a producer with no open transaction
  opens one at the batch's base offset.
- A control batch closes the producer's open transaction. If it is an ABORT
  marker in a segment being rebuilt, an entry is added to that segment's new
  index. Markers in other segments only close the transaction; their
  `.txnindex` files are left as they are.

One scan serves every segment being rebuilt. Each one's new index replaces the
old file atomically (see [Common rules](#common-rules)); a rebuilt segment with
no aborted transactions has its `.txnindex` deleted instead.

A transaction that began before the log start offset is treated as beginning at
its first remaining batch, since nothing earlier can be read. The scan reads
only headers and control records, never other records.

## Checkpoint files

`recovery-point-offset-checkpoint`, `replication-offset-checkpoint`,
`log-start-offset-checkpoint` and `cleaner-offset-checkpoint` share one text
format: a version line (`0`), a line with the entry count, then one line per
partition with the topic, partition and offset separated by single spaces.

```
0
2
orders 0 15230
orders 1 14988
```

Each log dir has its own set, covering only the partitions stored in it.

| File | Offset recorded |
| ---- | --------------- |
| `recovery-point-offset-checkpoint` | Everything below it is flushed to disk; recovery starts here. |
| `replication-offset-checkpoint` | The partition's high watermark. |
| `log-start-offset-checkpoint` | The first offset still readable, after retention or deletion. |
| `cleaner-offset-checkpoint` | Where compaction of the partition stopped. |

### `leader-epoch-checkpoint`

One per partition directory. Same text layout: version `0`, count, then one
`<epoch> <startOffset>` line per epoch, in increasing order. It is rewritten
whenever an epoch is added and when the log is truncated.

```
0
3
0 0
4 1720
7 9031
```

## Other files

### `partition.metadata`

The topic's ID, so a recreated topic with the same name is not mistaken for the
old one:

```
version: 0
topic_id: <topic id>
```

The topic ID is a 128-bit UUID written as URL-safe base64 without padding,
22 characters.

### `meta.properties`

Identifies the log dir. Java properties format, written once when the log dir
is formatted:

```
version=1
cluster.id=<cluster id>
node.id=<node id>
directory.id=<directory id>
```

### `.lock`

An empty file locked with an exclusive OS file lock (`flock` on POSIX,
`LockFileEx` on Windows) for as long as an engine has the log dir open, so two
processes cannot use the same log dir.

### `.clean_shutdown`

An empty file written as the last step of a clean shutdown and deleted when the
log dir is next opened. If it is present at open, recovery is skipped, except
for the partitions described in [Recovery](#recovery).

## Recovery

When a log dir is opened without a clean-shutdown marker, each partition is
recovered as it is opened. A partition that holds an ABORT marker without its
`.txnindex` entry is also recovered, even after a clean shutdown; its recovery
point is never above that marker (see
[storage-abi.md](storage-abi.md#transactions)).
Recovery proceeds as follows:

1. **Finish interrupted operations.** Delete files ending in `.deleted` and
   `.cleaned`. For each `.swap` file, complete the swap it was part of.
2. **Find the unflushed segments:** those containing offsets at or above the
   partition's recovery point.
3. **Validate.** Scan each of those segments from its start, checking every
   batch's length, magic and CRC. Rebuild its `.index` and `.timeindex` from
   the batches. Rebuild its `.txnindex` by the scan in
   [`.txnindex`](#txnindex-aborted-transaction-index), which starts at the log
   start offset because a transaction aborted in this segment may have begun
   in an earlier one.
4. **Truncate.** At the first invalid batch, truncate the segment there and
   delete every later segment.
5. **Repair the rest.** Trim the leader-epoch cache to the new end of the log,
   set the recovery point to the log end offset, and fsync.

A clean open still checks each segment's `.index` and `.timeindex`: a size that
is not a whole number of entries, offsets that do not increase, or entries past
the end of the `.log` cause that index to be rebuilt, and so does a missing one.
A `.txnindex` is rebuilt only if it is damaged; a missing one is an empty index
(see [`.txnindex`](#txnindex-aborted-transaction-index)).

Recovery never aborts the process on corrupt data. It reports what it did
through `tstore_recovery_info` (segments scanned, bytes truncated, duration).

## Compatibility checks

The format is correct when both of these hold:

- tstore opens and reads every partition directory in the golden corpus
  (`spec/testdata/segments/`).
- An independent reader accepts segments written by tstore. The reader used is
  Apache Kafka's `kafka-dump-log.sh --files <segment> --deep-iteration` and
  `--verify-index-only`, because the corpus was captured with the same version.

Where this document and the golden corpus disagree, the corpus is correct and
this document is fixed.
