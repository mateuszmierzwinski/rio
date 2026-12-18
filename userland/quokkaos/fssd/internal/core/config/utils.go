package config

import (
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Default ports (fssd/CLAUDE.md) and the FTP passive range.
const (
	DefaultFTPPort       = 21
	DefaultPassiveMin    = 50000
	DefaultPassiveMax    = 50099
	DefaultTFTPPort      = 69
	DefaultS3Port        = 9000
	DefaultWebDAVPort    = 8071
	DefaultS3Region      = "us-east-1"
	maxProtocolsPerShare = 8
)

// Supervised is every protocol the supervisor runs, in display order. HTTP
// is not one: it is the panel, always on.
var Supervised = []shares.Protocol{shares.FTP, shares.TFTP, shares.S3, shares.WebDAV}

// DefaultProtocols is the settings of a fresh install: every protocol off,
// on its standard port.
func DefaultProtocols() map[shares.Protocol]ProtocolConfig {
	return map[shares.Protocol]ProtocolConfig{
		shares.FTP:    {Port: DefaultFTPPort, PassiveMin: DefaultPassiveMin, PassiveMax: DefaultPassiveMax},
		shares.TFTP:   {Port: DefaultTFTPPort},
		shares.S3:     {Port: DefaultS3Port, Region: DefaultS3Region},
		shares.WebDAV: {Port: DefaultWebDAVPort},
	}
}

// Normalize fills what an older or hand-edited file leaves out, so every
// reader can rely on non-nil maps and a setting for every protocol.
func Normalize(doc Document) Document {
	if doc.Version == 0 {
		doc.Version = CurrentVersion
	}
	if doc.Protocols == nil {
		doc.Protocols = map[shares.Protocol]ProtocolConfig{}
	}
	for p, def := range DefaultProtocols() {
		if _, ok := doc.Protocols[p]; !ok {
			doc.Protocols[p] = def
		}
	}
	for i := range doc.Shares {
		if doc.Shares[i].Grants == nil {
			doc.Shares[i].Grants = map[string]Access{}
		}
	}
	return doc
}

// Clone is a deep copy of a document: no slice or map is shared with doc.
func Clone(doc Document) Document {
	out := doc
	out.Users = append([]User(nil), doc.Users...)
	out.Drives = append([]DrivePref(nil), doc.Drives...)
	out.Protocols = make(map[shares.Protocol]ProtocolConfig, len(doc.Protocols))
	for k, v := range doc.Protocols {
		out.Protocols[k] = v
	}
	out.Shares = make([]Share, len(doc.Shares))
	for i, s := range doc.Shares {
		out.Shares[i] = CloneShare(s)
	}
	return out
}

// CloneShare is a deep copy of one share.
func CloneShare(s Share) Share {
	out := s
	out.Protocols = append([]shares.Protocol(nil), s.Protocols...)
	out.Grants = make(map[string]Access, len(s.Grants))
	for k, v := range s.Grants {
		out.Grants[k] = v
	}
	return out
}

// FindUser is the index of the user called name, or -1.
func FindUser(doc *Document, name string) int {
	for i := range doc.Users {
		if doc.Users[i].Name == name {
			return i
		}
	}
	return -1
}

// FindShare is the index of the share called name, or -1. Share names are
// matched regardless of case: two shares differing only in case would be
// one bucket to an S3 client and one folder to a Windows one.
func FindShare(doc *Document, name string) int {
	for i := range doc.Shares {
		if strings.EqualFold(doc.Shares[i].Name, name) {
			return i
		}
	}
	return -1
}

// FindDrivePref is the index of a drive's remembered settings, or -1.
func FindDrivePref(doc *Document, id string) int {
	for i := range doc.Drives {
		if doc.Drives[i].ID == id {
			return i
		}
	}
	return -1
}

// AdminCount is how many users are administrators.
func AdminCount(doc *Document) int {
	n := 0
	for _, u := range doc.Users {
		if u.Admin {
			n++
		}
	}
	return n
}

// PermOf is the fsys permission a grant gives; an unknown value gives none.
func PermOf(a Access) fsys.Perm {
	switch a {
	case AccessWrite:
		return fsys.PermWrite
	case AccessRead:
		return fsys.PermRead
	default:
		return fsys.PermNone
	}
}

// ValidAccess reports whether a is a grant the file may hold.
func ValidAccess(a Access) bool {
	return a == AccessRead || a == AccessWrite
}

// HasProtocol reports whether a share is offered over p.
func HasProtocol(s Share, p shares.Protocol) bool {
	for _, q := range s.Protocols {
		if q == p {
			return true
		}
	}
	return false
}

// KnownProtocol reports whether p is one fssd serves.
func KnownProtocol(p shares.Protocol) bool {
	switch p {
	case shares.HTTP, shares.FTP, shares.TFTP, shares.S3, shares.WebDAV:
		return true
	default:
		return false
	}
}

// MaxProtocolsPerShare bounds a share's protocol list as it is read from a
// request (there are five; a longer list is a malformed request).
func MaxProtocolsPerShare() int { return maxProtocolsPerShare }
