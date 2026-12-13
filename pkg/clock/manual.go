package clock

import (
	"slices"
	"sync"
	"time"
)

// Manual is a deterministic Clock whose time only advances when Advance or Set
// is called. It is safe for concurrent use by multiple goroutines.
type Manual struct {
	mu     sync.Mutex
	now    time.Time
	nextID uint64
	timers []*manualTimer
}

// NewManual returns a Manual clock initialized to initial.
func NewManual(initial time.Time) *Manual {
	return &Manual{now: initial}
}

// Now returns the manual clock's current time.
func (m *Manual) Now() time.Time {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.now
}

// Since returns the time elapsed since t according to the manual clock.
func (m *Manual) Since(t time.Time) time.Duration {
	return m.Now().Sub(t)
}

// Until returns the duration until t according to the manual clock.
func (m *Manual) Until(t time.Time) time.Duration {
	return t.Sub(m.Now())
}

// After waits until the manual clock reaches Now().Add(d) and then sends the
// expiration time on the returned channel.
func (m *Manual) After(d time.Duration) <-chan time.Time {
	return m.NewTimer(d).C()
}

// NewTimer creates a Timer scheduled to fire after duration d on m.
// If d <= 0, the timer fires immediately.
func (m *Manual) NewTimer(d time.Duration) Timer {
	return m.newTimer(d, nil)
}

// AfterFunc schedules f to run after duration d on m.
// When Advance or Set reaches the deadline, f is executed synchronously in
// deadline order without holding m's mutex. If d <= 0, f is started immediately
// in a new goroutine to match time.AfterFunc semantics.
func (m *Manual) AfterFunc(d time.Duration, f func()) Timer {
	if f == nil {
		panic("clock: AfterFunc called with nil func")
	}
	return m.newTimer(d, f)
}

// Sleep blocks until the manual clock advances by at least d.
// If d <= 0, Sleep returns immediately.
func (m *Manual) Sleep(d time.Duration) {
	if d <= 0 {
		return
	}
	<-m.After(d)
}

// Waiters returns the number of currently active (pending) timers on m.
// Tests can poll this before calling Advance to ensure goroutines have parked.
func (m *Manual) Waiters() int {
	m.mu.Lock()
	defer m.mu.Unlock()
	return len(m.timers)
}

// Advance moves the clock forward by d and fires all due timers in
// chronological deadline order (breaking ties by creation order).
// Advance panics if d < 0.
func (m *Manual) Advance(d time.Duration) {
	if d < 0 {
		panic("clock: Advance called with negative duration")
	}
	m.mu.Lock()
	target := m.now.Add(d)
	m.advanceToLocked(target)
	m.mu.Unlock()
}

// Set moves the clock forward to t and fires all due timers in chronological
// deadline order. Set panics if t is before the current clock time.
func (m *Manual) Set(t time.Time) {
	m.mu.Lock()
	if t.Before(m.now) {
		m.mu.Unlock()
		panic("clock: Set called with time in the past")
	}
	m.advanceToLocked(t)
	m.mu.Unlock()
}

// advanceToLocked advances m.now to target while firing every timer with
// deadline <= target in order. Caller must hold m.mu; m.mu is temporarily
// released when invoking AfterFunc callbacks so callbacks may inspect or
// schedule timers on m without deadlocking.
func (m *Manual) advanceToLocked(target time.Time) {
	for len(m.timers) > 0 && !m.timers[0].deadline.After(target) {
		t := m.timers[0]
		m.timers = m.timers[1:]
		t.active = false

		if t.deadline.After(m.now) {
			m.now = t.deadline
		}
		now := m.now

		if t.fn != nil {
			fn := t.fn
			m.mu.Unlock()
			fn()
			m.mu.Lock()
			continue
		}

		// Deliver under m.mu so concurrent Reset(0) cannot race with Advance.
		deliverChannelLocked(t.ch, now)
	}
	if target.After(m.now) {
		m.now = target
	}
}

