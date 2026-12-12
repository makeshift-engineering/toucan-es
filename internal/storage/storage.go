package storage

import (
	"fmt"
	"slices"
	"sync"
)

// Engine owns the storage directories, background maintenance threads, and
// partition lifecycle. It mirrors the engine-scoped functions in tstore.h.
type Engine interface {
	// OpenPartition opens or creates tp on disk and runs crash recovery if the
	// log dir was not shut down cleanly.
	OpenPartition(tp TopicPartition, cfg TopicConfig) (Log, RecoveryInfo, error)

	// ListPartitions returns all partitions discovered on disk at open time.
	ListPartitions() ([]TopicPartition, error)

	// DeletePartition removes a closed partition asynchronously once all
	// zero-copy leases on it are released.
	DeletePartition(tp TopicPartition) error

	// CheckpointHighWatermarks atomically writes replication-offset-checkpoint
	// across all log dirs with the provided entries.
	CheckpointHighWatermarks(entries map[TopicPartition]int64) error

	// ReadHighWatermarks reads replication-offset-checkpoint from all log dirs.
	ReadHighWatermarks() (map[TopicPartition]int64, error)

	// Stats returns cumulative engine counters since Open.
	Stats() (EngineStats, error)

	// SetTimeMs sets the engine clock when opened with ClockManual.
	SetTimeMs(nowMs int64) error

	// RunRetentionOnce runs a single synchronous retention pass (test hook).
	RunRetentionOnce() error

	// RunCleanerOnce runs a single synchronous compaction pass (test hook).
	RunCleanerOnce() error

	// Close stops background threads, flushes all partitions, writes checkpoints
	// and clean-shutdown markers, and invalidates all handles from this engine.
	Close() error
}

// Log is the per-partition append-only storage handle, mirroring the
// partition-scoped functions in tstore.h.
type Log interface {
	// Append validates and appends concatenated record batches. In AppendLeader
	// and AppendCoordinator modes, buf is stamped in place.
	Append(buf []byte, opts AppendOptions) (AppendResult, error)

	// Read copies whole batches into dst starting with the batch containing
	// startOffset and stopping before maxOffsetExcl or maxBytes (unless
	// minOneBatch is true for the first batch).
	Read(startOffset, maxOffsetExcl int64, maxBytes int32, minOneBatch bool, dst []byte) (ReadResult, error)

	// ScanHeaders reads up to len(dst) batch headers starting at the batch
	// containing fromOffset without decoding records.
	ScanHeaders(fromOffset int64, dst []BatchHeader) (count int, nextOffset int64, err error)

	// OffsetForTimestamp returns the offset and timestamp of the first record
	// with timestamp >= the requested value, or (-1, -1, nil) if none exists.
	OffsetForTimestamp(timestamp int64) (offset, foundTimestamp int64, err error)

	// Info returns current partition offsets, size, segment count, and epoch.
	Info() (PartitionInfo, error)

	// Stats returns cumulative per-partition counters.
	Stats() (PartitionStats, error)

	// TruncateTo removes everything at or above offset, refusing to go below
	// the checkpointed HWM unless TruncateForce is set.
	TruncateTo(offset int64, flags TruncateFlags) error

	// TruncateFullyAndStartAt deletes all data and sets log_start = LEO = offset.
	TruncateFullyAndStartAt(offset int64) error

	// EpochEndOffset answers OffsetForLeaderEpoch for epoch. Both outputs are
	// -1 if no epoch <= the requested epoch is known.
	EpochEndOffset(epoch int32) (endEpoch int32, endOffset int64, err error)

	// AssignEpoch records that epoch starts at startOffset on an idle/new leader.
	AssignEpoch(epoch int32, startOffset int64) error

	// SetStableBounds updates the partition's HWM and LSO for retention and
	// compaction bounds.
	SetStableBounds(hwm, lso int64) error

	// AppendAbortedTxn records an aborted transaction range in .txnindex.
	AppendAbortedTxn(txn AbortedTxn) error

	// AbortedTxns returns aborted transactions overlapping [startOffset, endOffset).
	AbortedTxns(startOffset, endOffset int64) ([]AbortedTxn, error)

	// Flush fsyncs everything below upToOffset and advances the recovery point.
	Flush(upToOffset int64) error

	// UpdateConfig applies a new effective topic configuration for future
	// segment rolls and retention passes.
	UpdateConfig(cfg TopicConfig) error

	// Close flushes and releases the partition handle.
	Close() error
}

// RegionReader is an optional interface implemented by engines that support
// zero-copy segment leases (tstore). Callers type-assert on Engine or Log and
// fall back to Log.Read when unsupported.
type RegionReader interface {
	// ReadRegion leases a byte range of a single segment file for zero-copy
	// transfer. Callers must release every returned lease via ReleaseRegion.
	ReadRegion(tp TopicPartition, startOffset, maxOffsetExcl int64, maxBytes int32, minOneBatch bool) (Region, ReadResult, error)

	// ReleaseRegion releases a lease returned by ReadRegion. It is idempotent.
	ReleaseRegion(leaseID uint64) error
}

// OpenFunc constructs a storage Engine for the given configuration.
type OpenFunc func(cfg EngineConfig) (Engine, error)

var (
	registryMu sync.RWMutex
	registry   = make(map[string]OpenFunc)
)

// Register registers a named storage engine factory (such as "memory" or
// "tstore"). It panics if name is empty, fn is nil, or name is already
// registered.
func Register(name string, fn OpenFunc) {
	if name == "" {
		panic("storage: engine name must not be empty")
	}
	if fn == nil {
		panic("storage: OpenFunc must not be nil")
	}
	registryMu.Lock()
	defer registryMu.Unlock()
	if _, exists := registry[name]; exists {
		panic(fmt.Sprintf("storage: engine %q already registered", name))
	}
	registry[name] = fn
}

// Open opens the storage engine registered under name.
func Open(name string, cfg EngineConfig) (Engine, error) {
	registryMu.RLock()
	fn, ok := registry[name]
	registryMu.RUnlock()
	if !ok {
		return nil, &Error{
			Code: CodeInvalidArgument,
			Op:   "storage.Open",
			Msg:  fmt.Sprintf("unknown storage engine %q", name),
		}
	}
	return fn(cfg)
}

// Engines returns the sorted names of all registered storage engines.
func Engines() []string {
	registryMu.RLock()
	defer registryMu.RUnlock()
	names := make([]string, 0, len(registry))
	for name := range registry {
		names = append(names, name)
	}
	slices.Sort(names)
	return names
}
