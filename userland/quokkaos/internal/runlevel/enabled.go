package runlevel

import (
	"fmt"
	"path"
	"sort"
)

// Enabled is the services enabled in a runlevel, and the broken links found.
//
// **A broken symlink is reported and skipped, never fatal.** It is the
// ordinary residue of a removed package, and a boot that stopped for one
// would leave a machine down for a reason that is cosmetic. The caller logs
// each one loudly and carries on, which is the required behaviour.
func Enabled(files Files, r Root, level string) (names []string, broken []error) {
	dir := path.Join(r.Runlevels, level)
	entries, err := files.List(dir)
	if err != nil {
		return nil, nil // an absent runlevel is empty, not broken
	}
	sort.Strings(entries)
	for _, entry := range entries {
		name, ok := r.Name(entry)
		if !ok {
			broken = append(broken, fmt.Errorf("%s: not a service file name", path.Join(dir, entry)))
			continue
		}
		if !files.Exists(path.Join(dir, entry)) {
			broken = append(broken, &BrokenLinkError{Path: path.Join(dir, entry),
				Target: targetOf(files, path.Join(dir, entry))})
			continue
		}
		names = append(names, name.Full)
	}
	return names, broken
}

// targetOf is a link's target for the message, or a note that it could not
// be read. Best effort: the point of the message is to tell the admin what
// is dangling, and a target that cannot be read is itself worth saying.
func targetOf(files Files, link string) string {
	target, err := files.ReadLink(link)
	if err != nil {
		return "unreadable"
	}
	return target
}

// Discover is every service file in init.d, with its instance resolved.
//
// Instances are symlinks to their base file, so the same bytes are parsed
// more than once under different names — which is correct: an instance is a
// separate service with separate configuration, not a view of another one.
func Discover(files Files, r Root) (map[string]Name, []error) {
	out := map[string]Name{}
	var broken []error
	entries, err := files.List(r.InitD)
	if err != nil {
		return out, []error{fmt.Errorf("%s: %w", r.InitD, err)}
	}
	sort.Strings(entries)
	for _, entry := range entries {
		name, ok := r.Name(entry)
		if !ok {
			continue // not a service file; init.d may hold other things
		}
		if !files.Exists(path.Join(r.InitD, entry)) {
			broken = append(broken, &BrokenLinkError{Path: path.Join(r.InitD, entry),
				Target: targetOf(files, path.Join(r.InitD, entry))})
			continue
		}
		out[name.Full] = name
	}
	return out, broken
}

// InstanceEnv is the variable an instance's service sees, or nothing.
//
// Returned as a map so a caller merges it like any other layer rather than
// special-casing one variable — and so a base service, which has no
// instance, contributes nothing instead of an empty RC_INSTANCE that a
// script would have to distinguish from an unset one.
func InstanceEnv(n Name) map[string]string {
	if n.Instance == "" {
		return nil
	}
	return map[string]string{"RC_INSTANCE": n.Instance}
}
