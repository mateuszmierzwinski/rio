// Package rctools is what rc-service, rc-update, rc-status, openrc and the
// old rc share: where things are, running a script through openrc-run,
// and printing service states.
package rctools

import (
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path"
	"sort"
	"text/tabwriter"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
)

// ErrNoService is a name with no script in init.d.
var ErrNoService = errors.New("service does not exist")

// Env is where a tool finds the system.
type Env struct {
	Etc       string // /etc
	State     string // /run/openrc
	OpenrcRun string // /sbin/openrc-run
	Socket    string // init's control socket
}

// Root is the runlevel layout under Etc.
func (e Env) Root() runlevel.Root {
	return runlevel.Root{InitD: path.Join(e.Etc, "init.d"), ConfD: path.Join(e.Etc, "conf.d"),
		Runlevels: path.Join(e.Etc, "runlevels")}
}

// Script is a service's script, checked to exist and to be a plain name.
func (e Env) Script(name string) (string, error) {
	if !runlevel.ValidName(name) {
		return "", fmt.Errorf("%q: %w", name, ErrNoService)
	}
	p := path.Join(e.Etc, "init.d", name)
	if fi, err := os.Stat(p); err != nil || fi.IsDir() {
		return "", fmt.Errorf("%s: %w", name, ErrNoService)
	}
	return p, nil
}

// RunScript runs `openrc-run <script> <args…>` on this terminal and
// returns its exit status.
func (e Env) RunScript(name string, args []string) int {
	script, err := e.Script(name)
	if err != nil {
		fmt.Fprintf(os.Stderr, " * %v\n", err)
		return 1
	}
	cmd := exec.Command(e.OpenrcRun, append([]string{script}, args...)...) // #nosec G204 -- a checked service name
	cmd.Stdin, cmd.Stdout, cmd.Stderr, cmd.Env = os.Stdin, os.Stdout, os.Stderr, os.Environ()
	err = cmd.Run()
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		return exit.ExitCode()
	}
	if err != nil {
		fmt.Fprintf(os.Stderr, " * %s: %v\n", e.OpenrcRun, err)
		return 1
	}
	return 0
}

// Services is every service in init.d, sorted.
func (e Env) Services(files runlevel.Files) []string {
	found, _ := runlevel.Discover(files, e.Root())
	names := make([]string, 0, len(found))
	for n := range found {
		names = append(names, n)
	}
	sort.Strings(names)
	return names
}

// PrintStatuses prints services grouped by runlevel, OpenRC style.
func PrintStatuses(w io.Writer, statuses []control.Status) {
	byLevel := map[string][]control.Status{}
	var levels []string
	for _, st := range statuses {
		lv := st.Runlevel
		if lv == "" || lv == "-" {
			lv = "unassigned"
		}
		if byLevel[lv] == nil {
			levels = append(levels, lv)
		}
		byLevel[lv] = append(byLevel[lv], st)
	}
	sort.Strings(levels)
	for _, lv := range levels {
		printLevel(w, lv, byLevel[lv])
	}
}

// printLevel prints one runlevel's services.
func printLevel(w io.Writer, level string, statuses []control.Status) {
	_, _ = fmt.Fprintf(w, "Runlevel: %s\n", level)
	tw := tabwriter.NewWriter(w, 0, 0, 2, ' ', 0)
	for _, st := range statuses {
		_, _ = fmt.Fprintf(tw, " %s\t[ %s ]\t%s\n", st.Name, st.State, st.Detail)
	}
	_ = tw.Flush()
}
