# Record batch format

**Version:** 0.9 (draft)

Toucan ES stores and transmits records in batches. A batch is a fixed header
followed by its records, optionally compressed as one block. The same bytes a
producer sends are written to disk and later sent to consumers, so the broker
never re-encodes records.

The layout is byte-compatible with the batches that Apache Kafka clients
produce and consume, so existing clients can talk to a Toucan ES broker. That is
the only reason for the fixed values below, such as the `magic` byte.

This document is the specification both codecs implement:

- the C++ codec in `storage/src/codec`, which is authoritative for what is
  written to disk, and
- the Go codec in `pkg/recordbatch`, used by clients and by the broker to read
  batch headers.

The two implementations share no code. They are kept in agreement by the
[golden corpus](#golden-corpus): reference bytes that both must decode
identically.

Related contracts: [storage-abi.md](storage-abi.md) (how batches are passed to
the storage engine) and [on-disk.md](on-disk.md) (how they are stored).

## Contents

- [Encoding primitives](#encoding-primitives)
- [Batch header](#batch-header)
- [Attributes](#attributes)
- [Records](#records)
- [Compression](#compression)
- [Control batches](#control-batches)
- [What the broker changes](#what-the-broker-changes)
- [Validation on append](#validation-on-append)
- [Golden corpus](#golden-corpus)

## Encoding primitives

- **Fixed-width integers** (`int8`, `int16`, `int32`, `int64`, `uint32`) are
  big-endian.
- **varint** and **varlong** are signed integers, ZigZag-encoded, then written
  as base-128 little-endian groups with the high bit set on every byte except
  the last (the Protocol Buffers encoding). A varint is at most 5 bytes and a
  varlong at most 10. Longer encodings are invalid.
- **Nullable bytes** inside a record are a varint length followed by that many
  bytes. Length `-1` means null; any other negative length is invalid.

ZigZag maps signed to unsigned as `(n << 1) ^ (n >> 63)` (or `>> 31` for
varint), so small magnitudes of either sign stay short.

## Batch header

A batch is a 61-byte header followed by the records section.

| Offset | Size | Field                  | Type   | Set by           | Notes |
| ------ | ---- | ---------------------- | ------ | ---------------- | ----- |
| 0      | 8    | `baseOffset`           | int64  | Broker (leader)  | The producer sends 0. Followers keep the leader's value. |
| 8      | 4    | `batchLength`          | int32  | Producer         | Bytes after this field. Total batch size is `batchLength + 12`. |
| 12     | 4    | `partitionLeaderEpoch` | int32  | Broker (leader)  | The producer sends -1. |
| 16     | 1    | `magic`                | int8   | Producer         | Always 2. Identifies the format; there is only one, so this is a fixed value the clients write, not a version number. |
| 17     | 4    | `crc`                  | uint32 | Producer         | CRC-32C (Castagnoli) of bytes 21 to the end of the batch. |
| 21     | 2    | `attributes`           | int16  | Producer         | See [Attributes](#attributes). |
| 23     | 4    | `lastOffsetDelta`      | int32  | Producer         | Offset of the last record relative to `baseOffset`. |
| 27     | 8    | `baseTimestamp`        | int64  | Producer         | Records store their timestamps relative to it. |
| 35     | 8    | `maxTimestamp`         | int64  | Producer / broker | Largest record timestamp, or the LogAppendTime. |
| 43     | 8    | `producerId`           | int64  | Producer         | -1 for non-idempotent producers. |
| 51     | 2    | `producerEpoch`        | int16  | Producer         | -1 for non-idempotent producers. |
| 53     | 4    | `baseSequence`         | int32  | Producer         | Sequence of the first record, per producer and partition. -1 if not idempotent. Wraps at `INT32_MAX`. |
| 57     | 4    | `recordCount`          | int32  | Producer         | Number of records in the records section. |
| 61     | —    | records                | bytes  | Producer         | Compressed as a single block if the codec is not none. |

Derived values:

- The batch's **last offset** is `baseOffset + lastOffsetDelta`.
- The **CRC does not cover** `baseOffset`, `batchLength`, `partitionLeaderEpoch`
  or `magic`, so the broker can stamp offsets and epochs without recomputing it.
- The smallest valid batch is the bare header: `batchLength` of 49.

## Attributes

| Bits  | Meaning |
| ----- | ------- |
| 0–2   | Compression codec: 0 none, 1 gzip, 2 snappy, 3 lz4, 4 zstd. 5–7 are invalid. |
| 3     | Timestamp type: 0 CreateTime, 1 LogAppendTime. |
| 4     | Transactional. |
| 5     | Control batch. |
| 6     | Delete horizon set: `baseTimestamp` holds the time after which tombstones and transaction markers in this batch may be removed. Only set by log compaction. |
| 7–15  | Unused, written as 0, ignored on read. |

## Records

The records section (after decompression, if compressed) is `recordCount`
records back to back:

| Field            | Type            | Notes |
| ---------------- | --------------- | ----- |
| `length`         | varint          | Bytes in the rest of this record. |
| `attributes`     | int8            | Unused, 0. |
| `timestampDelta` | varlong         | Record timestamp minus `baseTimestamp`. |
| `offsetDelta`    | varint          | Record offset minus `baseOffset`. |
| `keyLength`      | varint          | -1 for a null key. |
| `key`            | bytes           | |
| `valueLength`    | varint          | -1 for a null value, which is a tombstone in compacted topics. |
| `value`          | bytes           | |
| `headerCount`    | varint          | Number of headers, 0 or more. |
| headers          | repeated        | Each: `headerKeyLength` varint, `headerKey` (UTF-8, never null), `headerValueLength` varint (-1 for null), `headerValue`. |

`offsetDelta` is strictly increasing within a batch. In a batch from a producer,
the deltas are `0, 1, …, recordCount - 1`. After compaction, records may be
missing, so deltas can have gaps and `lastOffsetDelta` can be larger than
`recordCount - 1`. A compacted batch can even hold zero records; it is kept so
that the producer state it carries is not lost.

## Compression

When the codec is not none, the whole records section is compressed as one
block. `recordCount` still counts the records inside it. The broker never
recompresses a batch on the produce path.

| Codec  | Block format |
| ------ | ------------ |
| gzip   | A gzip stream (RFC 1952). |
| snappy | Snappy in the Xerial framing used by the Java client: a 16-byte header (the 8 magic bytes `\x82SNAPPY\0`, then two int32 fields, `version` and `compatibleVersion`, both normally 1), then chunks, each an int32 length followed by that many bytes of raw Snappy block. Decoders must also accept a raw, unframed Snappy block, which some clients send. |
| lz4    | The LZ4 frame format. |
| zstd   | A Zstandard frame. |

Compressed output differs between libraries and versions, so compressed batches
are compared by their decoded content, never by their bytes.

## Control batches

A batch with the control attribute set marks the end of a transaction. It holds
exactly one record, written by the transaction coordinator, never by a client.
The transactional attribute is also set, and `producerId` and `producerEpoch`
identify the transaction.

| Part  | Layout |
| ----- | ------ |
| Key   | `version` int16 (0), `type` int16 (0 = ABORT, 1 = COMMIT) |
| Value | `version` int16 (0), `coordinatorEpoch` int32 |

The storage engine accepts control batches only in `COORDINATOR` and
`FOLLOWER` append mode. A control batch in a client `Produce` request is
rejected with `INVALID_RECORD`.

## What the broker changes

When a leader appends a batch (`LEADER` and `COORDINATOR` mode), it changes
these bytes in place and nothing else:

1. `baseOffset`: set to the next offset in the partition. Every record's
   offset follows from it through `offsetDelta`.
2. `partitionLeaderEpoch`: set to the leader's current epoch.
3. With `message.timestamp.type = LogAppendTime` only: the timestamp-type
   attribute bit is set, `maxTimestamp` is set to the broker's current time, and
   the CRC is recomputed. Record timestamp deltas are not touched; readers use
   `maxTimestamp` as every record's timestamp in a LogAppendTime batch.

Followers store the leader's bytes unchanged.

## Validation on append

The storage engine validates every batch in an append before writing any of
them. If any check fails, nothing is written, and the error of the first
failing batch is returned. Checks run in this order:

| # | Check | Failure |
| - | ----- | ------- |
| 1 | At least 61 bytes remain for the header; `batchLength >= 49`; the batch fits in the remaining buffer. After the last batch no bytes remain. | `CORRUPT` |
| 2 | `magic` is 2. | `CORRUPT` |
| 3 | The CRC matches. | `CORRUPT` |
| 4 | The codec is 0–4. | `UNSUPPORTED_CODEC` |
| 5 | The total batch size is at most `max.message.bytes`. | `TOO_LARGE` |
| 6 | `recordCount >= 1` and `recordCount == lastOffsetDelta + 1`. | `INVALID_RECORD` |
| 7 | If the transactional bit is set, `producerId >= 0`. | `INVALID_RECORD` |
| 8 | The control bit is not set (`LEADER` mode only). | `INVALID_RECORD` |

`FOLLOWER` mode runs checks 1–4 and the offset rules in
[storage-abi.md](storage-abi.md#append), but not 5–8, because the leader has
already validated the batch and a compacted batch legitimately fails check 6.

Record-level validation, which needs decompression, is not done on the append
path. Malformed records are caught by the compaction cleaner and by fuzzing.
Producer sequence and epoch checks belong to the broker's producer state, not
to the storage engine.

## Golden corpus

The corpus is captured once from a pinned Apache Kafka 4.x broker, as an
independent reference for the client-facing bytes, and lives in
`spec/testdata/recordbatch/` (single batches) and `spec/testdata/segments/`
(whole partition directories). Each case has the raw bytes (`*.bin`) and the
expected decoded content (`*.json`): header fields, CRC and records.

Both codecs must satisfy these rules:

- **Positive cases, any codec:** decoding produces exactly the header fields
  and records in the expected JSON.
- **Positive cases, codec none:** encoding the expected JSON produces bytes
  identical to the `.bin`.
- **Positive cases, compressed:** encoding produces a batch that decodes to the
  expected content and has a valid CRC. Byte equality is not required.
- **Negative cases, malformed bytes** (flipped CRC bit, truncated batch,
  `batchLength` past the end, wrong magic): both codecs reject them with the
  same class of error, whatever they are doing with the batch.
- **Negative cases, producer validation** (`recordCount` not equal to
  `lastOffsetDelta + 1`): rejected only by the checks applied to a producer's
  batch ([Validation on append](#validation-on-append), checks 5–8, `LEADER`
  and `COORDINATOR` mode). Compaction produces batches with fewer records than
  `lastOffsetDelta + 1`, so decoding, reading from disk and `FOLLOWER` appends
  must accept that shape.

The corpus is append-only. Existing cases are never edited; new cases are
added through the same review as a change to this document.
