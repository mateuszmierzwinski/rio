package sharecfg

import (
	"sort"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// maxShareName bounds a share's name (S3's bucket limit is 63).
const maxShareName = 63

// ValidShareName reports whether name matches ^[A-Za-z0-9][A-Za-z0-9_.-]{0,62}$
// and is not "." or "..": a valid directory name everywhere and, in
// lowercase, a valid S3 bucket name.
func ValidShareName(name string) bool {
	if name == "" || len(name) > maxShareName || !alnum(name[0]) {
		return false
	}
	for i := 1; i < len(name); i++ {
		c := name[i]
		if !alnum(c) && c != '_' && c != '.' && c != '-' {
			return false
		}
	}
	return true
}

// alnum reports whether c is an ASCII letter or digit.
func alnum(c byte) bool {
	return c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9'
}

// NormalizeProtocols checks a protocol list and returns it sorted and
// without repeats.
func NormalizeProtocols(in []shares.Protocol) ([]shares.Protocol, error) {
	if len(in) > config.MaxProtocolsPerShare() {
		return nil, ErrUnknownProtocol
	}
	seen := map[shares.Protocol]bool{}
	out := make([]shares.Protocol, 0, len(in))
	for _, p := range in {
		if !config.KnownProtocol(p) {
			return nil, ErrUnknownProtocol
		}
		if !seen[p] {
			seen[p] = true
			out = append(out, p)
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i] < out[j] })
	return out, nil
}

// CapPerm is a grant limited by the drive: a read-only mount allows reading.
func CapPerm(p fsys.Perm, driveReadOnly bool) fsys.Perm {
	if driveReadOnly && p > fsys.PermRead {
		return fsys.PermRead
	}
	return p
}

// JoinDir is a share's directory: the mount point, then its cleaned path.
func JoinDir(mount, clean string) string {
	if clean == "" {
		return mount
	}
	if mount == "/" {
		return "/" + clean
	}
	return mount + "/" + clean
}

// ProtocolOn reports whether a protocol is enabled globally. HTTP is the
// panel itself, always on.
func ProtocolOn(doc *config.Document, p shares.Protocol) bool {
	if p == shares.HTTP {
		return true
	}
	return doc.Protocols[p].Enabled
}

// Overlaps reports whether two cleaned paths on one drive are the same
// directory or one lies inside the other ("" is the drive's top, which
// holds everything). Overlapping shares are refused: a copy from one into
// the other (WebDAV COPY, an S3 copy) could feed on itself.
func Overlaps(a, b string) bool {
	if a == "" || b == "" || a == b {
		return true
	}
	return strings.HasPrefix(a, b+"/") || strings.HasPrefix(b, a+"/")
}

// overlapsAnother reports whether sh's directory overlaps any share except
// the one at index skip (-1 for none).
func overlapsAnother(doc *config.Document, sh config.Share, skip int) bool {
	for i, o := range doc.Shares {
		if i != skip && o.Drive == sh.Drive && Overlaps(o.Path, sh.Path) {
			return true
		}
	}
	return false
}
