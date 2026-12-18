package shell

import (
	"sort"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/pattern"
)

// globField is a field after pathname expansion: the matching paths,
// sorted, or the field itself when nothing matches (or set -f).
func (s *Shell) globField(f field) []string {
	if !f.glob || s.opts[optNoglob] {
		return []string{f.value}
	}
	matches := s.glob(f.pattern)
	if len(matches) == 0 {
		return []string{f.value}
	}
	return matches
}

// glob expands a pattern against the file system one path component at a
// time. A leading dot is matched only by a pattern that starts with one;
// a trailing slash keeps directories only.
func (s *Shell) glob(pat string) []string {
	dirOnly := strings.HasSuffix(pat, "/")
	paths := []string{""}
	if strings.HasPrefix(pat, "/") {
		paths = []string{"/"}
	}
	comps := splitComponents(pat)
	for i, comp := range comps {
		paths = s.globStep(paths, comp, i < len(comps)-1 || dirOnly)
		if len(paths) == 0 || len(paths) > s.limits.MaxFields {
			return nil
		}
	}
	return s.existing(paths, dirOnly)
}

// globStep extends every path by one component; mustBeDir is set for any
// component but the last.
func (s *Shell) globStep(paths []string, comp string, mustBeDir bool) []string {
	var out []string
	for _, p := range paths {
		if !pattern.HasMeta(comp) {
			out = append(out, joinPath(p, pattern.Unescape(comp)))
			continue
		}
		out = append(out, s.matchDir(p, comp, mustBeDir)...)
	}
	return out
}

// matchDir is the entries of directory p that match comp.
func (s *Shell) matchDir(p, comp string, mustBeDir bool) []string {
	entries, err := s.fs.ReadDir(s.abs(dirOrDot(p)))
	if err != nil {
		return nil
	}
	var out []string
	for _, e := range entries {
		name := e.Name()
		if strings.HasPrefix(name, ".") && !strings.HasPrefix(comp, ".") {
			continue
		}
		if !pattern.Match(comp, name) {
			continue
		}
		if full := joinPath(p, name); !mustBeDir || s.isDir(full) {
			out = append(out, full)
		}
	}
	sort.Strings(out)
	return out
}

// existing keeps the paths that exist (literal components were not
// checked on the way), with a slash after each when dirOnly.
func (s *Shell) existing(paths []string, dirOnly bool) []string {
	var out []string
	for _, p := range paths {
		if _, err := s.fs.Lstat(s.abs(p)); err != nil {
			continue
		}
		if dirOnly {
			p += "/"
		}
		out = append(out, p)
	}
	return out
}

// isDir reports whether p (following links) is a directory.
func (s *Shell) isDir(p string) bool {
	fi, err := s.fs.Stat(s.abs(p))
	return err == nil && fi.IsDir()
}

// splitComponents are a pattern's non-empty path components.
func splitComponents(pat string) []string {
	var out []string
	for _, c := range strings.Split(pat, "/") {
		if c != "" {
			out = append(out, c)
		}
	}
	return out
}

// joinPath appends a component to a path being built ("" is relative).
func joinPath(p, name string) string {
	switch {
	case p == "":
		return name
	case strings.HasSuffix(p, "/"):
		return p + name
	}
	return p + "/" + name
}

// dirOrDot is "." for the empty, relative start.
func dirOrDot(p string) string {
	if p == "" {
		return "."
	}
	return p
}
