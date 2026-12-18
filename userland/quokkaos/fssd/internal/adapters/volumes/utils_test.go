package volumes

import (
	"errors"
	"strings"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
)

const sampleVolumes = `mmcblk1p1 vfat BOOT 1A2B-3C4D 536870912 /boot rw,boot
mmcblk1p2 xfs ROOT 0d3f5c1e-aaaa 31104958464 / rw,root
nvme0n1p1 xfs My\040Data 9e1c-bbbb 512105932800 - -
sda1 - - - 1000 /volumes/USB\040Stick ro
garbage line
../etc xfs X - 1 - -
sdb1 vfat X - -5 - -
`

func TestParseVolumes(t *testing.T) {
	v := ParseVolumes(sampleVolumes)
	if len(v) != 4 {
		t.Fatalf("%d volumes: %+v", len(v), v)
	}
	if !v[0].Boot || !v[1].Root || v[1].MountPoint != "/" || v[1].Bytes != 31104958464 {
		t.Fatalf("flags: %+v", v[:2])
	}
	if v[2].Label != "My Data" || v[2].MountPoint != "" || v[2].UUID != "9e1c-bbbb" {
		t.Fatalf("unescape/dash: %+v", v[2])
	}
	if v[3].FSType != drives.FSTypeUnknown || v[3].Label != "" || !v[3].ReadOnly || v[3].MountPoint != "/volumes/USB Stick" {
		t.Fatalf("%+v", v[3])
	}
}

func TestParseVolumesBounded(t *testing.T) {
	if n := len(ParseVolumes(strings.Repeat("sda1 xfs - - 1 - -\n", maxLines+100))); n != maxLines {
		t.Fatalf("%d", n)
	}
}

func TestUnescape(t *testing.T) {
	cases := map[string]string{
		`a\040b`: "a b",
		`a\134b`: `a\b`,
		`\011x`:  "\tx",
		`bad\9`:  `bad\9`,
		`end\04`: `end\04`,
		`\777`:   `\777`,
		"plain":  "plain",
	}
	for in, want := range cases {
		if got := Unescape(in); got != want {
			t.Errorf("Unescape(%q) = %q; want %q", in, got, want)
		}
	}
}

const sampleMountinfo = `22 1 259:2 / / rw,relatime shared:1 - btrfs /dev/nvme0n1p2 rw
23 22 259:2 /home /home rw,relatime shared:2 - btrfs /dev/nvme0n1p2 rw
24 22 0:5 / /proc rw - proc proc rw
25 22 259:1 / /boot/efi ro,relatime - vfat /dev/nvme0n1p1 rw
26 22 8:1 / /mnt/My\040Disk rw - ext4 /dev/sda1 rw
short line
`

func TestParseMountinfo(t *testing.T) {
	v := ParseMountinfo(sampleMountinfo)
	if len(v) != 3 {
		t.Fatalf("%+v", v)
	}
	if v[0].Name != "nvme0n1p2" || v[0].MountPoint != "/" || !v[0].Root {
		t.Fatalf("%+v", v[0])
	}
	if !v[1].ReadOnly || v[2].MountPoint != "/mnt/My Disk" {
		t.Fatalf("%+v", v[1:])
	}
}

func TestHelpers(t *testing.T) {
	if !validDeviceName("nvme0n1p1") || validDeviceName("../sda") || validDeviceName("") || validDeviceName("SDA") {
		t.Fatal("validDeviceName")
	}
	if dash("-") != "" || dash("x") != "x" {
		t.Fatal("dash")
	}
	if !isOctal("040") || isOctal("400") || isOctal("08a") {
		t.Fatal("isOctal")
	}
	if indexOf([]string{"a", "-"}, "-") != 1 || indexOf(nil, "-") != -1 {
		t.Fatal("indexOf")
	}
	if !hasOption("rw,ro", "ro") || hasOption("rw", "ro") {
		t.Fatal("hasOption")
	}
	var v drives.Volume
	applyFlags(&v, "ro,boot,root,zzz")
	if !v.ReadOnly || !v.Boot || !v.Root {
		t.Fatal("applyFlags")
	}
}

