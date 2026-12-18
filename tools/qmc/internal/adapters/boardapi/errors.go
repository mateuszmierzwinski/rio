package boardapi

import "strconv"

// ErrStatus is a daemon that answered and refused.
//
// It is a named type because the console shows it to a person, and the two
// halves of it answer different questions: the status says whether this
// console asked for something the daemon does not have (a version
// mismatch, a path that was renamed), and the message is the daemon's own
// words about it.
type ErrStatus struct {
	Status  int
	Message string
}

// Error names the status and, when the daemon said anything, what it said.
func (e *ErrStatus) Error() string {
	out := "the daemon refused with status " + strconv.Itoa(e.Status)
	if e.Message == "" {
		return out
	}
	return out + ": " + e.Message
}
