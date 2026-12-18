package openrc

import (
	"bytes"
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// DependKinds are the words depend() uses, in the order `depend` prints them.
var DependKinds = []string{"need", "use", "want", "after", "before", "provide", "keyword"}

// Deps is what a script's depend() and its conf.d's rc_<kind> variables
// declare.
type Deps map[string][]string

// recordCmd is need, use, want, after, before, provide or keyword: inside
// depend() each records its arguments.
type recordCmd struct {
	rc   *rcContext
	kind string
}

func (r recordCmd) Help() string { return r.kind + " names…        (in depend) declare a dependency" }

// Run records the names.
func (r recordCmd) Run(_ *shell.Shell, args []string, _, _ io.Writer) int {
	if r.rc.deps != nil {
		r.rc.deps[r.kind] = append(r.rc.deps[r.kind], args[1:]...)
	}
	return 0
}

// dependCmd is the `depend` command: run depend(), add conf.d's rc_need
// and kin, and print one line per kind.
type dependCmd struct{ rc *rcContext }

func (dependCmd) Help() string { return "_rc_depend          (internal) the depend command" }

// Run records and prints the dependencies.
func (d dependCmd) Run(s *shell.Shell, _ []string, out, _ io.Writer) int {
	d.rc.deps = Deps{}
	if s.HasFunction("depend") {
		s.RunScript("depend", out, s.ErrWriter())
	}
	for _, kind := range DependKinds {
		d.rc.deps[kind] = append(d.rc.deps[kind], splitList(s, "rc_"+kind)...)
		if len(d.rc.deps[kind]) > 0 {
			_, _ = fmt.Fprintf(out, "%s %s\n", kind, strings.Join(d.rc.deps[kind], " "))
		}
	}
	return 0
}

// Depend runs a script's `depend` command in-process and returns what it
// declared. cfg.Args is ignored.
func Depend(cfg Config) (Deps, error) {
	var out, errOut bytes.Buffer
	cfg.Args, cfg.Stdout, cfg.Stderr = []string{"depend"}, &out, &errOut
	if code := Run(cfg); code != 0 {
		return nil, fmt.Errorf("%s: depend failed (%d): %s", cfg.Script, code, strings.TrimSpace(errOut.String()))
	}
	return ParseDeps(out.String()), nil
}

// ParseDeps reads `depend`'s output.
func ParseDeps(text string) Deps {
	deps := Deps{}
	for _, line := range strings.Split(text, "\n") {
		f := strings.Fields(line)
		if len(f) > 1 && isKind(f[0]) {
			deps[f[0]] = append(deps[f[0]], f[1:]...)
		}
	}
	return deps
}

// isKind reports whether w is a dependency kind.
func isKind(w string) bool {
	for _, k := range DependKinds {
		if k == w {
			return true
		}
	}
	return false
}