func TestErrorMapping(t *testing.T) {
	if MapMountErr(nil) != nil || !errors.Is(MapMountErr(syscall.EPERM), drives.ErrPermission) ||
		!errors.Is(MapMountErr(syscall.EBUSY), drives.ErrMounted) || !errors.Is(MapMountErr(syscall.ENODEV), drives.ErrMountFailed) {
		t.Fatal("MapMountErr")
	}
	if MapUnmountErr(nil) != nil || !errors.Is(MapUnmountErr(syscall.EBUSY), drives.ErrBusy) ||
		!errors.Is(MapUnmountErr(syscall.EINVAL), drives.ErrNotMounted) ||
		!errors.Is(MapUnmountErr(syscall.EACCES), drives.ErrPermission) || !errors.Is(MapUnmountErr(syscall.EIO), drives.ErrUnmount) {
		t.Fatal("MapUnmountErr")
	}
}

func FuzzParseVolumeLine(f *testing.F) {
	for _, l := range strings.Split(sampleVolumes, "\n") {
		f.Add(l)
	}
	f.Fuzz(func(t *testing.T, line string) {
		v, ok := ParseVolumeLine(line)
		if ok && (!validDeviceName(v.Name) || v.Bytes < 0) {
			t.Fatalf("accepted %q as %+v", line, v)
		}
	})
}

func FuzzParseMountinfoLine(f *testing.F) {
	for _, l := range strings.Split(sampleMountinfo, "\n") {
		f.Add(l)
	}
	f.Fuzz(func(t *testing.T, line string) {
		_, _ = ParseMountinfoLine(line)
	})
}

func BenchmarkParseVolumes(b *testing.B) {
	for b.Loop() {
		_ = ParseVolumes(sampleVolumes)
	}
}

func BenchmarkParseVolumeLine(b *testing.B) {
	for b.Loop() {
		_, _ = ParseVolumeLine(`nvme0n1p1 xfs My\040Data 9e1c-bbbb 512105932800 - -`)
	}
}

func BenchmarkApplyFlags(b *testing.B) {
	var v drives.Volume
	for b.Loop() {
		applyFlags(&v, "rw,root")
	}
}

func BenchmarkDash(b *testing.B) {
	for b.Loop() {
		_ = dash("-")
	}
}

func BenchmarkValidDeviceName(b *testing.B) {
	for b.Loop() {
		_ = validDeviceName("nvme0n1p1")
	}
}

func BenchmarkUnescape(b *testing.B) {
	for b.Loop() {
		_ = Unescape(`/volumes/My\040Data\040Disk`)
	}
}

func BenchmarkIsOctal(b *testing.B) {
	for b.Loop() {
		_ = isOctal("040")
	}
}

func BenchmarkParseMountinfo(b *testing.B) {
	for b.Loop() {
		_ = ParseMountinfo(sampleMountinfo)
	}
}

func BenchmarkParseMountinfoLine(b *testing.B) {
	for b.Loop() {
		_, _ = ParseMountinfoLine("26 22 8:1 / /mnt/disk rw - ext4 /dev/sda1 rw")
	}
}

func BenchmarkIndexOf(b *testing.B) {
	f := strings.Fields("26 22 8:1 / /mnt/disk rw shared:1 - ext4 /dev/sda1 rw")
	for b.Loop() {
		_ = indexOf(f, "-")
	}
}

func BenchmarkHasOption(b *testing.B) {
	for b.Loop() {
		_ = hasOption("rw,relatime,ro", "ro")
	}
}

func BenchmarkMapMountErr(b *testing.B) {
	for b.Loop() {
		_ = MapMountErr(syscall.EPERM)
	}
}

func BenchmarkMapUnmountErr(b *testing.B) {
	for b.Loop() {
		_ = MapUnmountErr(syscall.EBUSY)
	}
}

func TestIsBootMount(t *testing.T) {
	for mp, want := range map[string]bool{"/boot": true, "/boot/efi": true, "/bootstrap": false, "/": false} {
		if isBootMount(mp) != want {
			t.Errorf("%s: want %v", mp, want)
		}
	}
	v, ok := ParseMountinfoLine("36 1 259:1 / /boot/efi rw,relatime - vfat /dev/nvme1n1p1 rw")
	if !ok || !v.Boot {
		t.Fatalf("efi not boot: %+v", v)
	}
}

func BenchmarkIsBootMount(b *testing.B) {
	for b.Loop() {
		_ = isBootMount("/boot/efi")
	}
}
