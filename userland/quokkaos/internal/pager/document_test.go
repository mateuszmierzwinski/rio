package pager

import (
	"io"
	"strings"
	"testing"
	"time"
)

// waitDone waits for d to be read through.
func waitDone(t *testing.T, d Document) {
	t.Helper()
	deadline := time.After(5 * time.Second)
	for !d.Done() {
		select {
		case <-d.Changed():
		case <-deadline:
			t.Fatal("never done")
		}
	}
}

func TestStreamDocumentReadsLines(t *testing.T) {
	d := NewDocument("in", strings.NewReader("a\r\nb\n\nlast"))
	waitDone(t, d)
	if d.Lines() != 4 || d.Line(0) != "a" || d.Line(2) != "" || d.Line(3) != "last" {
		t.Fatalf("%d %q %q", d.Lines(), d.Line(0), d.Line(3))
	}
	if d.Line(-1) != "" || d.Line(9) != "" || d.Name() != "in" {
		t.Fatal("out of range")
	}
}

func TestStreamDocumentSplitsHugeLines(t *testing.T) {
	d := NewDocument("bin", strings.NewReader(strings.Repeat("x", maxLineBytes*2+5)))
	waitDone(t, d)
	if d.Lines() != 3 || len(d.Line(0)) != maxLineBytes || len(d.Line(2)) != 5 {
		t.Fatalf("%d lines", d.Lines())
	}
}

// A pipe is shown while it is still being written.
func TestStreamDocumentGrowsAsThePipeIsWritten(t *testing.T) {
	r, w := io.Pipe()
	d := NewDocument("pipe", r)
	_, _ = io.WriteString(w, "one\n")
	deadline := time.After(5 * time.Second)
	for d.Lines() < 1 {
		select {
		case <-d.Changed():
		case <-deadline:
			t.Fatal("the first line never arrived")
		}
	}
	if d.Done() {
		t.Fatal("done with the pipe still open")
	}
	_ = w.Close()
	waitDone(t, d)
}

func TestTextDocument(t *testing.T) {
	d := NewTextDocument("t", "a\nb\n")
	if !d.Done() || d.Lines() != 2 || d.Line(1) != "b" {
		t.Fatal("text document")
	}
}
