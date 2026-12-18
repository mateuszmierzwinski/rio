// Package version is the one place either binary's version comes from.
//
// MAJOR.MINOR.BUILD (CLAUDE.md Rule 28): the series is the monorepo's,
// from //:version.bzl, and the build is the unix timestamp Bazel stamps a
// `--stamp` build with. Both are set by the linker (x_defs in BUILD), so a
// build that was not stamped — or was not made by Bazel — says so rather
// than inventing a number.
//
// It is a package shared by the console and the daemon because a second
// copy of a version is the defect Rule 28.2 exists to prevent.
package version

import "strings"

// Set by the linker; the defaults are what an unstamped build reports.
var (
	series = "0.0"
	build  = ""
)

// unstamped is the BUILD of a binary that carries no build timestamp.
const unstamped = "0"

// String is the version as it is printed by -version and written to the
// daemon's start-up line. It is never put on the wire: a version tells an
// unauthenticated caller which known defects apply (Rule 28.3).
func String() string { return versionOf(series, build) }

// versionOf joins a series and a build stamp, with "0" for a stamp that is
// absent or is not a number — an unstamped build leaves the placeholder
// `{BUILD_TIMESTAMP}` in place, and that must not be printed as a version.
func versionOf(series, build string) string {
	if build == "" || strings.Trim(build, "0123456789") != "" {
		build = unstamped
	}
	return series + "." + build
}
