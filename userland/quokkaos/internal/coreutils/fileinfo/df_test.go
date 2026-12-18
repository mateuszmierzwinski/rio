package fileinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// dfBench mounts / (xfs), /proc, /dev (devtmpfs) and /boot (vfat), with
// the root device mounted twice.
func dfBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/proc/mounts", "/dev/mmcblk1p4 / xfs rw 0 0\nproc /proc proc rw 0 0\n"+
		"devtmpfs /dev devtmpfs rw 0 0\n/dev/mmcblk1p3 /boot vfat rw 0 0\n/dev/mmcblk1p4 /mnt\\040x xfs rw 0 0\n", 0o444)
	b.FS.WriteFile("/boot/vmlinuz", "k", 0o644)
	b.FS.Free = 1 << 29
	return b
}

func TestDfListsRealFileSystems(t *testing.T) {
	want := "Filesystem     1K-blocks    Used Available Use% Mounted on\n" +
		"/dev/mmcblk1p4   2097152 1572864    524288  75% /\n" +
		"/dev/mmcblk1p3   2097152 1572864    524288  75% /boot\n"
	expect(t, run(dfBench(), "df"), 0, want)
}

func TestDfAllIncludesPseudoAndDuplicates(t *testing.T) {
	r := run(dfBench(), "df", "-a", "-T")
	want := "Filesystem     Type     1K-blocks    Used Available Use% Mounted on\n" +
		"/dev/mmcblk1p4 xfs        2097152 1572864    524288  75% /\n" +
		"proc           proc       2097152 1572864    524288  75% /proc\n" +
		"devtmpfs       devtmpfs   2097152 1572864    524288  75% /dev\n" +
		"/dev/mmcblk1p3 vfat       2097152 1572864    524288  75% /boot\n" +
		"/dev/mmcblk1p4 xfs        2097152 1572864    524288  75% /mnt x\n"
	expect(t, r, 0, want)
}

func TestDfHumanSiInodesPosix(t *testing.T) {
	b := dfBench()
	expect(t, run(b, "df", "-h", "/boot/vmlinuz"), 0,
		"Filesystem      Size  Used Avail Use% Mounted on\n/dev/mmcblk1p3  2.0G  1.5G  512M  75% /boot\n")
	expect(t, run(b, "df", "-H", "/"), 0,
		"Filesystem      Size  Used Avail Use% Mounted on\n/dev/mmcblk1p4  2.2G  1.7G  537M  75% /\n")
	expect(t, run(b, "df", "-i", "/"), 0,
		"Filesystem     Inodes IUsed IFree IUse% Mounted on\n/dev/mmcblk1p4   1000   100   900   10% /\n")
	expect(t, run(b, "df", "-Pk", "/"), 0,
		"Filesystem     1024-blocks    Used Available Capacity Mounted on\n/dev/mmcblk1p4     2097152 1572864    524288      75% /\n")
}

func TestDfErrors(t *testing.T) {
	b := dfBench()
	r := run(b, "df", "/nope")
	if r.Status != 1 || r.Err != "df: /nope: No such file or directory\ndf: no file systems processed\n" {
		t.Fatalf("%+v", r)
	}
	if r := run(coretest.NewBench(), "df"); r.Status != 1 || r.Err == "" {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "df", "-Q"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
}
