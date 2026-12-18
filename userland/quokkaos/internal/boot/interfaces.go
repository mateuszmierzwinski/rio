// Package boot is init for OpenRC scripts: it starts each runlevel's
// services in dependency order — one topological level at a time, the
// services of a level in parallel — by running `openrc-run <script> start`,
// which returns once the service is ready (supervise-daemon waits for
// that). It stops everything in reverse, and answers rc-status, rc-service
// and openrc over init's control socket. Supervision itself is
// supervise-daemon's; boot only orders.
package boot

// Runner runs a service script's command (start, stop …) to completion and
// returns its status. The adapter bounds how long a command may take.
type Runner interface {
	Run(name, command string) int
}

// LevelChanger changes the runlevel when openrc asks: it builds the new
// level's graph and hands it back to StartGraph.
type LevelChanger interface {
	Change(level string) error
}
