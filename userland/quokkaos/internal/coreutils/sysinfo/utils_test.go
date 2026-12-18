package sysinfo

import (
	"math/big"
	"reflect"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

var (
	sampleUsers  = coreutils.ParsePasswd(passwdFixture)
	sampleGroups = coreutils.ParseGroup(groupFixture)
	sampleEnv    = []string{"PATH=/bin", "HOME=/root", "HOME=/home/q", "EMPTY="}
)

func TestIsEnvOptionWord(t *testing.T) {
	if !isEnvOptionWord("-i") || !isEnvOptionWord("-") || !isEnvOptionWord("--") {
		t.Error("options")
	}
	if isEnvOptionWord("A=1") || isEnvOptionWord("ls") || isEnvOptionWord("") {
		t.Error("non-options")
	}
}

func BenchmarkIsEnvOptionWord(b *testing.B) {
	for b.Loop() {
		isEnvOptionWord("--unset=HOME")
	}
}

func TestLookupEnv(t *testing.T) {
	if v, ok := lookupEnv(sampleEnv, "HOME"); !ok || v != "/home/q" {
		t.Errorf("the last HOME wins: %q %v", v, ok)
	}
	if v, ok := lookupEnv(sampleEnv, "EMPTY"); !ok || v != "" {
		t.Error("set but empty")
	}
	if _, ok := lookupEnv(sampleEnv, "NOPE"); ok {
		t.Error("unset")
	}
}

func TestNohupOutCandidates(t *testing.T) {
	if got := nohupOutCandidates([]string{"HOME=/root/"}); !reflect.DeepEqual(got, []string{"nohup.out", "/root/nohup.out"}) {
		t.Errorf("with HOME: %q", got)
	}
	for _, environ := range [][]string{nil, {"HOME="}} {
		if got := nohupOutCandidates(environ); !reflect.DeepEqual(got, []string{"nohup.out"}) {
			t.Errorf("%q: %q", environ, got)
		}
	}
}

func BenchmarkNohupOutCandidates(b *testing.B) {
	for b.Loop() {
		nohupOutCandidates(sampleEnv)
	}
}

func BenchmarkLookupEnv(b *testing.B) {
	for b.Loop() {
		lookupEnv(sampleEnv, "PATH")
	}
}

func TestWithoutVar(t *testing.T) {
	if got := withoutVar(sampleEnv, "HOME"); !reflect.DeepEqual(got, []string{"PATH=/bin", "EMPTY="}) {
		t.Errorf("%q", got)
	}
	if got := withoutVar(sampleEnv, "NOPE"); len(got) != len(sampleEnv) {
		t.Errorf("removed something: %q", got)
	}
	if &withoutVar(sampleEnv, "X")[0] == &sampleEnv[0] {
		t.Error("shares the caller's array")
	}
}

func BenchmarkWithoutVar(b *testing.B) {
	for b.Loop() {
		withoutVar(sampleEnv, "HOME")
	}
}

func TestTerminatorAndCountTrue(t *testing.T) {
	if terminator(true) != 0 || terminator(false) != '\n' {
		t.Error("terminator")
	}
	if countTrue() != 0 || countTrue(true, false, true) != 2 {
		t.Error("countTrue")
	}
}

func BenchmarkTerminator(b *testing.B) {
	for b.Loop() {
		terminator(true)
	}
}

func BenchmarkCountTrue(b *testing.B) {
	for b.Loop() {
		countTrue(true, false, true, true)
	}
}

func TestOmpLimit(t *testing.T) {
	cases := []struct {
		n          uint64
		num, limit string
		want       uint64
	}{
		{4, "", "", 4}, {4, "8", "", 8}, {4, "8,2", "3", 3}, {4, "x", "0", 4}, {4, "-1", "abc", 4}, {4, "0", "", 4},
	}
	for _, c := range cases {
		if got := ompLimit(c.n, c.num, c.limit); got != c.want {
			t.Errorf("ompLimit(%d, %q, %q) = %d, want %d", c.n, c.num, c.limit, got, c.want)
		}
	}
}

func BenchmarkOmpLimit(b *testing.B) {
	for b.Loop() {
		ompLimit(4, "8,2", "6")
	}
}

func TestSelectFields(t *testing.T) {
	fields := []string{"k", "n", unknownField, "o"}
	if got := selectFields(fields, []bool{false, false, false, false}, false); !reflect.DeepEqual(got, []string{"k"}) {
		t.Errorf("none chosen: %q", got)
	}
	if got := selectFields(fields, []bool{false, true, true, false}, false); !reflect.DeepEqual(got, []string{"n", unknownField}) {
		t.Errorf("chosen: %q", got)
	}
	if got := selectFields(fields, make([]bool, 4), true); !reflect.DeepEqual(got, []string{"k", "n", "o"}) {
		t.Errorf("all: %q", got)
	}
}

func BenchmarkSelectFields(b *testing.B) {
	fields := []string{"a", "b", "c", "d", "e", unknownField, unknownField, "h"}
	for b.Loop() {
		selectFields(fields, make([]bool, 8), true)
	}
}

func TestHostnamePart(t *testing.T) {
	if hostnamePart("a.b.c", hostnameOptions{short: true}) != "a" || hostnamePart("a.b.c", hostnameOptions{domain: true}) != "b.c" ||
		hostnamePart("a.b.c", hostnameOptions{}) != "a.b.c" {
		t.Error("with dots")
	}
	if hostnamePart("plain", hostnameOptions{domain: true}) != "" || hostnamePart("plain", hostnameOptions{short: true}) != "plain" {
		t.Error("without a dot")
	}
}

func BenchmarkHostnamePart(b *testing.B) {
	for b.Loop() {
		hostnamePart("quokka.lan", hostnameOptions{short: true})
	}
}

func TestFirstNameLine(t *testing.T) {
	if n, ok := firstNameLine("# c\n\n  box \nx"); !ok || n != "box" {
		t.Errorf("%q %v", n, ok)
	}
	if _, ok := firstNameLine("# only\n   \n"); ok {
		t.Error("comments only")
	}
}

func BenchmarkFirstNameLine(b *testing.B) {
	for b.Loop() {
		firstNameLine("# hostname\nquokka\n")
	}
}

func TestFindUser(t *testing.T) {
	if u, ok := findUser(sampleUsers, "quokka"); !ok || u.UID != 1000 {
		t.Error("by name")
	}
	if u, ok := findUser(sampleUsers, "2"); !ok || u.Name != "daemon" {
		t.Error("by uid")
	}
	if _, ok := findUser(sampleUsers, "nobody"); ok {
		t.Error("unknown")
	}
	if _, ok := findUser(sampleUsers, "99"); ok {
		t.Error("unknown uid")
	}
}

func BenchmarkFindUser(b *testing.B) {
	for b.Loop() {
		findUser(sampleUsers, "daemon")
	}
}

func TestMemberGroups(t *testing.T) {
	if got := memberGroups(sampleGroups, "quokka"); !reflect.DeepEqual(got, []int{10, 44}) {
		t.Errorf("%v", got)
	}
	if got := memberGroups(sampleGroups, "daemon"); got != nil {
		t.Errorf("daemon is in none: %v", got)
	}
}

func BenchmarkMemberGroups(b *testing.B) {
	for b.Loop() {
		memberGroups(sampleGroups, "quokka")
	}
}

func TestNameOfIDs(t *testing.T) {
	if n, ok := nameOfUID(sampleUsers, 1000); !ok || n != "quokka" {
		t.Error("uid")
	}
	if n, ok := nameOfUID(sampleUsers, 5); ok || n != "5" {
		t.Error("unknown uid")
	}
	if n, ok := nameOfGID(sampleGroups, 44); !ok || n != "video" {
		t.Error("gid")
	}
	if n, ok := nameOfGID(sampleGroups, 7); ok || n != "7" {
		t.Error("unknown gid")
	}
}

func BenchmarkNameOfUID(b *testing.B) {
	for b.Loop() {
		nameOfUID(sampleUsers, 2)
	}
}

func BenchmarkNameOfGID(b *testing.B) {
	for b.Loop() {
		nameOfGID(sampleGroups, 44)
	}
}

func TestGroupList(t *testing.T) {
	if got := groupList(identity{gid: 5, egid: 6, groups: []int{6, 7, 5}}); !reflect.DeepEqual(got, []int{5, 6, 7}) {
		t.Errorf("%v", got)
	}
	if got := groupList(identity{}); !reflect.DeepEqual(got, []int{0}) {
		t.Errorf("root only: %v", got)
	}
}

func BenchmarkGroupList(b *testing.B) {
	who := identity{gid: 1000, egid: 1000, groups: []int{10, 44, 1000}}
	for b.Loop() {
		groupList(who)
	}
}

func TestParseSignal(t *testing.T) {
	good := map[string]int{"9": 9, "0": 0, "KILL": 9, "sigterm": 15, "SigHup": 1, "IOT": 6, "RTMIN": 34,
		"RTMIN+3": 37, "RTMAX-1": 63, "RTMAX": 64, "64": 64}
	for in, want := range good {
		if n, err := parseSignal(in); err != nil || n != want {
			t.Errorf("parseSignal(%q) = %d %v, want %d", in, n, err, want)
		}
	}
	for _, in := range []string{"65", "-1", "BOGUS", "", "SIG", "RTMIN+40"} {
		if _, err := parseSignal(in); err == nil {
			t.Errorf("parseSignal(%q) accepted", in)
		}
	}
}

func BenchmarkParseSignal(b *testing.B) {
	for b.Loop() {
		_, _ = parseSignal("SIGTERM")
	}
}

func TestSignalByNumberAndWidth(t *testing.T) {
	if s, ok := signalByNumber(15); !ok || s.name != "TERM" || s.desc != "Terminated" {
		t.Error("15")
	}
	if s, ok := signalByNumber(49); !ok || s.name != "RTMIN+15" {
		t.Errorf("49: %+v", s)
	}
	for _, n := range []int{0, 32, 33, 65} {
		if _, ok := signalByNumber(n); ok {
			t.Errorf("%d listed", n)
		}
	}
	if signalNameWidth(allSignals()) != 8 || signalNameWidth(nil) != 0 {
		t.Error("signalNameWidth")
	}
}

func BenchmarkSignalByNumber(b *testing.B) {
	for b.Loop() {
		signalByNumber(64)
	}
}

func BenchmarkSignalNameWidth(b *testing.B) {
	sigs := allSignals()
	for b.Loop() {
		signalNameWidth(sigs)
	}
}

func TestExprNumberReading(t *testing.T) {
	for _, s := range []string{"0", "-12", "007"} {
		if !looksLikeInteger(s) {
			t.Errorf("%q is an integer", s)
		}
	}
	for _, s := range []string{"", "-", "+1", " 1", "1a", "1.0"} {
		if looksLikeInteger(s) {
			t.Errorf("%q is no integer", s)
		}
	}
	for _, s := range []string{"", "0", "-0", "000"} {
		if !isNullString(s) {
			t.Errorf("%q is null", s)
		}
	}
	for _, s := range []string{"a", "1", "0.0", " 0", "-"} {
		if isNullString(s) {
			t.Errorf("%q is not null", s)
		}
	}
}

func BenchmarkLooksLikeInteger(b *testing.B) {
	for b.Loop() {
		looksLikeInteger("-1234567890")
	}
}

func BenchmarkIsNullString(b *testing.B) {
	for b.Loop() {
		isNullString("-000")
	}
}

func TestCompareValues(t *testing.T) {
	if compareValues(stringValue("10"), stringValue("9")) != 1 || compareValues(intValue(2), stringValue("2")) != 0 {
		t.Error("numbers compare as numbers")
	}
	if compareValues(stringValue("10"), stringValue("9a")) != -1 || compareValues(stringValue("b"), stringValue("a")) != 1 {
		t.Error("strings compare as strings")
	}
}

func BenchmarkCompareValues(b *testing.B) {
	l, r := stringValue("123456"), stringValue("123457")
	for b.Loop() {
		compareValues(l, r)
	}
}

func TestBigArith(t *testing.T) {
	a, b := big.NewInt(-7), big.NewInt(3)
	want := map[string]int64{"+": -4, "-": -10, "*": -21, "/": -2, "%": -1}
	for op, w := range want {
		if got := bigArith(op, a, b); got.Int64() != w {
			t.Errorf("-7 %s 3 = %v, want %d", op, got, w)
		}
	}
	if a.Int64() != -7 || b.Int64() != 3 {
		t.Error("an operand changed")
	}
}

func BenchmarkBigArith(b *testing.B) {
	x, y := big.NewInt(123456789), big.NewInt(987)
	for b.Loop() {
		bigArith("*", x, y)
	}
}

func TestExprMatch(t *testing.T) {
	cases := []struct{ s, re, want string }{
		{"abc", "a", "1"}, {"abc", "b", "0"}, {"abc", `a\(.\)`, "b"}, {"abc", `\(x\)`, ""}, {"aaa", "a*", "3"},
		{"héllo", "h.l", "3"}, {"abc", "^ab", "2"}, {"ab", `\(a\)\|b`, "a"},
	}
	for _, c := range cases {
		v, err := exprMatch(c.s, c.re)
		if err != nil || v.String() != c.want {
			t.Errorf("%q : %q = %q %v, want %q", c.s, c.re, v.String(), err, c.want)
		}
	}
	for _, re := range []string{`\(a\)\1`, "[", `a\{2`} {
		if _, err := exprMatch("aa", re); err == nil {
			t.Errorf("%q accepted", re)
		}
	}
}

func BenchmarkExprMatch(b *testing.B) {
	for b.Loop() {
		_, _ = exprMatch("quokka-1.2.3", `[a-z]*-\([0-9.]*\)`)
	}
}

func TestExprSubstrAndIndex(t *testing.T) {
	cases := map[[3]string]string{
		{"hello", "2", "3"}: "ell", {"hello", "4", "99"}: "lo", {"héllo", "2", "1"}: "é", {"hello", "0", "1"}: "",
		{"hello", "6", "1"}: "", {"hello", "1", "0"}: "", {"hello", "x", "1"}: "", {"hello", "1", "-1"}: "",
	}
	for in, want := range cases {
		if got := exprSubstr(in[0], in[1], in[2]); got != want {
			t.Errorf("substr %q = %q, want %q", in, got, want)
		}
	}
	if exprIndex("hello", "ol") != 3 || exprIndex("héllo", "l") != 3 || exprIndex("hello", "z") != 0 || exprIndex("", "a") != 0 {
		t.Error("exprIndex")
	}
}

func BenchmarkExprSubstr(b *testing.B) {
	for b.Loop() {
		exprSubstr("hello world", "7", "5")
	}
}

func BenchmarkExprIndex(b *testing.B) {
	for b.Loop() {
		exprIndex("hello world", "dw")
	}
}

func TestMatchArgument(t *testing.T) {
	for word, want := range map[string]string{"date": "date", "h": "hours", "sec": "seconds", "n": "ns"} {
		if got, ok := matchArgument(word, isoFormats); !ok || got != want {
			t.Errorf("%q = %q %v, want %q", word, got, ok, want)
		}
	}
	for _, word := range []string{"", "x", "secondsx"} {
		if _, ok := matchArgument(word, isoFormats); ok {
			t.Errorf("%q accepted", word)
		}
	}
	if _, ok := matchArgument("s", map[string]string{"sa": "", "sb": ""}); ok {
		t.Error("an ambiguous prefix accepted")
	}
}

func BenchmarkMatchArgument(b *testing.B) {
	for b.Loop() {
		matchArgument("sec", isoFormats)
	}
}
