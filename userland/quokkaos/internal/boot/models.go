package boot

// record is what boot knows of a service beyond its OpenRC state: the
// runlevel that started it, and why it did not start.
type record struct {
	level  string
	detail string
}
