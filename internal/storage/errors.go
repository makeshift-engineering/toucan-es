// Package storage defines the Go interfaces, types, and errors for the tstore
// storage engine. They mirror storage/include/tstore/tstore.h and
// docs/contracts/storage-abi.md one-to-one so that the in-memory fake
// (memstore) and the C++ engine (tstore via cgo) are interchangeable.
package storage

import (
	"errors"
	"fmt"
)

// ErrorCode mirrors tstore_status in storage/include/tstore/tstore.h.
// Numeric values are stable and must never be renumbered or reused.
type ErrorCode int32

const (
	// CodeOK indicates the operation succeeded.
	CodeOK ErrorCode = 0
	// CodeOffsetOutOfRange indicates an offset outside [log_start, LEO].
	CodeOffsetOutOfRange ErrorCode = 1
	// CodeCorrupt indicates a bad CRC, length, or magic byte.
	CodeCorrupt ErrorCode = 2
	// CodeInvalidRecord indicates a malformed batch or a client control batch.
	CodeInvalidRecord ErrorCode = 3
	// CodeTooLarge indicates a batch larger than max_message_bytes.
	CodeTooLarge ErrorCode = 4
	// CodeUnsupportedCodec indicates a compression codec outside 0..4.
	CodeUnsupportedCodec ErrorCode = 5
	// CodeNotFound indicates a missing partition or lease.
	CodeNotFound ErrorCode = 6
	// CodeIO indicates an underlying disk I/O error.
	CodeIO ErrorCode = 7
	// CodeNonContiguous indicates a follower append below LEO or overlapping batches.
	CodeNonContiguous ErrorCode = 8
	// CodeBufferTooSmall indicates the caller's output buffer is too small.
	CodeBufferTooSmall ErrorCode = 9
	// CodeClosed indicates the handle was closed before or during the call.
	CodeClosed ErrorCode = 10
	// CodeInvalidArgument indicates a caller error (bad handle, nil, out-of-range).
	CodeInvalidArgument ErrorCode = 11
	// CodeInternal indicates an internal bug in the storage engine.
	CodeInternal ErrorCode = 12
	// CodeNotImplemented indicates the function exists but is not implemented yet.
	CodeNotImplemented ErrorCode = 13
)

// Sentinel errors matched via errors.Is against *Error values.
var (
	ErrOffsetOutOfRange = &Error{Code: CodeOffsetOutOfRange}
	ErrCorrupt          = &Error{Code: CodeCorrupt}
	ErrInvalidRecord    = &Error{Code: CodeInvalidRecord}
	ErrTooLarge         = &Error{Code: CodeTooLarge}
	ErrUnsupportedCodec = &Error{Code: CodeUnsupportedCodec}
	ErrNotFound         = &Error{Code: CodeNotFound}
	ErrIO               = &Error{Code: CodeIO}
	ErrNonContiguous    = &Error{Code: CodeNonContiguous}
	ErrBufferTooSmall   = &Error{Code: CodeBufferTooSmall}
	ErrClosed           = &Error{Code: CodeClosed}
	ErrInvalidArgument  = &Error{Code: CodeInvalidArgument}
	ErrInternal         = &Error{Code: CodeInternal}
	ErrNotImplemented   = &Error{Code: CodeNotImplemented}
)

// Error is the typed error returned by all storage.Engine and storage.Log
// implementations. Callers match categories with errors.Is (e.g.
// errors.Is(err, storage.ErrIO)) and inspect details with errors.As.
type Error struct {
	Code      ErrorCode
	OSError   int32
	Op        string
	Partition TopicPartition
	Msg       string
}

// Error formats the storage error for logging and diagnostics.
func (e *Error) Error() string {
	if e == nil {
		return "<nil>"
	}
	if e.Partition.Topic != "" {
		if e.OSError != 0 {
			return fmt.Sprintf("%s (%s-%d): code=%d os_error=%d: %s",
				e.Op, e.Partition.Topic, e.Partition.Partition, e.Code, e.OSError, e.Msg)
		}
		return fmt.Sprintf("%s (%s-%d): code=%d: %s",
			e.Op, e.Partition.Topic, e.Partition.Partition, e.Code, e.Msg)
	}
	if e.OSError != 0 {
		return fmt.Sprintf("%s: code=%d os_error=%d: %s", e.Op, e.Code, e.OSError, e.Msg)
	}
	return fmt.Sprintf("%s: code=%d: %s", e.Op, e.Code, e.Msg)
}

// Is reports whether target is an *Error with the same ErrorCode.
func (e *Error) Is(target error) bool {
	var other *Error
	if !errors.As(target, &other) || other == nil {
		return false
	}
	return e.Code == other.Code
}
