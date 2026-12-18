// Package sed is QuokkaOS's sed: a GNU-compatible stream editor. The parser
// (parse*.go) reads the script into a program; the machine (exec*.go,
// match.go) runs it over the input. Regular expressions are POSIX BRE or
// ERE through internal/posixre, so no script can make a match take
// exponential time, and back-references in patterns are refused.
package sed

import "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"

// Tools is the package's command: sed.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{"sed": sedTool{}}
}
