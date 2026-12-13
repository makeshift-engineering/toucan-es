package storage_test

import (
	"errors"
	"fmt"
	"slices"
	"strings"
	"sync/atomic"
	"testing"

	"github.com/makeshift-engineering/toucan-es/internal/storage"
)

func TestErrorMatchingAndFormatting(t *testing.T) {
	t.Parallel()

	err := &storage.Error{
		Code:      storage.CodeIO,
		OSError:   28,
		Op:        "tstore_flush",
		Partition: storage.TopicPartition{Topic: "orders", Partition: 3},
		Msg:       "no space left",
	}

	wrapped := fmt.Errorf("partition append failed: %w", err)
	if !errors.Is(wrapped, storage.ErrIO) {
		t.Fatalf("errors.Is(wrapped, ErrIO) = false, want true")
	}
	if errors.Is(wrapped, storage.ErrCorrupt) {
		t.Fatalf("errors.Is(wrapped, ErrCorrupt) = true, want false")
	}

	var got *storage.Error
	if !errors.As(wrapped, &got) {
		t.Fatal("errors.As failed")
	}
	if got.OSError != 28 || got.Partition.Topic != "orders" || got.Partition.Partition != 3 {
		t.Fatalf("unexpected Error fields: %+v", got)
	}

	msg := err.Error()
	for _, want := range []string{"tstore_flush", "orders-3", "os_error=28", "no space left"} {
		if !strings.Contains(msg, want) {
			t.Fatalf("Error() = %q, missing %q", msg, want)
		}
	}

	if storage.ErrNotFound.Error() != "NOT_FOUND" {
		t.Fatalf("ErrNotFound.Error() = %q, want NOT_FOUND", storage.ErrNotFound.Error())
	}

	var nilErr *storage.Error
	if nilErr.Error() != "<nil>" {
		t.Fatalf("nil Error() = %q, want <nil>", nilErr.Error())
	}
	if err.Is(errors.New("plain error")) {
		t.Fatal("Error.Is matched non-storage error")
	}
}

func TestOpenUnknownEngineReturnsInvalidArgument(t *testing.T) {
	t.Parallel()

	_, err := storage.Open("nonexistent-engine", storage.EngineConfig{})
	if !errors.Is(err, storage.ErrInvalidArgument) {
		t.Fatalf("Open(nonexistent) err = %v, want ErrInvalidArgument", err)
	}
}

var mockEngineSeq atomic.Int64

func TestRegisterAndOpenEngine(t *testing.T) {
	name := fmt.Sprintf("test-mock-engine-%d", mockEngineSeq.Add(1))
	called := false
	storage.Register(name, func(_ storage.EngineConfig) (storage.Engine, error) {
		called = true
		return nil, nil
	})

	if !slices.Contains(storage.Engines(), name) {
		t.Fatalf("Engines() = %v, missing %q", storage.Engines(), name)
	}

	if _, err := storage.Open(name, storage.EngineConfig{}); err != nil {
		t.Fatalf("Open(%q) unexpected error: %v", name, err)
	}
	if !called {
		t.Fatalf("factory for %q was not called", name)
	}

	assertPanics := func(label string, fn func()) {
		t.Helper()
		defer func() {
			if recover() == nil {
				t.Fatalf("%s did not panic", label)
			}
		}()
		fn()
	}

	assertPanics("duplicate Register", func() {
		storage.Register(name, func(_ storage.EngineConfig) (storage.Engine, error) { return nil, nil })
	})
	assertPanics("empty name", func() {
		storage.Register("", func(_ storage.EngineConfig) (storage.Engine, error) { return nil, nil })
	})
	assertPanics("nil OpenFunc", func() {
		storage.Register("other-engine", nil)
	})
}
