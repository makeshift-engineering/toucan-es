package clock_test

import (
	"slices"
	"sync"
	"testing"
	"time"

	"github.com/makeshift-engineering/toucan-es/pkg/clock"
)

func TestRealClock(t *testing.T) {
	t.Parallel()

	before := clock.Real.Now()
	clock.Real.Sleep(2 * time.Millisecond)
	elapsed := clock.Real.Since(before)
	if elapsed < 2*time.Millisecond {
		t.Fatalf("Since = %v, want >= 2ms", elapsed)
	}

	future := clock.Real.Now().Add(time.Second)
	if clock.Real.Until(future) <= 0 {
		t.Fatalf("Until(%v) <= 0", future)
	}

	timer := clock.Real.NewTimer(time.Hour)
	if !timer.Stop() {
		t.Fatal("Stop on active real timer returned false")
	}
	if timer.Reset(1 * time.Millisecond) {
		t.Fatal("Reset on stopped real timer returned true")
	}
	<-timer.C()

	<-clock.Real.After(1 * time.Millisecond)

	done := make(chan struct{})
	af := clock.Real.AfterFunc(1*time.Millisecond, func() {
		close(done)
	})
	if af.C() != nil {
		t.Fatal("AfterFunc timer channel should be nil")
	}
	<-done
}

func TestManualNowSinceUntilSet(t *testing.T) {
	t.Parallel()

	t0 := time.Date(2026, 1, 1, 12, 0, 0, 0, time.UTC)
	m := clock.NewManual(t0)

	if !m.Now().Equal(t0) {
		t.Fatalf("Now = %v, want %v", m.Now(), t0)
	}

	m.Advance(5 * time.Second)
	if got := m.Since(t0); got != 5*time.Second {
		t.Fatalf("Since = %v, want 5s", got)
	}
	if got := m.Until(t0.Add(12 * time.Second)); got != 7*time.Second {
		t.Fatalf("Until = %v, want 7s", got)
	}

	t1 := t0.Add(20 * time.Second)
	m.Set(t1)
	if !m.Now().Equal(t1) {
		t.Fatalf("Now after Set = %v, want %v", m.Now(), t1)
	}
}

func TestManualPanicsOnInvalidArguments(t *testing.T) {
	t.Parallel()

	t0 := time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC)
	m := clock.NewManual(t0)

	assertPanics := func(name string, fn func()) {
		t.Helper()
		defer func() {
			if recover() == nil {
				t.Fatalf("%s did not panic", name)
			}
		}()
		fn()
	}

	assertPanics("Advance(-1)", func() { m.Advance(-time.Millisecond) })
	assertPanics("Set(past)", func() { m.Set(t0.Add(-time.Second)) })
	assertPanics("AfterFunc(nil)", func() { m.AfterFunc(time.Second, nil) })
}

func TestManualTimersFireInDeadlineOrder(t *testing.T) {
	t.Parallel()

	t0 := time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC)
	m := clock.NewManual(t0)

	var order []string
	var firedAt []time.Time

	m.AfterFunc(30*time.Millisecond, func() {
		order = append(order, "30ms")
		firedAt = append(firedAt, m.Now())
	})
	m.AfterFunc(10*time.Millisecond, func() {
		order = append(order, "10ms-a")
		firedAt = append(firedAt, m.Now())
	})
	m.AfterFunc(10*time.Millisecond, func() {
		order = append(order, "10ms-b")
		firedAt = append(firedAt, m.Now())
		// Scheduling a new timer from inside a callback must not deadlock and
		// should fire within the same Advance if its deadline is <= target.
		m.AfterFunc(10*time.Millisecond, func() {
			order = append(order, "10ms-b+10ms")
			firedAt = append(firedAt, m.Now())
		})
	})

	if got := m.Waiters(); got != 3 {
		t.Fatalf("Waiters = %d, want 3", got)
	}

	m.Advance(25 * time.Millisecond)
	wantOrder := []string{"10ms-a", "10ms-b", "10ms-b+10ms"}
	if !slices.Equal(order, wantOrder) {
		t.Fatalf("order = %v, want %v", order, wantOrder)
	}
	wantTimes := []time.Time{
		t0.Add(10 * time.Millisecond),
		t0.Add(10 * time.Millisecond),
		t0.Add(20 * time.Millisecond),
	}
	for i, wt := range wantTimes {
		if !firedAt[i].Equal(wt) {
			t.Fatalf("firedAt[%d] = %v, want %v", i, firedAt[i], wt)
		}
	}
	if !m.Now().Equal(t0.Add(25 * time.Millisecond)) {
		t.Fatalf("Now = %v, want %v", m.Now(), t0.Add(25*time.Millisecond))
	}

	m.Advance(5 * time.Millisecond)
	wantOrder = append(wantOrder, "30ms")
	if !slices.Equal(order, wantOrder) {
		t.Fatalf("order after second Advance = %v, want %v", order, wantOrder)
	}
	if m.Waiters() != 0 {
		t.Fatalf("Waiters = %d, want 0", m.Waiters())
	}
}

