package config

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

func sampleDoc() Document {
	return Normalize(Document{
		Users:  []User{{Name: "admin", Admin: true}, {Name: "bob"}},
		Shares: []Share{{Name: "Media", Drive: "d1", Protocols: []shares.Protocol{shares.HTTP}, Grants: map[string]Access{"bob": AccessRead}}},
		Drives: []DrivePref{{ID: "d1", Automount: true}},
	})
}

func TestNormalizeFillsDefaults(t *testing.T) {
	d := Normalize(Document{Shares: []Share{{Name: "x"}}})
	if d.Version != CurrentVersion || len(d.Protocols) != 4 || d.Shares[0].Grants == nil {
		t.Fatalf("Normalize = %+v", d)
	}
	if d.Protocols[shares.S3].Region != DefaultS3Region || d.Protocols[shares.FTP].PassiveMax != DefaultPassiveMax {
		t.Fatal("defaults missing")
	}
	kept := Normalize(Document{Protocols: map[shares.Protocol]ProtocolConfig{shares.FTP: {Port: 2121}}})
	if kept.Protocols[shares.FTP].Port != 2121 {
		t.Fatal("Normalize replaced an existing setting")
	}
}

func TestCloneIsDeep(t *testing.T) {
	d := sampleDoc()
	c := Clone(d)
	c.Users[0].Name = "x"
	c.Shares[0].Grants["bob"] = AccessWrite
	c.Shares[0].Protocols[0] = shares.FTP
	c.Protocols[shares.FTP] = ProtocolConfig{Port: 1}
	c.Drives[0].Automount = false
	if d.Users[0].Name != "admin" || d.Shares[0].Grants["bob"] != AccessRead ||
		d.Shares[0].Protocols[0] != shares.HTTP || d.Protocols[shares.FTP].Port == 1 || !d.Drives[0].Automount {
		t.Fatal("Clone shares memory with the original")
	}
}

func TestFinders(t *testing.T) {
	d := sampleDoc()
	if FindUser(&d, "bob") != 1 || FindUser(&d, "nobody") != -1 {
		t.Fatal("FindUser")
	}
	if FindShare(&d, "media") != 0 || FindShare(&d, "other") != -1 {
		t.Fatal("FindShare must ignore case")
	}
	if FindDrivePref(&d, "d1") != 0 || FindDrivePref(&d, "d2") != -1 {
		t.Fatal("FindDrivePref")
	}
	if AdminCount(&d) != 1 {
		t.Fatal("AdminCount")
	}
}

func TestPermAndAccess(t *testing.T) {
	if PermOf(AccessWrite) != fsys.PermWrite || PermOf(AccessRead) != fsys.PermRead || PermOf("root") != fsys.PermNone {
		t.Fatal("PermOf")
	}
	if !ValidAccess(AccessRead) || ValidAccess("admin") {
		t.Fatal("ValidAccess")
	}
}

func TestProtocolHelpers(t *testing.T) {
	s := sampleDoc().Shares[0]
	if !HasProtocol(s, shares.HTTP) || HasProtocol(s, shares.FTP) {
		t.Fatal("HasProtocol")
	}
	if !KnownProtocol(shares.WebDAV) || KnownProtocol("gopher") {
		t.Fatal("KnownProtocol")
	}
	if MaxProtocolsPerShare() < 5 {
		t.Fatal("MaxProtocolsPerShare")
	}
}

func BenchmarkDefaultProtocols(b *testing.B) {
	for b.Loop() {
		_ = DefaultProtocols()
	}
}

func BenchmarkNormalize(b *testing.B) {
	d := sampleDoc()
	for b.Loop() {
		_ = Normalize(d)
	}
}

func BenchmarkClone(b *testing.B) {
	d := sampleDoc()
	for b.Loop() {
		_ = Clone(d)
	}
}

func BenchmarkCloneShare(b *testing.B) {
	s := sampleDoc().Shares[0]
	for b.Loop() {
		_ = CloneShare(s)
	}
}

func BenchmarkFindUser(b *testing.B) {
	d := sampleDoc()
	for b.Loop() {
		_ = FindUser(&d, "bob")
	}
}

func BenchmarkFindShare(b *testing.B) {
	d := sampleDoc()
	for b.Loop() {
		_ = FindShare(&d, "MEDIA")
	}
}

func BenchmarkFindDrivePref(b *testing.B) {
	d := sampleDoc()
	for b.Loop() {
		_ = FindDrivePref(&d, "d1")
	}
}

func BenchmarkAdminCount(b *testing.B) {
	d := sampleDoc()
	for b.Loop() {
		_ = AdminCount(&d)
	}
}

func BenchmarkPermOf(b *testing.B) {
	for b.Loop() {
		_ = PermOf(AccessWrite)
	}
}

func BenchmarkValidAccess(b *testing.B) {
	for b.Loop() {
		_ = ValidAccess(AccessRead)
	}
}

func BenchmarkHasProtocol(b *testing.B) {
	s := sampleDoc().Shares[0]
	for b.Loop() {
		_ = HasProtocol(s, shares.FTP)
	}
}

func BenchmarkKnownProtocol(b *testing.B) {
	for b.Loop() {
		_ = KnownProtocol(shares.S3)
	}
}

func BenchmarkMaxProtocolsPerShare(b *testing.B) {
	for b.Loop() {
		_ = MaxProtocolsPerShare()
	}
}
