package main

import "strings"

// The version this binary was built as: MAJOR.MINOR.BUILD (CLAUDE.md Rule
// 28). The series is the monorepo's, from //:version.bzl; the build is the
// unix timestamp Bazel stamps a `--stamp` build with. Both are set by the
// linker (x_defs in BUILD); an unstamped build says build 0.
var (
	versionSeries = "0.0"
	versionBuild  = ""
)

// unstamped is the BUILD of a binary that carries no build timestamp.
const unstamped = "0"

// version is the binary's version as it is printed and logged.
func version() string { return versionOf(versionSeries, versionBuild) }

// versionOf joins a series and a build stamp, with "0" for a stamp that is
// absent or is not a number (an unstamped build leaves the placeholder).
func versionOf(series, build string) string {
	if build == "" || strings.Trim(build, "0123456789") != "" {
		build = unstamped
	}
	return series + "." + build
}
