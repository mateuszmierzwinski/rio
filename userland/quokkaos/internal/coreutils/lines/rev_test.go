package lines

import "testing"

func TestRev(t *testing.T) {
	want(t, run(t, "rev", "abc\nzażółć\n\nxy"), "cba\nćłóżaz\n\nyx", 0)
	want(t, run(t, "rev", "a\xffb\n"), "b\xffa\n", 0)
}
