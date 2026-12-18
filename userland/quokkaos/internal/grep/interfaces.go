package grep

// lineMatcher decides whether a line holds a match, and where the matches
// lie for -o. It is compiled once from every pattern grep was given.
type lineMatcher interface {
	// matches is whether line holds a match.
	matches(line []byte) bool
	// spans are line's non-empty matches, left to right, as [start, end).
	spans(line []byte) [][2]int
}
