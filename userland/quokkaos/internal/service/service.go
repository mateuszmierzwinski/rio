// Package service is a supervised service's shape — what to run, how it
// depends on others, when it is ready, how it restarts — and the arithmetic
// of its restart policy.
//
// It used to read that shape from TOML files under /etc/init.d; init now
// runs OpenRC scripts only, and openrc-run and supervise-daemon fill the
// same structure from a script and its conf.d, so the parser is gone and the
// shape stays.
package service

// Policy is the restart policy with its default applied.
//
// The default is on-failure rather than no: a service worth declaring is one
// worth bringing back when it dies of something, and a file that means "do
// not restart" can say so.
func (f *File) Policy() RestartPolicy {
	if f.Restart.Policy == "" {
		return RestartOnFailure
	}
	return f.Restart.Policy
}
