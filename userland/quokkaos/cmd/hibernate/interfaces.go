package main

// power is what hibernating asks of the kernel: a sync, and the files of
// /sys/power and /proc/hibernate. It is an interface so that the order —
// sync, mode, then the state — is tested without hibernating the machine
// the test runs on.
type power interface {
	Sync()
	WriteFile(path, text string) error
	ReadFile(path string) (string, error)
	IsRoot() bool
}
