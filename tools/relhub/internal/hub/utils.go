// SPDX-License-Identifier: MIT

package hub

import (
	"cmp"
	"slices"
	"unicode"
	"unicode/utf8"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// maxDescription is the longest description, in bytes.
const maxDescription = 200

// ValidDescription reports whether text is one short line: valid UTF-8, no
// control characters (so no line breaks and no terminal escapes).
func ValidDescription(text string) bool {
	if len(text) > maxDescription || !utf8.ValidString(text) {
		return false
	}
	for _, r := range text {
		if unicode.IsControl(r) {
			return false
		}
	}
	return true
}

// Group arranges releases into the index: programs by name, each program's
// releases newest first (and by target within one version).
func Group(releases []proto.Release) proto.Index {
	byName := map[string][]proto.Release{}
	for _, release := range releases {
		byName[release.Name] = append(byName[release.Name], release)
	}
	index := proto.Index{Programs: make([]proto.Program, 0, len(byName))}
	for name, own := range byName {
		slices.SortFunc(own, newestFirst)
		index.Programs = append(index.Programs, proto.Program{Name: name, Releases: own})
	}
	slices.SortFunc(index.Programs, func(a, b proto.Program) int { return cmp.Compare(a.Name, b.Name) })
	return index
}

// newestFirst orders two releases of one program for the index.
func newestFirst(a, b proto.Release) int {
	if order, _ := manifest.Compare(b.Version, a.Version); order != 0 {
		return order
	}
	return cmp.Compare(a.Target, b.Target)
}