func TestManualStopAndReset(t *testing.T) {
	t.Parallel()

	t0 := time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC)
	m := clock.NewManual(t0)

	fired := false
	af := m.AfterFunc(10*time.Second, func() { fired = true })
	if !af.Stop() {
		t.Fatal("Stop on active timer returned false")
	}
	if af.Stop() {
		t.Fatal("second Stop returned true")
	}
	m.Advance(20 * time.Second)
	if fired {
		t.Fatal("stopped AfterFunc fired")
	}

	// Reset an expired timer and verify it fires at the new deadline.
	timer := m.NewTimer(5 * time.Second)
	m.Advance(5 * time.Second)
	select {
	case ts := <-timer.C():
		if !ts.Equal(t0.Add(25 * time.Second)) {
			t.Fatalf("timer fired at %v, want %v", ts, t0.Add(25*time.Second))
		}
	default:
		t.Fatal("timer did not fire")
	}
	if timer.Stop() {
		t.Fatal("Stop on expired timer returned true")
	}
	if timer.Reset(10 * time.Second) {
		t.Fatal("Reset on expired timer returned true")
	}
	// Resetting an active timer returns true and moves its deadline.
	if !timer.Reset(15 * time.Second) {
		t.Fatal("Reset on active timer returned false")
	}
	m.Advance(10 * time.Second)
	select {
	case ts := <-timer.C():
		t.Fatalf("timer fired early at %v", ts)
	default:
	}
	m.Advance(5 * time.Second)
	select {
	case ts := <-timer.C():
		if !ts.Equal(t0.Add(40 * time.Second)) {
			t.Fatalf("reset timer fired at %v, want %v", ts, t0.Add(40*time.Second))
		}
	default:
		t.Fatal("reset timer did not fire")
	}

	// Reset discards any unread expiration from before Reset.
	unread := m.NewTimer(time.Second)
	m.Advance(time.Second)
	if unread.Reset(10 * time.Second) {
		t.Fatal("Reset on expired unread timer returned true")
	}
	select {
	case ts := <-unread.C():
		t.Fatalf("unread pre-reset expiration leaked: %v", ts)
	default:
	}
	m.Advance(10 * time.Second)
	select {
	case ts := <-unread.C():
		if !ts.Equal(t0.Add(51 * time.Second)) {
			t.Fatalf("reset unread timer fired at %v, want %v", ts, t0.Add(51*time.Second))
		}
	default:
		t.Fatal("reset unread timer did not fire")
	}
}

func TestManualNonPositiveDurations(t *testing.T) {
	t.Parallel()

	t0 := time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC)
	m := clock.NewManual(t0)

	m.Sleep(0)
	m.Sleep(-time.Second)

	select {
	case ts := <-m.After(0):
		if !ts.Equal(t0) {
			t.Fatalf("After(0) = %v, want %v", ts, t0)
		}
	default:
		t.Fatal("After(0) did not fire immediately")
	}

	timer := m.NewTimer(-time.Millisecond)
	if timer.Stop() {
		t.Fatal("NewTimer(-1ms).Stop() returned true")
	}
	<-timer.C()

	done := make(chan struct{})
	m.AfterFunc(0, func() { close(done) })
	<-done
}

func TestManualConcurrentSleep(t *testing.T) {
	t.Parallel()

	t0 := time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC)
	m := clock.NewManual(t0)

	const workers = 8
	var wg sync.WaitGroup
	wg.Add(workers)
	for i := range workers {
		go func(d time.Duration) {
			defer wg.Done()
			m.Sleep(d)
		}(time.Duration(i+1) * time.Second)
	}

	// Wait until all workers have registered their timers.
	deadline := time.Now().Add(2 * time.Second)
	for m.Waiters() < workers {
		if time.Now().After(deadline) {
			t.Fatalf("timed out waiting for %d waiters (got %d)", workers, m.Waiters())
		}
		time.Sleep(time.Millisecond)
	}

	m.Advance(time.Duration(workers) * time.Second)
	wg.Wait()
}
