// SPDX-License-Identifier: MIT

package publisher

import (
	"errors"
	"strings"
	"testing"
	"testing/iotest"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

func TestDescribe(t *testing.T) {
	got, err := Describe(good, strings.NewReader("abc"))
	if err != nil {
		t.Fatal(err)
	}
	if got.Size != 3 || got.SHA256 != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" || got.Name != "editor" {
		t.Fatalf("got %+v", got)
	}
}

func TestDescribeRefuses(t *testing.T) {
	bad := good
	bad.Version = "1.1"
	if _, err := Describe(bad, strings.NewReader("abc")); !errors.Is(err, manifest.ErrVersion) {
		t.Fatalf("got %v", err)
	}
	if _, err := Describe(good, iotest.ErrReader(errors.New("read failed"))); err == nil {
		t.Fatal("an unreadable artifact was described")
	}
}

func BenchmarkDescribe(b *testing.B) {
	for b.Loop() {
		_, _ = Describe(good, strings.NewReader("abc"))
	}
}
