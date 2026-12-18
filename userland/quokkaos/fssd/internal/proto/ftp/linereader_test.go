package ftp

import (
	"bufio"
	"errors"
	"io"
	"strings"
	"testing"
)

func TestLineReader(t *testing.T) {
	l := newLineReader(bufio.NewReader(strings.NewReader("USER a\r\nNOOP\n")), 16)
	if line, err := l.readLine(); err != nil || string(line) != "USER a\r" {
		t.Errorf("first = %q, %v", line, err)
	}
	if line, err := l.readLine(); err != nil || string(line) != "NOOP" {
		t.Errorf("second = %q, %v", line, err)
	}
	if _, err := l.readLine(); !errors.Is(err, io.EOF) {
		t.Errorf("end = %v", err)
	}
}

func TestLineReaderBoundsMemory(t *testing.T) {
	l := newLineReader(bufio.NewReader(strings.NewReader(strings.Repeat("A", 1<<20))), 4096)
	if _, err := l.readLine(); !errors.Is(err, errLineTooLong) {
		t.Errorf("overlong line = %v", err)
	}
	if cap(l.buf) > 8192 {
		t.Errorf("buffer grew to %d", cap(l.buf))
	}
}

func TestLineReaderWipe(t *testing.T) {
	l := newLineReader(bufio.NewReader(strings.NewReader("PASS hunter2\r\n")), 64)
	line, _ := l.readLine()
	l.wipe()
	if strings.Contains(string(line), "hunter2") {
		t.Error("password still in the line buffer")
	}
}
