// SPDX-License-Identifier: MIT

package client

import (
	"bytes"
	"errors"
	"strings"
	"testing"
)

type brokenWriter struct{}

func (brokenWriter) Write([]byte) (int, error) { return 0, errors.New("closed") }

func TestWriteRows(t *testing.T) {
	var out bytes.Buffer
	rows := []Row{{Name: "editor", Available: "1.1.6", Installed: "1.1.5", Description: "An editor"}, {Name: "shell", Available: "1.1.2"}}
	if err := WriteRows(&out, rows); err != nil {
		t.Fatal(err)
	}
	lines := strings.Split(strings.TrimSpace(out.String()), "\n")
	if len(lines) != 3 || !strings.HasPrefix(lines[0], "PROGRAM") || !strings.Contains(lines[1], "1.1.5") || !strings.Contains(lines[2], "-") {
		t.Fatalf("got:\n%s", out.String())
	}
	if err := WriteRows(brokenWriter{}, rows); err == nil {
		t.Fatal("a failed write was not reported")
	}
}

func TestWriteResults(t *testing.T) {
	var out bytes.Buffer
	results := []Result{
		{Name: "editor", Version: "1.1.6", Previous: "1.1.5", Outcome: OutcomeUpdated},
		{Name: "shell", Version: "1.1.2", Outcome: OutcomeCurrent},
		{Name: "bad\x1b[2J", Outcome: OutcomeFailed},
	}
	if err := WriteResults(&out, results); err != nil {
		t.Fatal(err)
	}
	want := "editor: updated 1.1.6 (was 1.1.5)\nshell: up to date 1.1.2\nbad?[2J: failed\n"
	if out.String() != want {
		t.Fatalf("got:\n%s", out.String())
	}
	if err := WriteResults(brokenWriter{}, results); err == nil {
		t.Fatal("a failed write was not reported")
	}
}

func TestOrAbsent(t *testing.T) {
	if orAbsent("") != "-" || orAbsent("1.1.5") != "1.1.5" {
		t.Fatal("orAbsent")
	}
}
