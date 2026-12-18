package openrc

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// The OpenRC port's CVE regression cases (CLAUDE.md Rule 25). Others live
// beside the code they guard: pidfile links and pid 1 in
// adapters/daemonos, the state directory and checkpath's links in
// adapters/rcstate and checkpath_test.go (CVE-2018-21269), runlevel-name
// traversal in adapters/rclinks, the privilege drop in adapters/proc.

// OpenRC's default start evaluates command_args with eval, so a value that
// reaches it from conf.d runs as code. Here it is split into words and
// nothing more.
func TestCVEConfdValuesNeverRunAsCode(t *testing.T) {
	tr := newTree(t)
	pwned := filepath.Join(tr.root, "pwned")
	tr.write("etc/init.d/svc", "command=/usr/bin/d\ncommand_args=\"-x ${EXTRA}\"\n")
	tr.write("etc/conf.d/svc", "EXTRA='$(touch "+pwned+") `touch "+pwned+"`; touch "+pwned+" * \"q\"'\n")
	if _, errOut, code := tr.run("svc", nil, "start"); code != 0 {
		t.Fatalf("%d %s", code, errOut)
	}
	argv := tr.procs.last()
	if _, err := os.Stat(pwned); err == nil {
		t.Fatal("a conf.d value ran")
	}
	joined := strings.Join(argv, "|")
	if !strings.Contains(joined, "$(touch") || !strings.Contains(joined, "|*|") || !strings.Contains(joined, "|q") {
		t.Fatalf("argv %q", argv)
	}
}

// A service or instance name is a path component of init.d, conf.d and the
// state directory; one that could leave them is refused before any is read.
func TestCVEServiceNamesCannotTraverse(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/conf.d/evil", "touch "+filepath.Join(tr.root, "ran")+"\n")
	for _, name := range []string{".evil", "net.$(id)", "a b", "x;y"} {
		_, errOut, code := tr.run(name, nil, "start")
		if code == 0 || !strings.Contains(errOut, "not a valid service name") {
			t.Errorf("%q: %d %q", name, code, errOut)
		}
	}
	if _, err := os.Stat(filepath.Join(tr.root, "ran")); err == nil {
		t.Fatal("a conf.d outside the service's ran")
	}
}

// The environment of whoever ran openrc-run (an admin's shell, a cron job)
// does not reach the service: LD_PRELOAD, PATH and the like are dropped.
func TestCVECallerEnvironmentDoesNotReachTheService(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", "command=/usr/bin/d\n")
	tr.run("svc", []string{"LD_PRELOAD=/tmp/evil.so", "PATH=/tmp/evil", "IFS=x", "BASH_ENV=/tmp/x"}, "start")
	env := strings.Join(tr.procs.runs[0].env, "\n")
	for _, leak := range []string{"LD_PRELOAD", "/tmp/evil", "BASH_ENV", "IFS=x"} {
		if strings.Contains(env, leak) {
			t.Errorf("%s reached the service:\n%s", leak, env)
		}
	}
}

// Stored values and states cannot be written outside the state directory
// through their names (service_set_value, mark_service_*).
func TestCVEStateNamesCannotTraverse(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", "start() { service_set_value ../../x v; service_set_value 'a/b' v; mark_service_started ../../x; }\n")
	_, errOut, _ := tr.run("svc", nil, "start")
	if strings.Count(errOut, "not a valid") < 3 {
		t.Fatalf("err %q", errOut)
	}
}
