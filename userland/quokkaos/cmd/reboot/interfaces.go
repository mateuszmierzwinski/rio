package main

// kernel is the two calls a restart needs. It is an interface so the order
// they are made in — sync first, always — is tested without restarting the
// machine the test runs on.
type kernel interface {
	Sync()
	Reboot(cmd int) error
}
