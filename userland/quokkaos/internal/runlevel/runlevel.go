package runlevel

import (
	"path"
	"strings"
)

// Order is the four runlevels, in the order they are started.
//
// Fixed rather than discovered: the order is a property of the system, and a
// directory appearing under /etc/runlevels must not be able to insert itself
// into the boot sequence.
var Order = []string{"sysinit", "boot", "default", "shutdown"}

// Root is where the trees live, as a value so a test can work in a
// temporary directory without the production paths being variables anyone
// can reassign at runtime.
type Root struct {
	InitD     string
	ConfD     string
	Runlevels string
}

// Default is the production layout.
func Default() Root {
	return Root{InitD: "/etc/init.d", ConfD: "/etc/conf.d", Runlevels: "/etc/runlevels"}
}

// Name is a service's name split into its base and its instance.
//
// `net.eth0` is instance `eth0` of `net` — OpenRC's reading, the instance
// after the first dot — which is the whole of the instance mechanism: one
// script, one symlink per instance, and the instance visible to the script
// as RC_INSTANCE.
type Name struct {
	Base     string
	Instance string
	Full     string
}

// ServicePath is where a service's own file lives.
func (r Root) ServicePath(full string) string { return path.Join(r.InitD, full) }

// ConfPath is the conf.d file paired with a service.
//
// **Paired by name, implicitly.** An instance gets its own conf.d file —
// `net.eth0` — beside the base service's, because the whole point of an
// instance is that its configuration differs (openrc-run reads both).
func (r Root) ConfPath(full string) string { return path.Join(r.ConfD, full) }

// LevelPath is the enabling symlink for a service in a runlevel.
func (r Root) LevelPath(level, full string) string {
	return path.Join(r.Runlevels, level, full)
}

// MaskPath is the marker that forbids a service entirely.
//
// A plain marker, never read: masking is the absence of configuration, not a
// kind of it.
func (r Root) MaskPath(full string) string { return path.Join(r.Runlevels, "masked", full) }

// Masked is every masked service name.
//
// A missing directory is not an error: a system with nothing masked is the
// normal case, and refusing to boot over it would be absurd.
func Masked(files Files, r Root) map[string]bool {
	out := map[string]bool{}
	names, err := files.List(path.Join(r.Runlevels, "masked"))
	if err != nil {
		return out
	}
	for _, name := range names {
		out[name] = true
	}
	return out
}

// Name reads a service name from a file name in init.d or a runlevel: the
// script's name, instance after the first dot (OpenRC's net.eth0). Dot files,
// names that could step out of a directory and leftover `.toml` service files
// of the old format are not services.
func (r Root) Name(filename string) (Name, bool) {
	if strings.HasSuffix(filename, ".toml") || !ValidName(filename) {
		return Name{}, false
	}
	base, instance, _ := strings.Cut(filename, ".")
	return Name{Base: base, Instance: instance, Full: filename}, true
}

// ValidName is openrc.ValidName, repeated so this package stays
// free of the shell: letters, digits and . _ + -, not starting with . or -.
func ValidName(s string) bool {
	if s == "" || s[0] == '.' || s[0] == '-' || len(s) > 128 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !nameByte(c) {
			return false
		}
	}
	return true
}

// Known reports whether level is one of the runlevels.
func Known(level string) bool {
	for _, l := range Order {
		if l == level {
			return true
		}
	}
	return false
}

// HasScripts reports whether init.d holds any OpenRC script.
func HasScripts(files Files, r Root) bool {
	names, _ := Discover(files, r)
	return len(names) > 0
}

// nameByte reports whether c may appear in a service name.
func nameByte(c byte) bool {
	return c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || strings.IndexByte("._+-", c) >= 0
}
