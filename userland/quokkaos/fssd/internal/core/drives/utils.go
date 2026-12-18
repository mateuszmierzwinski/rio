package drives

import "strconv"

// maxDirName bounds a mount directory's name.
const maxDirName = 64

// DriveID is a volume's stable identity: its filesystem UUID when it has
// one (it survives the disk moving to another port), its device name
// otherwise.
func DriveID(v Volume) string {
	if v.UUID != "" {
		return v.UUID
	}
	return "name:" + v.Name
}

// DirName is the directory under the volumes root a volume is mounted at:
// its label (or device name) with anything but letters, digits, '.', '_' and
// '-' replaced by '_'. It is never empty, "." or "..".
func DirName(label, name string) string {
	src := label
	if src == "" {
		src = name
	}
	out := make([]byte, 0, len(src))
	for i := 0; i < len(src) && len(out) < maxDirName; i++ {
		out = append(out, dirByte(src[i]))
	}
	s := string(out)
	if s == "" || s == "." || s == ".." {
		return "volume"
	}
	return s
}

// dirByte is c when it may appear in a directory name, '_' otherwise.
func dirByte(c byte) byte {
	if c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '.' || c == '_' || c == '-' {
		return c
	}
	return '_'
}

// UniqueDir is base, or base-2, base-3, ... — the first not in taken.
func UniqueDir(base string, taken map[string]bool) string {
	if !taken[base] {
		return base
	}
	for i := 2; ; i++ {
		c := base + "-" + strconv.Itoa(i)
		if !taken[c] {
			return c
		}
	}
}

// Mountable reports whether fssd can mount a filesystem type.
func Mountable(fstype string) bool {
	return fstype == FSTypeXFS || fstype == FSTypeVFAT
}
