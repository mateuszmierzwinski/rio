package drives

import (
	"strings"
	"testing"
)

func TestDriveID(t *testing.T) {
	if DriveID(Volume{Name: "a", UUID: "u"}) != "u" || DriveID(Volume{Name: "a"}) != "name:a" {
		t.Fatal("DriveID")
	}
}

func TestDirName(t *testing.T) {
	cases := map[[2]string]string{
		{"My Disk", "sda1"}:  "My_Disk",
		{"", "nvme0n1p1"}:    "nvme0n1p1",
		{"../etc", "x"}:      ".._etc",
		{"..", "x"}:          "volume",
		{"", ""}:             "volume",
		{"ZAŻÓŁĆ", "x"}:      "ZA________",
		{"a/b\x00c", "x"}:    "a_b_c",
		{".", "x"}:           "volume",
		{"ok.label-1_", "x"}: "ok.label-1_",
	}
	for in, want := range cases {
		if got := DirName(in[0], in[1]); got != want {
			t.Errorf("DirName(%q,%q) = %q; want %q", in[0], in[1], got, want)
		}
	}
	if len(DirName(strings.Repeat("x", 200), "")) != maxDirName {
		t.Fatal("not bounded")
	}
}

func TestUniqueDir(t *testing.T) {
	if UniqueDir("a", nil) != "a" || UniqueDir("a", map[string]bool{"a": true, "a-2": true}) != "a-3" {
		t.Fatal("UniqueDir")
	}
}

func TestMountableAndDirByte(t *testing.T) {
	if !Mountable("xfs") || !Mountable("vfat") || Mountable("unknown") || Mountable("ext4") {
		t.Fatal("Mountable")
	}
	if dirByte('/') != '_' || dirByte('a') != 'a' {
		t.Fatal("dirByte")
	}
}

func BenchmarkDriveID(b *testing.B) {
	for b.Loop() {
		_ = DriveID(Volume{Name: "nvme0n1p1"})
	}
}

func BenchmarkDirName(b *testing.B) {
	for b.Loop() {
		_ = DirName("My Data Disk", "nvme0n1p1")
	}
}

func BenchmarkDirByte(b *testing.B) {
	for b.Loop() {
		_ = dirByte(' ')
	}
}

func BenchmarkUniqueDir(b *testing.B) {
	taken := map[string]bool{"DATA": true, "DATA-2": true}
	for b.Loop() {
		_ = UniqueDir("DATA", taken)
	}
}

func BenchmarkMountable(b *testing.B) {
	for b.Loop() {
		_ = Mountable("xfs")
	}
}
