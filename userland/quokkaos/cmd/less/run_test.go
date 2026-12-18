package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestOpenInputsReportsWhatCannotBePaged(t *testing.T) {
	dir := t.TempDir()
	good := filepath.Join(dir, "good")
	if err := os.WriteFile(good, []byte("x\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	inputs, status := openInputs("less", []string{good, filepath.Join(dir, "missing"), dir})
	if len(inputs) != 1 || inputs[0].name != good || status != 1 {
		t.Fatalf("%d inputs, status %d", len(inputs), status)
	}
	if inputs, status := openInputs("less", nil); len(inputs) != 1 || inputs[0].r != os.Stdin || status != 0 {
		t.Fatal("no files is standard input")
	}
}

func TestOpenFileRefusesADirectory(t *testing.T) {
	dir := t.TempDir()
	if _, err := openFile(dir); err == nil || !strings.Contains(err.Error(), "is a directory") {
		t.Fatalf("%v", err)
	}
}

// Output that is not a terminal gets the text unchanged.
func TestCopyThrough(t *testing.T) {
	out, err := os.CreateTemp(t.TempDir(), "out")
	if err != nil {
		t.Fatal(err)
	}
	saved := os.Stdout
	os.Stdout = out
	status := copyThrough([]input{{name: "a", r: strings.NewReader("one\n")}, {name: "b", r: strings.NewReader("two\n")}})
	os.Stdout = saved
	got, _ := os.ReadFile(out.Name())
	if status != 0 || string(got) != "one\ntwo\n" {
		t.Fatalf("%d %q", status, got)
	}
}
