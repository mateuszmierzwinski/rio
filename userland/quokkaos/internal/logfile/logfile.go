// Package logfile captures a service's output with a bound on how much disk
// it can take.
//
// **Rotation by rename, because there is no ftruncate.** The kernel has no
// ftruncate, lseek or pwrite (docs/syscall-gaps.md), so a file cannot be
// trimmed in place: the only way to bound a log is to move it aside and
// start again. renameat2 was implemented for this. One rotated file is kept,
// which is the compromise the specification asks for — enough to see what
// happened before a crash, bounded enough that a crash loop cannot fill the
// disk.
package logfile

import (
	"fmt"
	"io"
	"sync"
)

// Store is the filesystem as this package needs it: three operations, each
// one the kernel implements.
type Store interface {
	// Append opens a file for appending, creating it if absent.
	Append(path string) (io.WriteCloser, error)
	// Size is a file's length in bytes, or zero if it is absent.
	Size(path string) int64
	// Rename moves a file over whatever is at the destination.
	Rename(from, to string) error
	// Remove deletes a file, ignoring its absence.
	Remove(path string) error
}

// Writer is a bounded, rotating log for one service.
//
// Safe for two goroutines because a service's stdout and stderr are captured
// separately and both land here: without the mutex, two writes could
// interleave inside one line, and the rotation check could run twice.
type Writer struct {
	mu    sync.Mutex
	store Store
	path  string
	cap   int64
	size  int64
	file  io.WriteCloser
}

// DefaultCap is how large one log may grow before it is rotated.
//
// A quarter of a megabyte: enough to hold the output around a failure,
// small enough that twenty services cannot take ten megabytes between them
// on a board whose root filesystem is shared with everything else.
const DefaultCap = 256 * 1024

// New opens a service's log, continuing an existing one.
//
// It takes the existing size into account rather than starting the count at
// zero, because an init that restarts — or a service that is stopped and
// started — must not be able to grow a log past its cap by forgetting what
// is already in it.
func New(store Store, path string, cap int64) (*Writer, error) {
	if cap <= 0 {
		cap = DefaultCap
	}
	w := &Writer{store: store, path: path, cap: cap, size: store.Size(path)}
	file, err := store.Append(path)
	if err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	w.file = file
	return w, nil
}

// Write appends, rotating first if this write would cross the cap.
//
// **Before, not after.** Rotating afterwards lets a single large write take
// the file past its bound and leaves it there until the next write, which on
// a service that logs once an hour is an hour of being over the limit.
func (w *Writer) Write(p []byte) (int, error) {
	w.mu.Lock()
	defer w.mu.Unlock()
	if w.size+int64(len(p)) > w.cap {
		if err := w.rotate(); err != nil {
			return 0, err
		}
	}
	n, err := w.file.Write(p)
	w.size += int64(n)
	return n, err
}

// rotate moves the current log to .1 and opens a fresh one.
//
// The old .1 is removed first: a rename over an existing file is legal, but
// removing it keeps the two steps independent, so a failure leaves either
// the old pair or the new one rather than a half-rotated state whose shape
// depends on which call failed.
func (w *Writer) rotate() error {
	_ = w.file.Close()
	_ = w.store.Remove(w.path + ".1")
	if err := w.store.Rename(w.path, w.path+".1"); err != nil {
		// **Reopen rather than give up.** A log that cannot rotate is a
		// reason to keep writing to it, not to lose the service's output:
		// this runs under PID 1, and silence is worse than an over-long
		// file.
		file, reopen := w.store.Append(w.path)
		if reopen != nil {
			return fmt.Errorf("rotating %s: %w", w.path, err)
		}
		w.file = file
		return nil
	}
	file, err := w.store.Append(w.path)
	if err != nil {
		return fmt.Errorf("reopening %s after rotation: %w", w.path, err)
	}
	w.file = file
	w.size = 0
	return nil
}

// Close releases the file.
func (w *Writer) Close() error {
	w.mu.Lock()
	defer w.mu.Unlock()
	if w.file == nil {
		return nil
	}
	err := w.file.Close()
	w.file = nil
	return err
}
