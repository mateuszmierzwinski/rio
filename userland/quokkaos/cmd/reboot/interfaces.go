package main

// kernel is the two calls a restart needs. It is an interface so the order
// they are made in — sync first, always — is tested without restarting the
// machine the test runs on.
type kernel interface {
	Sync()
	Reboot(cmd int) error
}

// desktop is told that the machine is leaving, before anything stops, so a
// person at the screen sees "Restarting" or "Shutting down" and not a
// picture that froze.
type desktop interface {
	Farewell(action string)
}
