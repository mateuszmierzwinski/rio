package janitor

import "time"

// MaxAge is how long a reserved file may sit unmodified: a chunked upload
// expires after 24 h too, and every chunk written refreshes its file's time.
const MaxAge = 24 * time.Hour

// janitor is Janitor over the shares' roots.
type janitor struct {
	roots   Roots
	cleaner Cleaner
	clock   Clock
	maxAge  time.Duration
}

// New is the janitor; maxAge is the age past which reserved files go.
func New(roots Roots, cleaner Cleaner, clock Clock, maxAge time.Duration) Janitor {
	return &janitor{roots: roots, cleaner: cleaner, clock: clock, maxAge: maxAge}
}

// Sweep cleans each share; a share that fails (drive gone meanwhile) is
// skipped, not fatal to the others.
func (j *janitor) Sweep() int {
	cutoff := j.clock.Now().Add(-j.maxAge)
	total := 0
	for _, dir := range j.roots.Roots() {
		if n, err := j.cleaner.Clean(dir, cutoff); err == nil {
			total += n
		}
	}
	return total
}
