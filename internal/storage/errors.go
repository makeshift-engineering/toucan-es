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

// String returns the symbolic name of c (for example "NOT_FOUND").
func (c ErrorCode) String() string {
	switch c {
	case CodeOK:
		return "OK"
	case CodeOffsetOutOfRange:
		return "OFFSET_OUT_OF_RANGE"
	case CodeCorrupt:
		return "CORRUPT"
	case CodeInvalidRecord:
		return "INVALID_RECORD"
	case CodeTooLarge:
		return "TOO_LARGE"
	case CodeUnsupportedCodec:
		return "UNSUPPORTED_CODEC"
	case CodeNotFound:
		return "NOT_FOUND"
	case CodeIO:
		return "IO"
	case CodeNonContiguous:
		return "NON_CONTIGUOUS"
	case CodeBufferTooSmall:
		return "BUFFER_TOO_SMALL"
	case CodeClosed:
		return "CLOSED"
	case CodeInvalidArgument:
		return "INVALID_ARGUMENT"
	case CodeInternal:
		return "INTERNAL"
	case CodeNotImplemented:
		return "NOT_IMPLEMENTED"
	default:
		return fmt.Sprintf("UNKNOWN(%d)", int32(c))
	}
}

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
	if e.Op == "" && e.Partition.Topic == "" && e.OSError == 0 && e.Msg == "" {
		return e.Code.String()
	}
	var prefix string
	switch {
	case e.Op != "" && e.Partition.Topic != "":
		prefix = fmt.Sprintf("%s (%s-%d): ", e.Op, e.Partition.Topic, e.Partition.Partition)
	case e.Op != "":
		prefix = e.Op + ": "
	case e.Partition.Topic != "":
		prefix = fmt.Sprintf("(%s-%d): ", e.Partition.Topic, e.Partition.Partition)
	}
	if e.OSError != 0 {
		if e.Msg != "" {
			return fmt.Sprintf("%scode=%s os_error=%d: %s", prefix, e.Code, e.OSError, e.Msg)
		}
		return fmt.Sprintf("%scode=%s os_error=%d", prefix, e.Code, e.OSError)
	}
	if e.Msg != "" {
		return fmt.Sprintf("%scode=%s: %s", prefix, e.Code, e.Msg)
	}
	return fmt.Sprintf("%scode=%s", prefix, e.Code)
}

// Is reports whether target is an *Error with the same ErrorCode.
func (e *Error) Is(target error) bool {
	var other *Error
	if !errors.As(target, &other) || other == nil {
		return false
	}
	return e.Code == other.Code
}
