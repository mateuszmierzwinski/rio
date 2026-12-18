package metrics

import "errors"

// ErrNoValue is what a reading says when its source answered without it:
// the source is there and working, and this particular number was not in
// the answer. A first /proc/stat reading does that — a busy percentage
// needs two.
var ErrNoValue = errors.New("the source answered without this value")

// ErrNoSources is a collector built with nothing to collect from. It is an
// error rather than an empty snapshot because a console showing no metrics
// at all is indistinguishable from a board that has none, and the two want
// opposite reactions.
var ErrNoSources = errors.New("qmc: no metric sources were configured")
