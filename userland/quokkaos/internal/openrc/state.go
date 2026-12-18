package openrc

import (
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// markCmd is mark_service_<state> [name].
type markCmd struct {
	rc    *rcContext
	state State
}

func (m markCmd) Help() string {
	return "mark_service_" + string(m.state) + " [name]  record a service's state"
}

// Run records the state of the named service (this one by default).
func (m markCmd) Run(s *shell.Shell, args []string, _, _ io.Writer) int {
	name, ok := m.rc.target(s, args)
	if !ok {
		return 1
	}
	if err := m.rc.cfg.State.Mark(name, m.state); err != nil {
		s.Errorf(msgNamed, args[0], err)
		return 1
	}
	return 0
}

// isCmd is service_<state> [name]: whether a service is in a state.
type isCmd struct {
	rc    *rcContext
	state State
}

func (c isCmd) Help() string {
	return "service_" + string(c.state) + " [name]  true when a service is " + string(c.state)
}

// Run tests the state.
func (c isCmd) Run(s *shell.Shell, args []string, _, _ io.Writer) int {
	name, ok := c.rc.target(s, args)
	if !ok {
		return 1
	}
	return boolStatus(c.rc.cfg.State.StateOf(name) == c.state)
}

// setValueCmd is service_set_value key value (and save_options).
type setValueCmd struct{ rc *rcContext }

func (setValueCmd) Help() string {
	return "service_set_value key value  store a value for this service"
}

// Run stores the value under a valid key.
func (c setValueCmd) Run(s *shell.Shell, args []string, _, _ io.Writer) int {
	if len(args) < 2 || !ValidName(args[1]) {
		s.Errorf(msgNamed, args[0], ErrBadKey)
		return 1
	}
	value := ""
	if len(args) > 2 {
		value = args[2]
	}
	if err := c.rc.cfg.State.SetValue(c.rc.svc.Name, args[1], value); err != nil {
		s.Errorf(msgNamed, args[0], err)
		return 1
	}
	return 0
}

// getValueCmd is service_get_value key (and get_options).
type getValueCmd struct{ rc *rcContext }

func (getValueCmd) Help() string {
	return "service_get_value key  print a value stored for this service"
}

// Run prints the value; status 1 when there is none.
func (c getValueCmd) Run(s *shell.Shell, args []string, out, _ io.Writer) int {
	if len(args) < 2 || !ValidName(args[1]) {
		s.Errorf(msgNamed, args[0], ErrBadKey)
		return 1
	}
	v, ok := c.rc.cfg.State.Value(c.rc.svc.Name, args[1])
	if !ok {
		return 1
	}
	_, _ = fmt.Fprintln(out, v)
	return 0
}

// definedCmd is _rc_defined name: whether the script defines a function.
type definedCmd struct{}

func (definedCmd) Help() string {
	return "_rc_defined name     (internal) whether a function is defined"
}
func (definedCmd) Run(s *shell.Shell, args []string, _, _ io.Writer) int {
	return boolStatus(len(args) > 1 && s.HasFunction(args[1]))
}

// target is the service a state command names: its argument, or this one.
func (rc *rcContext) target(s *shell.Shell, args []string) (string, bool) {
	if len(args) < 2 {
		return rc.svc.Name, true
	}
	if !ValidName(args[1]) {
		s.Errorf("%s: %s: %v", args[0], args[1], ErrBadName)
		return "", false
	}
	return args[1], true
}