// deliverChannelLocked drains any unread expiration from ch and writes now
// non-blockingly. Caller must hold m.mu so concurrent callers cannot race.
func deliverChannelLocked(ch chan time.Time, now time.Time) {
	select {
	case <-ch:
	default:
	}
	select {
	case ch <- now:
	default:
	}
}

// newTimer allocates a manualTimer and either fires it immediately (d <= 0)
// or inserts it into m's sorted timer queue. If fn is nil, a buffered
// capacity-1 channel is created; otherwise fn is invoked upon expiration.
func (m *Manual) newTimer(d time.Duration, fn func()) *manualTimer {
	var ch chan time.Time
	if fn == nil {
		ch = make(chan time.Time, 1)
	}

	m.mu.Lock()
	m.nextID++
	t := &manualTimer{
		clock: m,
		id:    m.nextID,
		ch:    ch,
		fn:    fn,
	}
	if d <= 0 {
		now := m.now
		if fn != nil {
			m.mu.Unlock()
			go fn()
		} else {
			deliverChannelLocked(ch, now)
			m.mu.Unlock()
		}
		return t
	}

	t.deadline = m.now.Add(d)
	t.active = true
	m.insertLocked(t)
	m.mu.Unlock()
	return t
}

// insertLocked inserts t into m.timers keeping ascending (deadline, id) order.
// Caller must hold m.mu.
func (m *Manual) insertLocked(t *manualTimer) {
	idx, _ := slices.BinarySearchFunc(m.timers, t, func(a, b *manualTimer) int {
		if a.deadline.Before(b.deadline) {
			return -1
		}
		if a.deadline.After(b.deadline) {
			return 1
		}
		if a.id < b.id {
			return -1
		}
		if a.id > b.id {
			return 1
		}
		return 0
	})
	m.timers = slices.Insert(m.timers, idx, t)
}

// removeLocked deactivates t and removes it from m.timers if it is active.
// Returns true if t was active and removed. Caller must hold m.mu.
func (m *Manual) removeLocked(t *manualTimer) bool {
	if !t.active {
		return false
	}
	t.active = false
	for i, cur := range m.timers {
		if cur == t {
			m.timers = slices.Delete(m.timers, i, i+1)
			return true
		}
	}
	return false
}

// manualTimer is a Timer scheduled against a Manual clock.
type manualTimer struct {
	clock    *Manual
	id       uint64 // monotonic tie-breaker for equal deadlines
	deadline time.Time
	active   bool
	ch       chan time.Time // non-nil for NewTimer/After; nil for AfterFunc
	fn       func()         // non-nil for AfterFunc; nil for NewTimer/After
}

// C returns the channel on which expiration times are sent, or nil for AfterFunc.
func (t *manualTimer) C() <-chan time.Time {
	return t.ch
}

// Stop cancels the timer if it is still active, returning true if it was stopped.
func (t *manualTimer) Stop() bool {
	t.clock.mu.Lock()
	defer t.clock.mu.Unlock()
	return t.clock.removeLocked(t)
}

// Reset stops any active schedule for t and reschedules it to fire after d.
// Returns true if t was active before Reset.
func (t *manualTimer) Reset(d time.Duration) bool {
	t.clock.mu.Lock()
	wasActive := t.clock.removeLocked(t)
	if t.ch != nil {
		// Discard any unread pre-reset expiration before rescheduling.
		select {
		case <-t.ch:
		default:
		}
	}
	if d <= 0 {
		now := t.clock.now
		fn := t.fn
		ch := t.ch
		if fn != nil {
			t.clock.mu.Unlock()
			go fn()
		} else {
			deliverChannelLocked(ch, now)
			t.clock.mu.Unlock()
		}
		return wasActive
	}
	t.deadline = t.clock.now.Add(d)
	t.active = true
	t.clock.insertLocked(t)
	t.clock.mu.Unlock()
	return wasActive
}
