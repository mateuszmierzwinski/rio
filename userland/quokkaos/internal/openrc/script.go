package openrc

import (
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// requiredCmd is _rc_required: the default checks before start —
// required_files must exist and required_dirs must be directories.
type requiredCmd struct{ rc *rcContext }

func (requiredCmd) Help() string {
	return "_rc_required        (internal) check required_files and required_dirs"
}

// Run reports every missing one and fails if there was any.
func (c requiredCmd) Run(s *shell.Shell, _ []string, _, _ io.Writer) int {
	status := 0
	for _, f := range splitList(s, "required_files") {
		if _, err := c.rc.cfg.FS.Stat(f); err != nil {
			s.Errorf("%s: %s is missing", c.rc.svc.Name, f)
			status = 1
		}
	}
	for _, d := range splitList(s, "required_dirs") {
		if fi, err := c.rc.cfg.FS.Stat(d); err != nil || !fi.IsDir() {
			s.Errorf("%s: %s is not a directory", c.rc.svc.Name, d)
			status = 1
		}
	}
	return status
}

// describeCmd is `describe`: the description and each extra command's.
type describeCmd struct{ rc *rcContext }

func (describeCmd) Help() string { return "_rc_describe        (internal) the describe command" }

// Run prints them as einfo lines.
func (c describeCmd) Run(s *shell.Shell, _ []string, out, _ io.Writer) int {
	desc, _ := s.Var("description")
	if desc == "" {
		desc = c.rc.svc.Name
	}
	_, _ = fmt.Fprintf(out, " * %s\n", desc)
	for _, list := range []string{"extra_commands", "extra_started_commands", "extra_stopped_commands"} {
		for _, cmd := range splitList(s, list) {
			text := ""
			if ValidName(cmd) {
				text, _ = s.Var("description_" + cmd)
			}
			_, _ = fmt.Fprintf(out, " * %s: %s\n", cmd, text)
		}
	}
	return 0
}
