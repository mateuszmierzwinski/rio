// SPDX-License-Identifier: MIT

package hubconf

import (
	"errors"
	"testing"
)

const sample = `# the board's hub
hub = http://192.168.86.119:8140

root=/opt/bin
`

func TestDefaults(t *testing.T) {
	got := Defaults("riscv64")
	if got.Keys != DefaultKeys || got.Root != DefaultRoot || got.State != DefaultState || got.Target != "riscv64" || got.Hub != "" {
		t.Fatalf("got %+v", got)
	}
}

func TestParse(t *testing.T) {
	got, err := Parse([]byte(sample), Defaults("riscv64"))
	if err != nil {
		t.Fatal(err)
	}
	if got.Hub != "http://192.168.86.119:8140" || got.Root != "/opt/bin" || got.Keys != DefaultKeys {
		t.Fatalf("got %+v", got)
	}
}

func TestParseRefuses(t *testing.T) {
	cases := map[string]error{
		"":                             ErrNoHub,
		"hub http://x":                 ErrSyntax,
		"hub = http://x\nhubb = y":     ErrUnknownKey,
		"hub = http://x\nroot = bin":   ErrPath,
		"hub = http://x\nstate = ":     ErrPath,
		"hub = http://x\ntarget = ../": ErrTarget,
	}
	for text, want := range cases {
		if _, err := Parse([]byte(text), Defaults("riscv64")); !errors.Is(err, want) {
			t.Errorf("%q: want %v, got %v", text, want, err)
		}
	}
}

func TestSet(t *testing.T) {
	var config Config
	for _, key := range []string{"hub", "keys", "root", "state", "target"} {
		if err := set(&config, key, "/v"); err != nil {
			t.Fatal(err)
		}
	}
	if config.Hub != "/v" || config.Keys != "/v" || config.Root != "/v" || config.State != "/v" || config.Target != "/v" {
		t.Fatalf("got %+v", config)
	}
	if err := set(&config, "Hub", "x"); !errors.Is(err, ErrUnknownKey) {
		t.Fatalf("got %v", err)
	}
}

func TestCheck(t *testing.T) {
	good := Defaults("riscv64")
	good.Hub = "http://hub"
	if err := check(good); err != nil {
		t.Fatal(err)
	}
	if err := check(Defaults("")); !errors.Is(err, ErrNoHub) {
		t.Fatalf("got %v", err)
	}
}

func BenchmarkDefaults(b *testing.B) {
	for b.Loop() {
		Defaults("riscv64")
	}
}

func BenchmarkParse(b *testing.B) {
	text, defaults := []byte(sample), Defaults("riscv64")
	for b.Loop() {
		_, _ = Parse(text, defaults)
	}
}

func BenchmarkSet(b *testing.B) {
	var config Config
	for b.Loop() {
		_ = set(&config, "root", "/usr/bin")
	}
}

func BenchmarkCheck(b *testing.B) {
	config := Defaults("riscv64")
	config.Hub = "http://hub"
	for b.Loop() {
		_ = check(config)
	}
}
