package openrc

import (
	_ "embed" // prelude.sh and driver.sh are embedded
	"fmt"
	"maps"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// prelude defines the default start, stop and status and the dispatcher.
//
//go:embed prelude.sh
var prelude string

// driver reads rc.conf, conf.d and the script, then dispatches.
//
//go:embed driver.sh
var driver string

// Run runs one openrc-run invocation and returns its exit status.
func Run(cfg Config) int {
	svc, err := ParseService(cfg.Script)
	if err != nil {
		_, _ = fmt.Fprintf(cfg.Stderr, "openrc-run: %s: %v\n", cfg.Script, err)
		return 1
	}
	rc := &rcContext{svc: svc, paths: PathsFor(cfg.Root, svc), cfg: cfg}
	s := rc.newShell()
	s.RunScript(prelude, cfg.Stdout, cfg.Stderr)
	if s.Exiting() {
		return s.Finish()
	}
	s.RunScript(driver, cfg.Stdout, cfg.Stderr)
	return s.Finish()
}

// newShell is the shell a script runs in: openrc-run's built-ins added, the
// environment reduced to what a service may see, and the paths the driver
// reads set as (unexported) variables.
func (rc *rcContext) newShell() *shell.Shell {
	s := shell.New(shell.Config{
		Dir: "/", Environ: environFor(rc.cfg.Environ, rc.cfg.Script, rc.svc), Stdin: rc.cfg.Stdin,
		Name: rc.cfg.Script, Args: rc.cfg.Args, Procs: rc.cfg.Procs, FS: rc.cfg.FS, Signals: rc.cfg.Signals,
		Builtins: rc.builtins(),
	})
	for name, value := range map[string]string{
		"RC_CONF": rc.paths.Conf, "RC_CONFD_BASE": rc.paths.ConfdBase, "RC_CONFD": rc.paths.Confd,
		"RC_SVCDIR": rc.paths.SvcDir,
	} {
		_ = s.SetVar(name, value)
	}
	return s
}

// builtins is the shell's table plus openrc-run's helpers.
func (rc *rcContext) builtins() map[string]shell.Builtin {
	t := shell.DefaultBuiltins()
	maps.Copy(t, map[string]shell.Builtin{
		"einfo": message{mark: "*"}, "ewarn": message{mark: "*"}, "eerror": message{mark: "*", toErr: true},
		"ebegin": message{mark: "*", begin: true}, "veinfo": message{mark: "*", verbose: true},
		"vewarn": message{mark: "*", verbose: true}, "vebegin": message{mark: "*", begin: true, verbose: true},
		"eend": endCmd{}, "ewend": endCmd{warn: true}, "veend": endCmd{verbose: true}, "yesno": yesnoCmd{},
		"service_set_value": setValueCmd{rc}, "service_get_value": getValueCmd{rc},
		"save_options": setValueCmd{rc}, "get_options": getValueCmd{rc},
		"_rc_defined": definedCmd{}, "_rc_daemon": daemonCmd{rc}, "_rc_required": requiredCmd{rc},
		"_rc_describe": describeCmd{rc}, "checkpath": checkpathCmd{rc}, "_rc_depend": dependCmd{rc},
	})
	for _, kind := range DependKinds {
		t[kind] = recordCmd{rc: rc, kind: kind}
	}
	for _, st := range append(AllStates, Stopped) {
		t["mark_service_"+string(st)] = markCmd{rc: rc, state: st}
		t["service_"+string(st)] = isCmd{rc: rc, state: st}
	}
	return t
}
