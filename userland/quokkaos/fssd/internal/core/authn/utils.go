package authn

import "time"

// pairKey and addressKey name the two counters a failure feeds.
func pairKey(from, user string) string { return "p\x00" + from + "\x00" + user }
func addressKey(from string) string    { return "a\x00" + from }

// s3Subject is the lockout subject of an access key nobody owns.
func s3Subject(accessKey string) string { return "s3-key\x00" + accessKey }

// systemClock is the wall clock.
type systemClock struct{}

func (systemClock) Now() time.Time { return time.Now() }

// SystemClock is the Clock fssd runs on.
func SystemClock() Clock { return systemClock{} }
