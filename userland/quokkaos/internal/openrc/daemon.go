package openrc

import (
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// superviseStartOptions are the variables the default start hands
// supervise-daemon, and the option each becomes.
var superviseStartOptions = []optionVar{
	{"command_user", "--user"}, {"directory", "--chdir"}, {"umask", "--umask"},
	{"output_log", "--stdout"}, {"error_log", "--stderr"},
	{"ready_tcp", "--ready-tcp"}, {"ready_file", "--ready-file"}, {"ready_timeout", "--ready-timeout"},
	{"respawn_policy", "--respawn-policy"}, {"respawn_delay", "--respawn-delay"},
	{"respawn_max", "--respawn-max"}, {"respawn_period", "--respawn-period"},
	{"stop_timeout", "--stop-timeout"},
}

// ssdStartOptions are the variables the default start hands
// start-stop-daemon.
var ssdStartOptions = []optionVar{
	{"pidfile", optPidfile}, {"command_user", "--user"}, {"directory", "--chdir"},
	{"umask", "--umask"}, {"output_log", "--stdout"}, {"error_log", "--stderr"},
}

// ssdStopOptions are the variables the default stop hands start-stop-daemon.
var ssdStopOptions = []optionVar{{"pidfile", optPidfile}, {"retry", "--retry"}}

// daemonCmd is _rc_daemon start|stop|status: the default start, stop and
// status, run through supervise-daemon (the default) or start-stop-daemon
// as the script's `supervisor` says.
type daemonCmd struct{ rc *rcContext }

func (daemonCmd) Help() string {
	return "_rc_daemon start|stop|status  (internal) the default start, stop and status"
}

// Run builds the supervisor's command line and runs it.
func (d daemonCmd) Run(s *shell.Shell, args []string, out, errOut io.Writer) int {
	if len(args) < 2 {
		return 2
	}
	sup, _ := s.Var("supervisor")
	if sup == "start-stop-daemon" {
		return d.viaSSD(s, args[1], out, errOut)
	}
	if sup != "" && sup != "supervise-daemon" {
		s.Errorf("%s: unknown supervisor %q", d.rc.svc.Name, sup)
		return 1
	}
	return d.viaSupervisor(s, args[1], out)
}

// viaSupervisor runs supervise-daemon; its exit status is the result,
// and for status it is also the status code to report.
func (d daemonCmd) viaSupervisor(s *shell.Shell, action string, out io.Writer) int {
	argv, err := d.superviseArgv(s, action)
	if err != nil {
		s.Errorf("%s: command_args: %v", d.rc.svc.Name, err)
		return 1
	}
	code := s.RunProgram(argv)
	if action == "status" {
		printStatus(out, code)
	}
	return code
}

// superviseArgv is supervise-daemon's command line for an action.
func (d daemonCmd) superviseArgv(s *shell.Shell, action string) ([]string, error) {
	argv := []string{"supervise-daemon", d.rc.svc.Name, "--" + action, optPidfile, d.supervisorPidfile(s)}
	if action != "start" {
		return argv, nil
	}
	argv = appendOptions(s, argv, superviseStartOptions)
	return d.appendCommand(s, argv)
}

// supervisorPidfile is where supervise-daemon records itself: the
// script's pidfile when it sets one, else /run/supervise-<name>.pid.
func (d daemonCmd) supervisorPidfile(s *shell.Shell) string {
	if p, _ := s.Var("pidfile"); p != "" {
		return p
	}
	return d.rc.paths.Pidfiles + "/supervise-" + d.rc.svc.Name + ".pid"
}

// appendCommand adds -- command and the split command_args.
func (d daemonCmd) appendCommand(s *shell.Shell, argv []string) ([]string, error) {
	command, _ := s.Var("command")
	raw, _ := s.Var("command_args")
	words, err := splitWords(raw)
	if err != nil {
		return nil, err
	}
	return append(append(argv, "--", command), words...), nil
}

// appendOptions adds each option whose variable is set and not empty.
func appendOptions(s *shell.Shell, argv []string, opts []optionVar) []string {
	for _, o := range opts {
		if v, _ := s.Var(o.variable); v != "" {
			argv = append(argv, o.flag, v)
		}
	}
	return argv
}

// printStatus prints status's verdict, as OpenRC words it.
func printStatus(out io.Writer, code int) {
	word := "stopped"
	switch code {
	case StatusStarted:
		word = "started"
	case StatusCrashed:
		word = "crashed"
	}
	_, _ = io.WriteString(out, " * status: "+word+"\n")
}

// splitList is a whitespace-separated list variable.
func splitList(s *shell.Shell, name string) []string {
	v, _ := s.Var(name)
	return strings.Fields(v)
}

// optPidfile is the pidfile option both supervisors take.
const optPidfile = "--pidfile"
