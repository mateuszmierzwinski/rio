// SPDX-License-Identifier: MIT

// Package version is the one place the three binaries' version comes from.
//
// MAJOR.MINOR.BUILD (CLAUDE.md Rule 28): the series is the repository's,
// from //:version.bzl, and the build is the unix timestamp Bazel stamps a
// `--stamp` build with. Both are set by the linker (x_defs in BUILD), so a
// build that was not stamped says so rather than inventing a number.
package version

import "strings"

// Set by the linker; the defaults are what an unstamped build reports.
var (
	series = "0.0"
	build  = ""
)

// unstamped is the BUILD of a binary that carries no build timestamp.
const unstamped = "0"

// String is the version as -version prints it and the hub's start-up line
// says it. It is never put on the wire: a version tells an anonymous caller
// which known defects apply (Rule 28.3).
func String() string { return versionOf(series, build) }

// versionOf joins a series and a build stamp, with "0" for a stamp that is
// absent or is not a number: an unstamped build leaves the placeholder
// `{BUILD_TIMESTAMP}` in place, and that must not be printed as a version.
func versionOf(series, build string) string {
	if build == "" || strings.Trim(build, "0123456789") != "" {
		build = unstamped
	}
	return series + "." + build
}
