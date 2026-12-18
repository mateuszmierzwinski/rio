package sharecfg

import (
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

func TestValidShareName(t *testing.T) {
	for _, ok := range []string{"a", "Media", "my.share-1_x", strings.Repeat("a", 63)} {
		if !ValidShareName(ok) {
			t.Errorf("%q refused", ok)
		}
	}
	for _, bad := range []string{"", ".", "..", "-a", "_a", "a b", "a/b", `a\b`, strings.Repeat("a", 64), "ż"} {
		if ValidShareName(bad) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestNormalizeProtocols(t *testing.T) {
	out, err := NormalizeProtocols([]shares.Protocol{shares.WebDAV, shares.FTP, shares.WebDAV})
	if err != nil || len(out) != 2 || out[0] != shares.FTP {
		t.Fatalf("%v %v", out, err)
	}
	if _, err := NormalizeProtocols([]shares.Protocol{"x"}); !errors.Is(err, ErrUnknownProtocol) {
		t.Fatal("unknown")
	}
	long := make([]shares.Protocol, 20)
	if _, err := NormalizeProtocols(long); !errors.Is(err, ErrUnknownProtocol) {
		t.Fatal("too long")
	}
}

func TestCapPermJoinDirProtocolOn(t *testing.T) {
	if CapPerm(fsys.PermWrite, true) != fsys.PermRead || CapPerm(fsys.PermWrite, false) != fsys.PermWrite || CapPerm(fsys.PermNone, true) != fsys.PermNone {
		t.Fatal("CapPerm")
	}
	if JoinDir("/v/D", "") != "/v/D" || JoinDir("/v/D", "a/b") != "/v/D/a/b" || JoinDir("/", "srv") != "/srv" {
		t.Fatal("JoinDir")
	}
	doc := config.Normalize(config.Document{})
	if !ProtocolOn(&doc, shares.HTTP) || ProtocolOn(&doc, shares.FTP) {
		t.Fatal("ProtocolOn")
	}
	if !alnum('Z') || alnum('-') {
		t.Fatal("alnum")
	}
}

func BenchmarkValidShareName(b *testing.B) {
	for b.Loop() {
		_ = ValidShareName("family-photos.2026")
	}
}

func BenchmarkAlnum(b *testing.B) {
	for b.Loop() {
		_ = alnum('q')
	}
}

func BenchmarkNormalizeProtocols(b *testing.B) {
	in := []shares.Protocol{shares.WebDAV, shares.HTTP, shares.FTP}
	for b.Loop() {
		_, _ = NormalizeProtocols(in)
	}
}

func BenchmarkCapPerm(b *testing.B) {
	for b.Loop() {
		_ = CapPerm(fsys.PermWrite, true)
	}
}

func BenchmarkJoinDir(b *testing.B) {
	for b.Loop() {
		_ = JoinDir("/volumes/DATA", "media/films")
	}
}

func BenchmarkProtocolOn(b *testing.B) {
	doc := config.Normalize(config.Document{})
	for b.Loop() {
		_ = ProtocolOn(&doc, shares.S3)
	}
}

func TestOverlaps(t *testing.T) {
	for _, c := range [][2]string{{"", "a"}, {"a", "a"}, {"a", "a/b"}, {"a/b/c", "a/b"}} {
		if !Overlaps(c[0], c[1]) {
			t.Errorf("%q %q should overlap", c[0], c[1])
		}
	}
	for _, c := range [][2]string{{"a", "ab"}, {"a/b", "a/c"}, {"media", "media2/x"}} {
		if Overlaps(c[0], c[1]) {
			t.Errorf("%q %q should not overlap", c[0], c[1])
		}
	}
}

func BenchmarkOverlaps(b *testing.B) {
	for b.Loop() {
		_ = Overlaps("media/films", "media/films2")
	}
}

func BenchmarkOverlapsAnother(b *testing.B) {
	doc := config.Normalize(config.Document{Shares: []config.Share{{Name: "a", Drive: "d", Path: "x"}, {Name: "b", Drive: "d", Path: "y"}}})
	sh := config.Share{Drive: "d", Path: "z"}
	for b.Loop() {
		_ = overlapsAnother(&doc, sh, -1)
	}
}
