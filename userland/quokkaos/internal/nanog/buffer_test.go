package nanog

import "testing"

func TestBufferRoundTripsAFile(t *testing.T) {
	for in, want := range map[string]string{"a\nb\n": "a\nb\n", "a\nb": "a\nb\n", "": "\n", "\n\n": "\n\n"} {
		if got := newBuffer(in).text(); got != want {
			t.Errorf("newBuffer(%q).text() = %q, want %q", in, got, want)
		}
	}
}

func TestInsertSplitBackspaceRemove(t *testing.T) {
	b := newBuffer("ac\n")
	p := b.insert(position{0, 1}, 'b')
	if b.text() != "abc\n" || p != (position{0, 2}) {
		t.Fatalf("insert: %q %v", b.text(), p)
	}
	p = b.split(p)
	if b.text() != "ab\nc\n" || p != (position{1, 0}) {
		t.Fatalf("split: %q %v", b.text(), p)
	}
	p = b.backspace(p)
	if b.text() != "abc\n" || p != (position{0, 2}) {
		t.Fatalf("backspace joins: %q %v", b.text(), p)
	}
	if b.backspace(position{0, 0}) != (position{0, 0}) || b.text() != "abc\n" {
		t.Fatal("backspace at the very start changed something")
	}
	b = newBuffer("ab\ncd\n")
	b.remove(position{0, 2})
	b.remove(position{0, 3})
	if b.text() != "abc\n" { // the join, then the d after it
		t.Fatalf("remove: %q", b.text())
	}
	b.remove(position{0, 3}) // at the very end: nothing
	if b.text() != "abc\n" {
		t.Fatalf("remove at end: %q", b.text())
	}
}

func TestCutAndPasteLines(t *testing.T) {
	b := newBuffer("one\ntwo\nthree\n")
	cut := [][]rune{b.cutLine(0), b.cutLine(0)}
	if b.text() != "three\n" {
		t.Fatalf("cut: %q", b.text())
	}
	if row := b.pasteLines(1, cut); row != 3 || b.text() != "three\none\ntwo\n" {
		t.Fatalf("paste: %d %q", row, b.text())
	}
	single := newBuffer("only\n")
	if string(single.cutLine(0)) != "only" || single.text() != "\n" {
		t.Fatalf("cutting the last line: %q", single.text())
	}
}

func TestFindWrapsAndReportsAbsence(t *testing.T) {
	b := newBuffer("foo bar\nbaz foo\n")
	if p, ok := b.find([]rune("foo"), position{0, 1}); !ok || p != (position{1, 4}) {
		t.Fatalf("next: %v %v", p, ok)
	}
	if p, ok := b.find([]rune("foo"), position{1, 5}); !ok || p != (position{0, 0}) {
		t.Fatalf("wrap: %v %v", p, ok)
	}
	if _, ok := b.find([]rune("nope"), position{0, 0}); ok {
		t.Fatal("found what is not there")
	}
	if _, ok := b.find(nil, position{0, 0}); ok {
		t.Fatal("found an empty term")
	}
}
