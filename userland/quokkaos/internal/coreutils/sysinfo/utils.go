package sysinfo

import (
	"math/big"
	"regexp"
	"strconv"
	"strings"
	"unicode/utf8"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/posixre"
)

// decimalDigits is the set strings.Trim strips to test "only digits".
const decimalDigits = "0123456789"

// isEnvOptionWord reports whether w is to be read as one of env's
// options (or the -- that ends them) rather than an assignment or the
// command: "-" alone, or - and anything.
func isEnvOptionWord(w string) bool {
	return strings.HasPrefix(w, "-")
}

// lookupEnv is key's value in environ (KEY=value entries, the last one
// winning) and whether it is set at all.
func lookupEnv(environ []string, key string) (string, bool) {
	for i := len(environ) - 1; i >= 0; i-- {
		if k, v, ok := strings.Cut(environ[i], "="); ok && k == key {
			return v, true
		}
	}
	return "", false
}

// withoutVar is environ with every entry of name removed.
func withoutVar(environ []string, name string) []string {
	out := environ[:0:0]
	for _, e := range environ {
		if k, _, _ := strings.Cut(e, "="); k != name {
			out = append(out, e)
		}
	}
	return out
}

// terminator is what ends an output entry: NUL with -0, else newline.
func terminator(null bool) byte {
	if null {
		return 0
	}
	return '\n'
}

// countTrue is how many of bs are true.
func countTrue(bs ...bool) int {
	n := 0
	for _, b := range bs {
		if b {
			n++
		}
	}
	return n
}

// ompLimit is nproc's count after OpenMP's variables: OMP_NUM_THREADS (its
// first comma-separated number) replaces n, OMP_THREAD_LIMIT caps it. A
// value that is no positive number is ignored, as GNU ignores it.
func ompLimit(n uint64, numThreads, threadLimit string) uint64 {
	first, _, _ := strings.Cut(numThreads, ",")
	if v, err := strconv.ParseUint(strings.TrimSpace(first), 10, 64); err == nil && v > 0 {
		n = v
	}
	if v, err := strconv.ParseUint(strings.TrimSpace(threadLimit), 10, 64); err == nil && v > 0 {
		n = min(n, v)
	}
	return n
}

// selectFields is the uname fields to print: those chosen, in order; the
// first alone when none is; with all, every one but the processor and
// platform when they are unknown.
func selectFields(fields []string, chosen []bool, all bool) []string {
	var out []string
	for i, f := range fields {
		if all && f != unknownField || !all && chosen[i] {
			out = append(out, f)
		}
	}
	if len(out) == 0 {
		return fields[:1]
	}
	return out
}

// hostnamePart is the part of name hostname's options ask for: before the
// first dot with -s, after it with -d, all of it otherwise.
func hostnamePart(name string, o hostnameOptions) string {
	host, domain, _ := strings.Cut(name, ".")
	switch {
	case o.short:
		return host
	case o.domain:
		return domain
	}
	return name
}

// firstNameLine is a hostname file's name: its first line that is neither
// blank nor a # comment, trimmed.
func firstNameLine(data string) (string, bool) {
	for _, line := range strings.Split(data, "\n") {
		line = strings.TrimSpace(line)
		if line != "" && !strings.HasPrefix(line, "#") {
			return line, true
		}
	}
	return "", false
}

// findUser is the user named name, or with the uid name spells, as id's
// USER operand is read.
func findUser(users []coreutils.User, name string) (coreutils.User, bool) {
	for _, u := range users {
		if u.Name == name {
			return u, true
		}
	}
	if uid, err := strconv.Atoi(name); err == nil {
		for _, u := range users {
			if u.UID == uid {
				return u, true
			}
		}
	}
	return coreutils.User{}, false
}

// memberGroups is the gid of every group that lists name as a member.
func memberGroups(groups []coreutils.Group, name string) []int {
	var gids []int
	for _, g := range groups {
		for _, m := range g.Members {
			if m == name {
				gids = append(gids, g.GID)
				break
			}
		}
	}
	return gids
}

// nameOfUID is uid's user name; its number and false when none is listed.
func nameOfUID(users []coreutils.User, uid int) (string, bool) {
	for _, u := range users {
		if u.UID == uid {
			return u.Name, true
		}
	}
	return strconv.Itoa(uid), false
}

// nameOfGID is gid's group name; its number and false when none is listed.
func nameOfGID(groups []coreutils.Group, gid int) (string, bool) {
	for _, g := range groups {
		if g.GID == gid {
			return g.Name, true
		}
	}
	return strconv.Itoa(gid), false
}

// groupList is the identity's groups as id and groups print them: the
// real group, the effective one, then the supplementary ones, each once.
func groupList(who identity) []int {
	seen := map[int]bool{}
	var out []int
	for _, g := range append([]int{who.gid, who.egid}, who.groups...) {
		if !seen[g] {
			seen[g] = true
			out = append(out, g)
		}
	}
	return out
}

