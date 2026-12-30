// SPDX-License-Identifier: MIT

package api

import (
	"errors"
	"fmt"
	"net"
	"net/http"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

func TestParseAllowed(t *testing.T) {
	nets, err := ParseAllowed(" 192.168.86.0/24, 10.9.0.0/24,,")
	if err != nil || len(nets) != 2 || nets[1].String() != "10.9.0.0/24" {
		t.Fatalf("got %v, %v", nets, err)
	}
	if nets, err := ParseAllowed(""); err != nil || nets != nil {
		t.Fatalf("empty: got %v, %v", nets, err)
	}
}

func TestParseAllowedRefuses(t *testing.T) {
	for _, bad := range []string{"192.168.86.20", "lan", "10.0.0.0/99"} {
		if _, err := ParseAllowed(bad); !errors.Is(err, ErrAllow) {
			t.Errorf("%q: got %v", bad, err)
		}
	}
}

func TestRemoteAllowed(t *testing.T) {
	nets, _ := ParseAllowed("192.168.86.0/24")
	for _, good := range []string{"192.168.86.1:80", "127.0.0.1:1", "[::1]:1"} {
		if !remoteAllowed(nets, good) {
			t.Errorf("%s refused", good)
		}
	}
	for _, bad := range []string{"192.168.87.1:80", "8.8.8.8:53", "192.168.86.1", "", "host:80"} {
		if remoteAllowed(nets, bad) {
			t.Errorf("%s allowed", bad)
		}
	}
}

func TestBearer(t *testing.T) {
	if got := bearer("Bearer abc "); got != "abc" {
		t.Fatalf("got %q", got)
	}
	for _, none := range []string{"", "abc", "Basic abc", "bearer abc", "Bearer"} {
		if got := bearer(none); got != "" {
			t.Errorf("%q gave %q", none, got)
		}
	}
}

func TestRefusalOf(t *testing.T) {
	cases := map[error]int{
		hub.ErrExists: http.StatusConflict,
		fmt.Errorf("wrapped: %w", hub.ErrNotFound): http.StatusNotFound,
		manifest.ErrName:                              http.StatusBadRequest,
		manifest.ErrDigestMismatch:                    http.StatusUnprocessableEntity,
		trust.ErrBadSignature:                         http.StatusForbidden,
		errors.Join(ErrUpload, &http.MaxBytesError{}): http.StatusRequestEntityTooLarge,
		ErrUnauthorized:                               http.StatusUnauthorized,
	}
	for err, want := range cases {
		if got, _ := refusalOf(err); got != want {
			t.Errorf("%v: got %d, want %d", err, got, want)
		}
	}
}

func TestRefusalOfTheUnknownSaysNothing(t *testing.T) {
	status, told := refusalOf(errors.New("open /secret/path: permission denied"))
	if status != http.StatusInternalServerError || told != errInternal {
		t.Fatalf("got %d, %v", status, told)
	}
}

func formOf(fields []field) map[string]string {
	form := map[string]string{}
	for _, f := range fields {
		form[f.name] = f.value
	}
	return form
}

func TestSubmissionOf(t *testing.T) {
	got, err := submissionOf(formOf(goodFields()))
	if err != nil || got.Manifest.Target != "riscv64" || got.Manifest.Size != 5 || len(got.Signature) != 64 {
		t.Fatalf("got %+v, %v", got, err)
	}
}

func TestSubmissionOfRefuses(t *testing.T) {
	noSize := formOf(goodFields())
	noSize[proto.FieldSize] = "1e3"
	if _, err := submissionOf(noSize); !errors.Is(err, manifest.ErrSize) {
		t.Errorf("size: got %v", err)
	}
	noSignature := formOf(goodFields())
	delete(noSignature, proto.FieldSignature)
	if _, err := submissionOf(noSignature); !errors.Is(err, keys.ErrSignatureFormat) {
		t.Errorf("signature: got %v", err)
	}
}

func TestHumanSize(t *testing.T) {
	cases := map[int64]string{0: "0 B", 1023: "1023 B", 1024: "1.0 KiB", 1536: "1.5 KiB", 64 << 20: "64.0 MiB", 3 << 30: "3.0 GiB", 1 << 50: "1024.0 TiB"}
	for n, want := range cases {
		if got := humanSize(n); got != want {
			t.Errorf("%d: got %q, want %q", n, got, want)
		}
	}
}

func TestDay(t *testing.T) {
	if got := day(1798000000); got != "2026-12-23" {
		t.Fatalf("got %q", got)
	}
	if got := day(0); got != "1970-01-01" {
		t.Fatalf("got %q", got)
	}
}

func TestIndexRows(t *testing.T) {
	rows := indexRows(sampleService().index)
	if len(rows) != 1 || rows[0].Name != "editor" || rows[0].Version != "1.1.5" || rows[0].Size != "18 B" {
		t.Fatalf("rows: %+v", rows)
	}
	empty := proto.Index{Programs: []proto.Program{{Name: "ghost"}}}
	if rows := indexRows(empty); len(rows) != 0 {
		t.Fatalf("a program with no release is listed: %+v", rows)
	}
}

func TestReleaseRows(t *testing.T) {
	rows := releaseRows(sampleService().index.Programs[0])
	if len(rows) != 1 || rows[0].Download != "/dl/editor/1.1.5/riscv64" || rows[0].Date != "2026-12-23" {
		t.Fatalf("rows: %+v", rows)
	}
	if rows := releaseRows(proto.Program{}); len(rows) != 0 {
		t.Fatalf("rows of nothing: %+v", rows)
	}
}

func BenchmarkParseAllowed(b *testing.B) {
	for b.Loop() {
		_, _ = ParseAllowed("192.168.86.0/24,10.9.0.0/24")
	}
}

func BenchmarkRemoteAllowed(b *testing.B) {
	_, lan, _ := net.ParseCIDR("192.168.86.0/24")
	nets := []*net.IPNet{lan}
	for b.Loop() {
		remoteAllowed(nets, "192.168.86.20:5000")
	}
}

func BenchmarkBearer(b *testing.B) {
	for b.Loop() {
		bearer("Bearer " + goodToken)
	}
}

func BenchmarkRefusalOf(b *testing.B) {
	for b.Loop() {
		_, _ = refusalOf(ErrUpload)
	}
}

func BenchmarkSubmissionOf(b *testing.B) {
	form := formOf(goodFields())
	for b.Loop() {
		_, _ = submissionOf(form)
	}
}

func BenchmarkHumanSize(b *testing.B) {
	for b.Loop() {
		humanSize(64 << 20)
	}
}

func BenchmarkDay(b *testing.B) {
	for b.Loop() {
		day(1798000000)
	}
}

func BenchmarkIndexRows(b *testing.B) {
	index := sampleService().index
	for b.Loop() {
		indexRows(index)
	}
}

func BenchmarkReleaseRows(b *testing.B) {
	program := sampleService().index.Programs[0]
	for b.Loop() {
		releaseRows(program)
	}
}
