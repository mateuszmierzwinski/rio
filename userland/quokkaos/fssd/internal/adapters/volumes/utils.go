package volumes

import (
	"errors"
	"strconv"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
)

// volumesFields is the field count of a /proc/volumes line.
const volumesFields = 7

// maxLines bounds how much of a system file is believed (a runaway file
// must not make fssd allocate without end).
const maxLines = 4096

// hostFSTypes are the filesystems a development host's mounts are listed
// for; pseudo filesystems (proc, cgroup, overlay ...) are left out.
var hostFSTypes = map[string]bool{
	"ext4": true, "ext3": true, "xfs": true, "btrfs": true, "vfat": true,
	"exfat": true, "ntfs3": true, "f2fs": true,
}

// ParseVolumes reads minikern's /proc/volumes: one volume per line,
// "<name> <fstype> <label> <uuid> <bytes> <mountpoint> <flags>". A malformed
// line is skipped rather than failing the whole list.
func ParseVolumes(data string) []drives.Volume {
	var out []drives.Volume
	for i, line := range strings.Split(data, "\n") {
		if i >= maxLines {
			break
		}
		if v, ok := ParseVolumeLine(line); ok {
			out = append(out, v)
		}
	}
	return out
}

// ParseVolumeLine is one /proc/volumes line; '-' is an empty field and
// octal escapes (\040 for a space) are decoded in the label and mount point.
func ParseVolumeLine(line string) (drives.Volume, bool) {
	f := strings.Fields(line)
	if len(f) != volumesFields || !validDeviceName(f[0]) {
		return drives.Volume{}, false
	}
	size, err := strconv.ParseInt(f[4], 10, 64)
	if err != nil || size < 0 {
		return drives.Volume{}, false
	}
	v := drives.Volume{
		Name: f[0], FSType: dash(f[1]), Label: Unescape(dash(f[2])), UUID: dash(f[3]),
		Bytes: size, MountPoint: Unescape(dash(f[5])),
	}
	applyFlags(&v, dash(f[6]))
	if v.FSType == "" {
		v.FSType = drives.FSTypeUnknown
	}
	return v, true
}

// applyFlags sets ReadOnly, Boot and Root from a comma list.
func applyFlags(v *drives.Volume, flags string) {
	for _, fl := range strings.Split(flags, ",") {
		switch fl {
		case "ro":
			v.ReadOnly = true
		case "boot":
			v.Boot = true
		case "root":
			v.Root = true
		}
	}
}

// dash is a field with '-' meaning empty.
func dash(s string) string {
	if s == "-" {
		return ""
	}
	return s
}

// deviceNameChars is everything a kernel device name may contain.
const deviceNameChars = "abcdefghijklmnopqrstuvwxyz0123456789"

// validDeviceName reports whether a kernel device name is safe to put
// after "/dev/": no separator, no dot-dot, nothing but [a-z0-9].
func validDeviceName(n string) bool {
	if n == "" || len(n) > 32 {
		return false
	}
	return strings.Trim(n, deviceNameChars) == ""
}

// Unescape decodes the octal escapes /proc writes for space, tab, newline
// and backslash ("\040" is a space). A malformed escape is kept as written.
func Unescape(s string) string {
	if !strings.Contains(s, `\`) {
		return s
	}
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] == '\\' && i+3 < len(s) && isOctal(s[i+1:i+4]) {
			n, _ := strconv.ParseUint(s[i+1:i+4], 8, 8)
			b.WriteByte(byte(n))
			i += 3
			continue
		}
		b.WriteByte(s[i])
	}
	return b.String()
}

// isOctal reports whether s is three octal digits no greater than 377.
func isOctal(s string) bool {
	if len(s) != 3 || s[0] < '0' || s[0] > '3' {
		return false
	}
	return s[1] >= '0' && s[1] <= '7' && s[2] >= '0' && s[2] <= '7'
}

// ParseMountinfo lists a development host's real mounts from
// /proc/self/mountinfo: block devices with a disk filesystem, one entry per
// device (its shortest mount point — a btrfs subvolume mounted twice is one
// drive). Sizes are filled in by the caller.
func ParseMountinfo(data string) []drives.Volume {
	byDev := map[string]drives.Volume{}
	var order []string
	for i, line := range strings.Split(data, "\n") {
		if i >= maxLines {
			break
		}
		v, ok := ParseMountinfoLine(line)
		if !ok {
			continue
		}
		old, seen := byDev[v.Name]
		if !seen {
			order = append(order, v.Name)
		}
		if !seen || len(v.MountPoint) < len(old.MountPoint) {
			byDev[v.Name] = v
		}
	}
	out := make([]drives.Volume, 0, len(order))
	for _, n := range order {
		out = append(out, byDev[n])
	}
	return out
}

// ParseMountinfoLine is one mountinfo line:
// "id parent maj:min root mountpoint options [optional...] - fstype source superoptions".
func ParseMountinfoLine(line string) (drives.Volume, bool) {
	f := strings.Fields(line)
	sep := indexOf(f, "-")
	if sep < 6 || sep+2 >= len(f) {
		return drives.Volume{}, false
	}
	fstype, source := f[sep+1], f[sep+2]
	if !hostFSTypes[fstype] || !strings.HasPrefix(source, "/dev/") {
		return drives.Volume{}, false
	}
	mp := Unescape(f[4])
	return drives.Volume{
		Name: strings.TrimPrefix(source, "/dev/"), FSType: fstype, MountPoint: mp,
		ReadOnly: hasOption(f[5], "ro"), Root: mp == "/", Boot: isBootMount(mp),
	}, true
}

// isBootMount reports whether a host mount point is the boot partition or
// below it (/boot, /boot/efi): a host's boot partitions are hidden, as the
// board's are.
func isBootMount(mp string) bool {
	return mp == "/boot" || strings.HasPrefix(mp, "/boot/")
}

// indexOf is the index of s in f, or -1.
func indexOf(f []string, s string) int {
	for i, x := range f {
		if x == s {
			return i
		}
	}
	return -1
}

// hasOption reports whether a comma list holds opt.
func hasOption(list, opt string) bool {
	for _, o := range strings.Split(list, ",") {
		if o == opt {
			return true
		}
	}
	return false
}

// MapMountErr is the drives error for a mount(2) failure.
func MapMountErr(err error) error {
	switch {
	case err == nil:
		return nil
	case errors.Is(err, syscall.EBUSY):
		return drives.ErrMounted
	case errors.Is(err, syscall.EPERM), errors.Is(err, syscall.EACCES):
		return drives.ErrPermission
	default:
		return drives.ErrMountFailed
	}
}

// MapUnmountErr is the drives error for an umount2(2) failure: EBUSY is a
// file still open on the drive.
func MapUnmountErr(err error) error {
	switch {
	case err == nil:
		return nil
	case errors.Is(err, syscall.EBUSY):
		return drives.ErrBusy
	case errors.Is(err, syscall.EPERM), errors.Is(err, syscall.EACCES):
		return drives.ErrPermission
	case errors.Is(err, syscall.EINVAL):
		return drives.ErrNotMounted
	default:
		return drives.ErrUnmount
	}
}
