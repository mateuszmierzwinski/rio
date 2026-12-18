// Package janitor removes what interrupted transfers leave in the shares'
// reserved areas: staged uploads and S3 multipart parts nobody completed,
// and temporary files of writes that never finished. The protocols cannot
// list their own staged keys, so this sweeps by age instead.
package janitor

import "time"

// Roots lists the share directories to clean (sharecfg.Service satisfies it).
type Roots interface {
	Roots() []string
}

// Cleaner removes a share's reserved files not modified since cutoff and
// answers how many it removed (adapters/reserved).
type Cleaner interface {
	Clean(shareDir string, cutoff time.Time) (int, error)
}

// Clock is the time ages are measured by.
type Clock interface {
	Now() time.Time
}

// Janitor sweeps the reserved areas.
type Janitor interface {
	// Sweep cleans every share once and answers the files removed.
	Sweep() int
}
