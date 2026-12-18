package janitor

import (
	"errors"
	"testing"
	"time"
)

type fixedRoots []string

func (r fixedRoots) Roots() []string { return r }

type recordingCleaner struct{ cutoffs map[string]time.Time }

func (c *recordingCleaner) Clean(dir string, cutoff time.Time) (int, error) {
	if dir == "bad" {
		return 0, errors.New("gone")
	}
	c.cutoffs[dir] = cutoff
	return 2, nil
}

type fixedClock struct{ t time.Time }

func (c fixedClock) Now() time.Time { return c.t }

func TestSweepCleansEveryRootWithCutoff(t *testing.T) {
	now := time.Unix(1_800_000_000, 0)
	c := &recordingCleaner{cutoffs: map[string]time.Time{}}
	j := New(fixedRoots{"a", "bad", "b"}, c, fixedClock{now}, MaxAge)
	if n := j.Sweep(); n != 4 {
		t.Fatalf("removed %d", n)
	}
	if !c.cutoffs["a"].Equal(now.Add(-MaxAge)) || len(c.cutoffs) != 2 {
		t.Fatalf("%v", c.cutoffs)
	}
}
