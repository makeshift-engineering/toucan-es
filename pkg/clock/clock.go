// Package clock provides an injectable time abstraction for deterministic
// testing alongside production wall-clock execution.
//
// Production code accepts a Clock (typically Real) rather than calling package
// time directly, allowing tests to drive timeouts, heartbeats, and retry
// backoffs deterministically using Manual.
package clock

import "time"

// Clock abstracts wall-clock reads and timer scheduling.
//
// Implementations must be safe for concurrent use by multiple goroutines.
type Clock interface {
	// Now returns the current time according to the clock.
	Now() time.Time

	// Since returns the time elapsed since t. It is shorthand for Now().Sub(t).
	Since(t time.Time) time.Duration

	// Until returns the duration until t. It is shorthand for t.Sub(Now()).
	Until(t time.Time) time.Duration

	// After waits for the duration d to elapse and then sends the current time
	// on the returned channel.
	After(d time.Duration) <-chan time.Time

	// NewTimer creates a new Timer that will send the current time on its
	// channel after at least duration d.
	NewTimer(d time.Duration) Timer

	// AfterFunc waits for the duration d to elapse and then calls f.
	// It returns a Timer that can be used to cancel the call using Stop.
	AfterFunc(d time.Duration, f func()) Timer

	// Sleep pauses the current goroutine for at least the duration d.
	Sleep(d time.Duration)
}

// Timer represents a single event scheduled on a Clock.
//
// When the Timer expires, the current time is sent on C() unless the Timer was
// created by AfterFunc.
type Timer interface {
	// C returns the channel on which the expiration time is delivered.
	// Returns nil for timers created with AfterFunc.
	C() <-chan time.Time

	// Stop prevents the Timer from firing. It returns true if the call stops
	// the timer, false if the timer has already expired or been stopped.
	Stop() bool

	// Reset changes the timer to expire after duration d. It returns true if
	// the timer had been active, false if it had already expired or been stopped.
	Reset(d time.Duration) bool
}
