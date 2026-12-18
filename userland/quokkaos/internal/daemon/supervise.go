package daemon

import (
	"fmt"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/initd"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ready"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// checkEvery is how often a supervisor looks whether its service gave up.
const checkEvery = time.Second

// File is the service supervise-daemon runs, in the form init's own
// supervisor takes: the same restart policy, backoff, rate window and
// readiness rules as a service file's.
func (o SuperviseOptions) File() (*service.File, error) {
	if len(o.Command) == 0 || !strings.HasPrefix(o.Command[0], "/") {
		return nil, fmt.Errorf("the command must be an absolute path")
	}
	f := &service.File{Name: o.Name, Command: o.Command, User: o.User,
		Ready:   service.Ready{TCP: o.ReadyTCP, File: o.ReadyFile},
		Restart: service.Restart{Policy: service.RestartPolicy(o.RespawnPolicy), Backoff: backoffOf(o.RespawnDelay)}}
	if o.RespawnMax > 0 {
		f.Restart.MaxInWindow = fmt.Sprintf("%d/%s", o.RespawnMax, orDefault(o.RespawnPeriod, "60s"))
	}
	if err := setDurations(f, o); err != nil {
		return nil, err
	}
	return f, validate(f)
}

// backoffOf reads respawn_delay: a range, or one duration as a fixed delay.
func backoffOf(delay string) string {
	if delay == "" || strings.Contains(delay, "..") {
		return delay
	}
	return delay + ".." + delay
}

// setDurations reads the ready and stop timeouts.
func setDurations(f *service.File, o SuperviseOptions) error {
	for _, d := range []*durationField{{o.ReadyTimeout, &f.Ready.Timeout.D}, {o.StopTimeout, &f.Stop.Timeout.D}} {
		if err := d.parse(); err != nil {
			return err
		}
	}
	return nil
}

// durationField is an option holding a duration and where it goes.
type durationField struct {
	text string
	to   *time.Duration
}

// parse reads the duration; a bare number is seconds.
func (d *durationField) parse() error {
	if d.text == "" {
		return nil
	}
	if !strings.ContainsAny(d.text, "smh") {
		d.text += "s"
	}
	v, err := time.ParseDuration(d.text)
	if err != nil || v < 0 {
		return fmt.Errorf("%q is not a duration", d.text)
	}
	*d.to = v
	return nil
}

// validate applies a service file's rules to the options.
func validate(f *service.File) error {
	switch f.Restart.Policy {
	case "", service.RestartNo, service.RestartOnFailure, service.RestartAlways:
	default:
		return fmt.Errorf("respawn policy %q is not no, on-failure or always", f.Restart.Policy)
	}
	if f.Ready.TCP != "" && f.Ready.File != "" {
		return fmt.Errorf("ready_tcp and ready_file together say two things")
	}
	if f.Restart.Backoff != "" {
		if _, _, err := service.ParseBackoff(f.Restart.Backoff); err != nil {
			return err
		}
	}
	if f.Restart.MaxInWindow != "" {
		_, _, err := service.ParseRate(f.Restart.MaxInWindow)
		return err
	}
	return nil
}

// orDefault is v, or def when v is empty.
func orDefault(v, def string) string {
	if v == "" {
		return def
	}
	return v
}

// Supervisor runs one service the way init supervises: it is init's own
// supervisor over a graph of that one service.
type Supervisor struct {
	Launcher initd.Launcher
	Logs     initd.Logs
	Prober   ready.Prober
	Log      func(format string, args ...any)
}

// Run starts the service, reports the outcome of the start (ready, or
// why not) through report, and supervises until stop closes; then it stops
// the service. Status 0 after a clean stop, 1 when the start failed, 32
// when the service failed for good (the crash-loop limit).
func (r Supervisor) Run(o SuperviseOptions, report func(error), stop <-chan struct{}) int {
	f, err := o.File()
	if err != nil {
		report(err)
		return ExitFailed
	}
	sup := initd.New(graph.Build(map[string]*service.File{o.Name: f}, nil, []string{o.Name}),
		r.Launcher, r.Logs, r.Prober, specFor(o), r.Log)
	if err := sup.Start(o.Name); err != nil {
		report(err)
		return ExitFailed
	}
	report(nil)
	return r.watch(sup, o.Name, stop)
}

// watch waits for the stop request, or for the service to give up.
func (r Supervisor) watch(sup *initd.Supervisor, name string, stop <-chan struct{}) int {
	tick := time.NewTicker(checkEvery)
	defer tick.Stop()
	for {
		select {
		case <-stop:
			if err := sup.Stop(name); err != nil {
				r.Log("supervise-daemon: %s: %v", name, err)
			}
			return ExitOK
		case <-tick.C:
			if gaveUp(sup, name) {
				r.Log("supervise-daemon: %s failed too often; giving up", name)
				return 32
			}
		}
	}
}

// gaveUp reports whether the supervisor has marked the service failed.
func gaveUp(sup *initd.Supervisor, name string) bool {
	for _, st := range sup.Statuses(func(string) string { return "" }) {
		if st.Name == name && st.State == string(supervise.Failed) {
			return true
		}
	}
	return false
}

// specFor resolves the file to what is started: its command, the
// environment openrc-run gave this supervisor, its user and directory.
func specFor(o SuperviseOptions) func(*service.File) (initd.Spec, error) {
	return func(f *service.File) (initd.Spec, error) {
		return initd.Spec{Name: f.Name, Argv: f.Command, Env: o.Env, User: f.User, Dir: o.Chdir}, nil
	}
}

// SupervisorStatus is OpenRC's status of a supervised service: started
// while its supervisor lives, crashed when the supervisor's pidfile names
// a dead process (it gave up), stopped when there is no pidfile.
func SupervisorStatus(pids Pidfiles, procs Processes, pidfile string) int {
	pid, err := pids.Read(pidfile)
	if err != nil {
		return 3
	}
	if procs.Signal(pid, 0) != nil {
		return 32
	}
	return 0
}
