package storage

// LatencyBuckets is the number of buckets in EngineStats.FlushLatencyBuckets,
// matching TSTORE_LATENCY_BUCKETS in tstore.h.
const LatencyBuckets = 16

// MaxTopicLen is the maximum topic name length in bytes, matching
// TSTORE_MAX_TOPIC_LEN in tstore.h.
const MaxTopicLen = 249

// TopicPartition identifies a single topic partition.
type TopicPartition struct {
	Topic     string
	Partition int32
}

// ClockMode selects how the storage engine observes time.
type ClockMode int32

const (
	// ClockSystem uses the operating system clock.
	ClockSystem ClockMode = 0
	// ClockManual advances time only through Engine.SetTimeMs (for tests).
	ClockManual ClockMode = 1
)

// LogLevel controls the storage engine's stderr JSON logging verbosity.
type LogLevel int32

// Log levels matching TSTORE_LOG_* in tstore.h.
const (
	LogTrace LogLevel = 0
	LogDebug LogLevel = 1
	LogInfo  LogLevel = 2
	LogWarn  LogLevel = 3
	LogError LogLevel = 4
	LogOff   LogLevel = 5
)

// TimestampType specifies whether batches use producer CreateTime or broker LogAppendTime.
type TimestampType int32

// Timestamp types matching TSTORE_TIMESTAMP_* in tstore.h.
const (
	TimestampCreateTime    TimestampType = 0
	TimestampLogAppendTime TimestampType = 1
)

// CleanupPolicy is a bitmask controlling segment retention and log compaction.
type CleanupPolicy uint32

// Cleanup policy bit flags matching TSTORE_CLEANUP_* in tstore.h.
const (
	CleanupDelete  CleanupPolicy = 1 << 0
	CleanupCompact CleanupPolicy = 1 << 1
)

// AppendMode selects how Log.Append handles offsets, epochs, and control batches.
type AppendMode int32

const (
	// AppendLeader assigns offsets from LEO, stamps leader epoch, and rejects control batches.
	AppendLeader AppendMode = 0
	// AppendCoordinator behaves like AppendLeader while allowing control batches.
	AppendCoordinator AppendMode = 1
	// AppendFollower preserves leader-assigned offsets and epochs, rejecting gaps below LEO.
	AppendFollower AppendMode = 2
)

// TruncateFlags controls optional behaviour of Log.TruncateTo.
type TruncateFlags uint32

const (
	// TruncateForce allows truncating below the checkpointed high watermark.
	TruncateForce TruncateFlags = 1 << 0
)

// ControlType identifies the transaction marker type in a control batch header.
type ControlType int16

// Control batch types matching TSTORE_CONTROL_* in tstore.h.
const (
	ControlNone   ControlType = -1
	ControlAbort  ControlType = 0
	ControlCommit ControlType = 1
)

// EngineConfig configures Engine opening, mirroring tstore_config.
type EngineConfig struct {
	LogDirs                  []string
	ClockMode                ClockMode
	LogLevel                 LogLevel
	CleanerThreads           int32
	FlushSchedulerIntervalMs int64
	RetentionCheckIntervalMs int64
	CleanerDedupeBufferBytes int64
	FileDeleteDelayMs        int64
	LeaseTimeoutMs           int64
}

// TopicConfig holds the effective topic configuration resolved by the broker,
// mirroring tstore_partition_config.
type TopicConfig struct {
	TimestampType                  TimestampType
	IndexIntervalBytes             int32
	IndexMaxBytes                  int32
	MaxMessageBytes                int32
	CleanupPolicy                  CleanupPolicy
	MinCleanableDirtyRatioPermille int32
	SegmentBytes                   int64
	SegmentMs                      int64
	RetentionMs                    int64
	RetentionBytes                 int64
	DeleteRetentionMs              int64
	MinCompactionLagMs             int64
	FlushMessages                  int64
	FlushMs                        int64
}

// RecoveryInfo reports crash recovery work performed by Engine.OpenPartition.
type RecoveryInfo struct {
	Recovered       bool
	SegmentsScanned int64
	BytesTruncated  int64
	DurationMs      int64
}

// PartitionInfo reports current log metadata, mirroring tstore_partition_info.
type PartitionInfo struct {
	LatestEpoch      int32
	LogStartOffset   int64
	LogEndOffset     int64
	RecoveryPoint    int64
	SizeBytes        int64
	SegmentCount     int64
	ActiveBaseOffset int64
}

// AppendOptions configures a single Log.Append call, mirroring tstore_append_opts.
type AppendOptions struct {
	Mode         AppendMode
	LeaderEpoch  int32
	SkipCRCCheck bool
	NowMs        int64
}

// AppendResult summarizes the outcome of Log.Append, mirroring tstore_append_result.
type AppendResult struct {
	BatchCount           int32
	Rolled               bool
	FirstOffset          int64
	LastOffset           int64
	MaxTimestamp         int64
	OffsetOfMaxTimestamp int64
	LogAppendTimeMs      int64
	Bytes                int64
	LogStartOffset       int64
}

// ReadResult summarizes the outcome of Log.Read or RegionReader.ReadRegion,
// mirroring tstore_read_result.
type ReadResult struct {
	BytesWritten         int
	RequiredBytes        int
	FirstBatchBaseOffset int64
	NextFetchOffset      int64
	LogStartOffset       int64
	LogEndOffset         int64
}

// Region describes a leased segment file byte range for zero-copy sends,
// mirroring tstore_region.
type Region struct {
	Handle       int64
	FilePosition int64
	Length       int64
	LeaseID      uint64
}

// BatchHeader summarizes one record batch header without decoding its records,
// mirroring tstore_batch_header.
type BatchHeader struct {
	BaseOffset           int64
	LastOffset           int64
	BaseTimestamp        int64
	MaxTimestamp         int64
	ProducerID           int64
	FilePosition         int64
	SizeBytes            int32
	PartitionLeaderEpoch int32
	BaseSequence         int32
	RecordCount          int32
	CoordinatorEpoch     int32
	Attributes           int16
	ProducerEpoch        int16
	ControlType          ControlType
}

// AbortedTxn records an aborted transaction's offset range from .txnindex,
// mirroring tstore_aborted_txn.
type AbortedTxn struct {
	ProducerID       int64
	FirstOffset      int64
	LastOffset       int64
	LastStableOffset int64
}

// EngineStats holds cumulative engine-wide counters and flush latency buckets,
// mirroring tstore_engine_stats.
type EngineStats struct {
	PartitionsOpen                int64
	AppendsTotal                  int64
	AppendBytesTotal              int64
	ReadsTotal                    int64
	ReadBytesTotal                int64
	SegmentRollsTotal             int64
	IndexEntriesTotal             int64
	FlushesTotal                  int64
	FlushLatencyBuckets           [LatencyBuckets]int64
	RecoveriesTotal               int64
	RecoveryBytesTruncatedTotal   int64
	RetentionSegmentsDeletedTotal int64
	CleanerRunsTotal              int64
	CleanerBytesReclaimedTotal    int64
	LiveLeases                    int64
}

// PartitionStats holds cumulative per-partition counters, mirroring
// tstore_partition_stats.
type PartitionStats struct {
	AppendsTotal      int64
	AppendBytesTotal  int64
	ReadsTotal        int64
	ReadBytesTotal    int64
	SegmentRollsTotal int64
	LiveLeases        int64
}
