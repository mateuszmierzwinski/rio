package graph

import (
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// svc is a service file with the dependencies given, for building graphs
// without going through TOML — the parser has its own tests and the two
// concerns should fail separately.
func svc(name string, d service.Depend) *service.File {
	return &service.File{Name: name, Command: []string{"/bin/" + name}, Depend: d}
}

func files(list ...*service.File) map[string]*service.File {
	out := map[string]*service.File{}
	for _, f := range list {
		out[f.Name] = f
	}
	return out
}

// levelOf is which level a service lands in, or -1.
func levelOf(levels [][]string, name string) int {
	for i, level := range levels {
		for _, got := range level {
			if got == name {
				return i
			}
		}
	}
	return -1
}

// The specification's own board scenario: B needs A, C uses B. The order is
// the whole requirement, and a dependent must be in a strictly later level.
func TestTheBoardScenariosOrder(t *testing.T) {
	g := buildEnabled(files(
		svc("a", service.Depend{}),
		svc("b", service.Depend{Need: []string{"a"}}),
		svc("c", service.Depend{Use: []string{"b"}}),
	), nil, []string{"a", "b", "c"})
	if len(g.Refused()) != 0 {
		t.Fatalf("refused = %v", g.Refused())
	}
	levels := g.Levels()
	if levelOf(levels, "a") >= levelOf(levels, "b") {
		t.Fatalf("a is not before b: %v", levels)
	}
	if levelOf(levels, "b") >= levelOf(levels, "c") {
		t.Fatalf("b is not before c: %v", levels)
	}
}

// A virtual name resolves to whatever provides it, so a dependent never has
// to know which concrete service it got.
func TestProvideResolvesAVirtualName(t *testing.T) {
	g := buildEnabled(files(
		svc("dhcpcd", service.Depend{Provide: []string{"net"}}),
		svc("httpd", service.Depend{Need: []string{"net"}}),
	), nil, nil)
	if len(g.Refused()) != 0 {
		t.Fatalf("refused = %v", g.Refused())
	}
	levels := g.Levels()
	if levelOf(levels, "dhcpcd") >= levelOf(levels, "httpd") {
		t.Fatalf("the provider does not precede its user: %v", levels)
	}
}

// Independent services share a level, which is what makes starting them in
// parallel worth doing on a four-hart board.
func TestIndependentServicesShareALevel(t *testing.T) {
	g := buildEnabled(files(
		svc("a", service.Depend{}), svc("b", service.Depend{}), svc("c", service.Depend{}),
	), nil, nil)
	levels := g.Levels()
	if len(levels) != 1 || len(levels[0]) != 3 {
		t.Fatalf("levels = %v, want one level of three", levels)
	}
}

// A cycle refuses its members, names them in order, and leaves everything
// else startable. The second half is the part that keeps a board usable.
func TestACycleRefusesItsOwnMembersAndNothingElse(t *testing.T) {
	g := buildEnabled(files(
		svc("a", service.Depend{Need: []string{"b"}}),
		svc("b", service.Depend{Need: []string{"a"}}),
		svc("unrelated", service.Depend{}),
	), nil, nil)
	for _, name := range []string{"a", "b"} {
		var cycle *CycleError
		if !errors.As(g.Refused()[name], &cycle) {
			t.Fatalf("%s was not refused for a cycle: %v", name, g.Refused()[name])
		}
		if !strings.Contains(cycle.Error(), "a") || !strings.Contains(cycle.Error(), "b") {
			t.Fatalf("the cycle does not name both: %v", cycle)
		}
	}
	if _, bad := g.Refused()["unrelated"]; bad {
		t.Fatal("an unrelated service was refused because of someone else's cycle")
	}
	if levelOf(g.Levels(), "unrelated") != 0 {
		t.Fatalf("the unrelated service does not start: %v", g.Levels())
	}
}

// A three-service cycle is found too, which a check that only looked for
// mutual pairs would miss.
func TestALongerCycle(t *testing.T) {
	g := buildEnabled(files(
		svc("a", service.Depend{Need: []string{"b"}}),
		svc("b", service.Depend{Need: []string{"c"}}),
		svc("c", service.Depend{Need: []string{"a"}}),
	), nil, nil)
	for _, name := range []string{"a", "b", "c"} {
		if g.Refused()[name] == nil {
			t.Fatalf("%s was not refused", name)
		}
	}
	if len(g.Levels()) != 0 {
		t.Fatalf("levels = %v, want none", g.Levels())
	}
}

// Masked means never started even as a dependency, and the dependent's
// message must say exactly that.
func TestAMaskedHardDependencyRefusesTheDependent(t *testing.T) {
	g := buildEnabled(files(
		svc("logger", service.Depend{}),
		svc("httpd", service.Depend{Need: []string{"logger"}}),
	), map[string]bool{"logger": true}, nil)
	var masked *MaskedError
	if !errors.As(g.Refused()["httpd"], &masked) {
		t.Fatalf("httpd = %v, want a MaskedError", g.Refused()["httpd"])
	}
	if !strings.Contains(masked.Error(), "needs logger, which is masked") {
		t.Fatalf("message = %q", masked.Error())
	}
}

// A soft dependency on a masked service is not a failure: that is the
// difference between use and need, and collapsing it would make every soft
// dependency hard.
func TestASoftDependencyOnAMaskedServiceStillStarts(t *testing.T) {
	g := buildEnabled(files(
		svc("logger", service.Depend{}),
		svc("httpd", service.Depend{Use: []string{"logger"}}),
	), map[string]bool{"logger": true}, nil)
	if g.Refused()["httpd"] != nil {
		t.Fatalf("httpd was refused for a soft dependency: %v", g.Refused()["httpd"])
	}
}

// A hard need on a name nothing provides is an error naming the name, not a
// service that starts and fails later for an unrelated-looking reason.
func TestAHardNeedOnNothingIsRefused(t *testing.T) {
	g := buildEnabled(files(svc("httpd", service.Depend{Need: []string{"nowhere"}})), nil, nil)
	var unknown *UnknownError
	if !errors.As(g.Refused()["httpd"], &unknown) || unknown.On != "nowhere" {
		t.Fatalf("httpd = %v", g.Refused()["httpd"])
	}
}

// A refusal travels the whole chain, because C needing B needing a masked A
// is as unstartable as B is.
func TestARefusalReachesTheEndOfTheChain(t *testing.T) {
	g := buildEnabled(files(
		svc("a", service.Depend{}),
		svc("b", service.Depend{Need: []string{"a"}}),
		svc("c", service.Depend{Need: []string{"b"}}),
	), map[string]bool{"a": true}, nil)
	for _, name := range []string{"b", "c"} {
		if g.Refused()[name] == nil {
			t.Fatalf("%s was not refused", name)
		}
	}
	// And the root cause is still readable at the far end.
	var masked *MaskedError
	if !errors.As(g.Refused()["c"], &masked) {
		t.Fatalf("c's reason does not unwrap to the mask: %v", g.Refused()["c"])
	}
}

// before is the same constraint as the other service's after, so writing it
// either way must give the same order.
func TestBeforeIsAfterReadTheOtherWay(t *testing.T) {
	withBefore := buildEnabled(files(
		svc("firewall", service.Depend{Before: []string{"net"}}),
		svc("net", service.Depend{}),
	), nil, nil).Levels()
	withAfter := buildEnabled(files(
		svc("firewall", service.Depend{}),
		svc("net", service.Depend{After: []string{"firewall"}}),
	), nil, nil).Levels()
	if levelOf(withBefore, "firewall") >= levelOf(withBefore, "net") {
		t.Fatalf("before did not order: %v", withBefore)
	}
	if levelOf(withAfter, "firewall") >= levelOf(withAfter, "net") {
		t.Fatalf("after did not order: %v", withAfter)
	}
}

// A soft dependency on an absent service is the case the kind exists for,
// and must not produce an edge to nowhere.
func TestASoftDependencyOnAnAbsentServiceIsIgnored(t *testing.T) {
	g := buildEnabled(files(svc("httpd", service.Depend{Use: []string{"absent"}, Want: []string{"gone"}})), nil, nil)
	if g.Refused()["httpd"] != nil {
		t.Fatalf("refused = %v", g.Refused()["httpd"])
	}
	if levelOf(g.Levels(), "httpd") != 0 {
		t.Fatalf("levels = %v", g.Levels())
	}
}

// The order must not depend on map iteration: the same configuration built
// fifty times must give the same levels, or a boot failure appears once in
// some number of boots and is never reproduced.
func TestTheOrderIsReproducible(t *testing.T) {
	want := ""
	for i := 0; i < 50; i++ {
		g := buildEnabled(files(
			svc("a", service.Depend{}), svc("b", service.Depend{Need: []string{"a"}}),
			svc("c", service.Depend{Need: []string{"a"}}), svc("d", service.Depend{Need: []string{"b", "c"}}),
		), nil, nil)
		got := ""
		for _, level := range g.Levels() {
			got += strings.Join(level, ",") + "|"
		}
		if want == "" {
			want = got
		}
		if got != want {
			t.Fatalf("run %d gave %q, want %q", i, got, want)
		}
	}
}

// Two services providing one name resolve stably rather than by chance.
func TestTwoProvidersResolveStably(t *testing.T) {
	for i := 0; i < 30; i++ {
		g := buildEnabled(files(
			svc("aaa", service.Depend{Provide: []string{"net"}}),
			svc("zzz", service.Depend{Provide: []string{"net"}}),
			svc("httpd", service.Depend{Need: []string{"net"}}),
		), nil, nil)
		if levelOf(g.Levels(), "aaa") >= levelOf(g.Levels(), "httpd") {
			t.Fatalf("run %d: the chosen provider does not precede its user: %v", i, g.Levels())
		}
	}
}

func BenchmarkBuild(b *testing.B) {
	in := files(
		svc("a", service.Depend{}), svc("b", service.Depend{Need: []string{"a"}}),
		svc("c", service.Depend{Use: []string{"b"}}), svc("d", service.Depend{Need: []string{"b", "c"}}),
	)
	for b.Loop() {
		_ = buildEnabled(in, nil, nil)
	}
}

func BenchmarkLevels(b *testing.B) {
	g := buildEnabled(files(
		svc("a", service.Depend{}), svc("b", service.Depend{Need: []string{"a"}}),
		svc("c", service.Depend{Need: []string{"a"}}), svc("d", service.Depend{Need: []string{"b", "c"}}),
	), nil, nil)
	for b.Loop() {
		_ = g.Levels()
	}
}

// buildEnabled builds with every given service enabled — the ordering tests
// are about order, not about which services a runlevel selects.
func buildEnabled(fs map[string]*service.File, masked map[string]bool, _ []string) *Graph {
	return Build(fs, masked, sortedNames(fs))
}

// The board, 2026-12-14: `rc disable binnacle` removed the runlevel link and
// init started binnacle at the next boot anyway, because every file in
// init.d was levelled. A service nothing enables or pulls in stays down.
func TestAServiceNoRunlevelEnablesIsNotStarted(t *testing.T) {
	g := Build(files(svc("sshd", service.Depend{}), svc("binnacle", service.Depend{})), nil, []string{"sshd"})
	if levelOf(g.Levels(), "binnacle") != -1 {
		t.Fatalf("binnacle is not enabled but was levelled: %v", g.Levels())
	}
	if levelOf(g.Levels(), "sshd") == -1 {
		t.Fatalf("sshd is enabled but was not levelled: %v", g.Levels())
	}
}

// A hard need and a want start their target even when it is not enabled;
// use and after only order against it.
func TestNeedAndWantPullInButUseAndAfterDoNot(t *testing.T) {
	g := Build(files(
		svc("app", service.Depend{Need: []string{"db"}, Want: []string{"cache"},
			Use: []string{"logger"}, After: []string{"firewall"}}),
		svc("db", service.Depend{Need: []string{"disk"}}), svc("disk", service.Depend{}),
		svc("cache", service.Depend{}), svc("logger", service.Depend{}), svc("firewall", service.Depend{}),
	), nil, []string{"app"})
	levels := g.Levels()
	for _, name := range []string{"app", "db", "disk", "cache"} {
		if levelOf(levels, name) == -1 {
			t.Errorf("%s should be pulled in: %v", name, levels)
		}
	}
	for _, name := range []string{"logger", "firewall"} {
		if levelOf(levels, name) != -1 {
			t.Errorf("%s is only ordered against, not pulled in: %v", name, levels)
		}
	}
	if levelOf(levels, "disk") >= levelOf(levels, "db") || levelOf(levels, "db") >= levelOf(levels, "app") {
		t.Errorf("the pulled-in chain is out of order: %v", levels)
	}
}

// Enabling a masked service starts nothing, and a virtual name enabled is
// its provider.
func TestAMaskedEnabledServiceStaysDownAndProvideIsFollowed(t *testing.T) {
	net := svc("dhcp", service.Depend{Provide: []string{"net"}})
	g := Build(files(net, svc("binnacle", service.Depend{})),
		map[string]bool{"binnacle": true}, []string{"binnacle", "net"})
	if levelOf(g.Levels(), "binnacle") != -1 {
		t.Errorf("a masked service was levelled: %v", g.Levels())
	}
	if levelOf(g.Levels(), "dhcp") == -1 {
		t.Errorf("enabling the virtual name net did not start its provider: %v", g.Levels())
	}
}

func BenchmarkStartSet(b *testing.B) {
	g := Build(files(
		svc("a", service.Depend{}), svc("b", service.Depend{Need: []string{"a"}}),
		svc("c", service.Depend{Want: []string{"b"}}), svc("d", service.Depend{Need: []string{"b", "c"}}),
	), nil, nil)
	for b.Loop() {
		_ = g.startSet([]string{"d"}, map[string]string{"a": "a", "b": "b", "c": "c", "d": "d"})
	}
}
