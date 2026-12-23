package main

import (
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestTheScreenIsToldAndGivenTime(t *testing.T) {
	dir := t.TempDir()
	pid, file := filepath.Join(dir, "displayd.pid"), filepath.Join(dir, "leaving")
	var slept time.Duration
	d := newScreenFarewell(file, pid, 1500*time.Millisecond, func(p time.Duration) { slept += p })
	d.Farewell("poweroff")
	if _, err := os.Stat(file); err == nil || slept != 0 {
		t.Fatalf("no display server: wrote the file or slept %v", slept)
	}
	if err := os.WriteFile(pid, []byte("1\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	d.Farewell("poweroff")
	if got, err := os.ReadFile(file); err != nil || string(got) != "poweroff\n" || slept != 1500*time.Millisecond {
		t.Fatalf("file %q, %v, slept %v", got, err, slept)
	}
}

func TestAFileThatCannotBeWrittenDelaysNothing(t *testing.T) {
	dir := t.TempDir()
	pid := filepath.Join(dir, "displayd.pid")
	if err := os.WriteFile(pid, nil, 0o600); err != nil {
		t.Fatal(err)
	}
	slept := false
	newScreenFarewell(filepath.Join(dir, "no-such-dir", "leaving"), pid, time.Second, func(time.Duration) { slept = true }).Farewell("restart")
	if slept {
		t.Fatal("slept though nothing was told")
	}
}