// parseSignal is a signal's number from its name (with or without SIG,
// any case), a real-time name (RTMIN+n, RTMAX-n) or its number (0 to 64).
func parseSignal(s string) (int, error) {
	if n, err := strconv.Atoi(s); err == nil {
		if n < 0 || n > sigRTMax {
			return 0, errInvalidSignal
		}
		return n, nil
	}
	name := strings.TrimPrefix(strings.ToUpper(s), "SIG")
	if n, ok := signalAliases[name]; ok {
		return n, nil
	}
	for _, sig := range allSignals() {
		if sig.name == name {
			return sig.num, nil
		}
	}
	return 0, errInvalidSignal
}

// signalByNumber is the signal numbered n.
func signalByNumber(n int) (signalInfo, bool) {
	for _, sig := range allSignals() {
		if sig.num == n {
			return sig, true
		}
	}
	return signalInfo{}, false
}

// signalNameWidth is the longest name among sigs, -L's column width.
func signalNameWidth(sigs []signalInfo) int {
	w := 0
	for _, s := range sigs {
		w = max(w, len(s.name))
	}
	return w
}

// looksLikeInteger reports whether s is an integer as expr reads one: an
// optional minus and at least one digit, nothing else.
func looksLikeInteger(s string) bool {
	digits := strings.TrimPrefix(s, "-")
	return digits != "" && strings.Trim(digits, decimalDigits) == ""
}

// isNullString reports whether s is expr's false: empty, or a zero ("0",
// "-0", "000").
func isNullString(s string) bool {
	return s == "" || looksLikeInteger(s) && strings.Trim(strings.TrimPrefix(s, "-"), "0") == ""
}

// compareValues compares two of expr's values: as numbers when both are
// integers, otherwise as strings. The result is -1, 0 or 1.
func compareValues(l, r exprValue) int {
	a, okA := l.integer()
	b, okB := r.integer()
	if okA && okB {
		return a.Cmp(b)
	}
	return strings.Compare(l.String(), r.String())
}

// bigArith is a op b for + - * / %, / and % truncating as C's do. The
// caller has refused a zero divisor.
func bigArith(op string, a, b *big.Int) *big.Int {
	switch op {
	case "+":
		return new(big.Int).Add(a, b)
	case "-":
		return new(big.Int).Sub(a, b)
	case "*":
		return new(big.Int).Mul(a, b)
	case "/":
		return new(big.Int).Quo(a, b)
	}
	return new(big.Int).Rem(a, b)
}

// exprMatch is STRING : REGEX. The pattern is a BRE anchored at the start
// (internal/posixre, so linear in time); with a \(…\) group the result is
// the group's text ("" on no match), otherwise the number of characters
// matched.
func exprMatch(s, pattern string) (exprValue, error) {
	translated, err := posixre.Translate(pattern, posixre.Options{})
	if err != nil {
		return exprValue{}, syntaxError(err.Error())
	}
	re, err := regexp.Compile(`^(?:` + translated + `)`)
	if err != nil {
		return exprValue{}, syntaxError("invalid regular expression: " + pattern)
	}
	re.Longest()
	m := re.FindStringSubmatchIndex(s)
	switch {
	case re.NumSubexp() > 0 && (m == nil || m[2] < 0):
		return stringValue(""), nil
	case re.NumSubexp() > 0:
		return stringValue(s[m[2]:m[3]]), nil
	case m == nil:
		return intValue(0), nil
	}
	return intValue(int64(utf8.RuneCountInString(s[:m[1]]))), nil
}

// exprSubstr is substr's result: length characters of s from pos (from
// 1); "" when either is not a positive integer or pos is past the end.
func exprSubstr(s, pos, length string) string {
	p, errP := strconv.Atoi(pos)
	n, errN := strconv.Atoi(length)
	runes := []rune(s)
	if errP != nil || errN != nil || p < 1 || n < 1 || p > len(runes) {
		return ""
	}
	return string(runes[p-1 : p-1+min(n, len(runes)-p+1)])
}

// exprIndex is index's result: the position (from 1) of the first
// character of s that is among chars, 0 when none is.
func exprIndex(s, chars string) int {
	for i, r := range []rune(s) {
		if strings.ContainsRune(chars, r) {
			return i + 1
		}
	}
	return 0
}

// matchArgument is the key of keys that word names: the key itself, or a
// prefix of exactly one key, as GNU's argmatch accepts.
func matchArgument(word string, keys map[string]string) (string, bool) {
	if _, ok := keys[word]; ok {
		return word, true
	}
	found := ""
	for k := range keys {
		if word != "" && strings.HasPrefix(k, word) {
			if found != "" {
				return "", false
			}
			found = k
		}
	}
	return found, found != ""
}

// nohupOutCandidates are the files nohup appends a terminal's output to,
// in the order it tries them: nohup.out, then $HOME/nohup.out when HOME is
// set.
func nohupOutCandidates(environ []string) []string {
	files := []string{"nohup.out"}
	if home, ok := lookupEnv(environ, "HOME"); ok && home != "" {
		files = append(files, strings.TrimSuffix(home, "/")+"/nohup.out")
	}
	return files
}
