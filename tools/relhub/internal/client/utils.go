// SPDX-License-Identifier: MIT

package client

import (
	"cmp"
	"slices"
	"strings"
	"unicode"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// maxShown is the longest hub-supplied text printed on a terminal.
const maxShown = 200

// Printable makes text from the hub safe to print: anything that is not a
// printable character becomes '?', so a hub cannot send terminal escapes
// through a description, and over-long text is cut.
func Printable(text string) string {
	clean := strings.Map(func(r rune) rune {
		if unicode.IsPrint(r) {
			return r
		}
		return '?'
	}, strings.ToValidUTF8(text, "?"))
	if runes := []rune(clean); len(runes) > maxShown {
		return string(runes[:maxShown])
	}
	return clean
}

// Pick is the newest release of name for target in a hub's index. The index
// is not trusted: every release listed under the name must say that name
// itself, and the one picked must be a valid manifest. The signature is the
// caller's to check next.
func Pick(index proto.Index, name, target string) (proto.Release, error) {
	for _, program := range index.Programs {
		if program.Name != name {
			continue
		}
		for _, release := range program.Releases {
			if release.Name != name {
				return proto.Release{}, ErrForeignRelease
			}
		}
		return newestValid(program.Releases, target)
	}
	return proto.Release{}, ErrNoRelease
}

// newestValid is the newest release for target, refused when its manifest
// is outside the grammar.
func newestValid(releases []proto.Release, target string) (proto.Release, error) {
	release, found := proto.Newest(releases, target)
	if !found {
		return proto.Release{}, ErrNoRelease
	}
	if err := manifest.Validate(release.Manifest); err != nil {
		return proto.Release{}, err
	}
	return release, nil
}

// Rows joins what the hub offers this target with what is installed, by
// name. Programs the hub names outside the grammar are left out, and every
// text of the hub's is made printable.
func Rows(index proto.Index, installed map[string]string, target string) []Row {
	rows := map[string]Row{}
	for name, version := range installed {
		rows[name] = Row{Name: name, Installed: version}
	}
	for _, program := range index.Programs {
		release, found := proto.Newest(program.Releases, target)
		if !found || !manifest.ValidName(program.Name) {
			continue
		}
		row := rows[program.Name]
		row.Name, row.Available, row.Description = program.Name, release.Version, Printable(release.Description)
		rows[program.Name] = row
	}
	return sortedRows(rows)
}

// sortedRows is the rows by name.
func sortedRows(rows map[string]Row) []Row {
	sorted := make([]Row, 0, len(rows))
	for _, row := range rows {
		sorted = append(sorted, row)
	}
	slices.SortFunc(sorted, func(a, b Row) int { return cmp.Compare(a.Name, b.Name) })
	return sorted
}
