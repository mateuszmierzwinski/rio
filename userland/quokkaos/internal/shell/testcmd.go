package shell

import (
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"strconv"
	"strings"
)

// unaryTest is one `test -x arg` primary.
type unaryTest interface {
	test(s *Shell, arg string) (bool, error)
}

// binaryTest is one `test a op b` primary.
type binaryTest interface {
	test(s *Shell, a, b string) (bool, error)
}

// cmpSet is which orderings of two values a comparison accepts.
type cmpSet struct{ lt, eq, gt bool }

// unaryTests are the unary primaries.
var unaryTests = map[string]unaryTest{
	"-n": strTest{}, "-z": strTest{empty: true}, "-e": existsTest{}, "-s": sizeTest{},
	"-f": typeTest{}, "-d": typeTest{want: fs.ModeDir}, "-h": typeTest{want: fs.ModeSymlink, lstat: true},
	"-L": typeTest{want: fs.ModeSymlink, lstat: true}, "-p": typeTest{want: fs.ModeNamedPipe},
	"-S": typeTest{want: fs.ModeSocket}, "-b": typeTest{want: fs.ModeDevice},
	"-c": typeTest{want: fs.ModeDevice | fs.ModeCharDevice}, "-u": bitTest{bit: fs.ModeSetuid},
	"-g": bitTest{bit: fs.ModeSetgid}, "-k": bitTest{bit: fs.ModeSticky},
	"-r": accessTest{mode: 4}, "-w": accessTest{mode: 2}, "-x": accessTest{mode: 1}, "-t": ttyTest{},
}

// binaryTests are the binary primaries.
var binaryTests = map[string]binaryTest{
	"=": strCmp{cmpSet{eq: true}}, "==": strCmp{cmpSet{eq: true}}, "!=": strCmp{cmpSet{lt: true, gt: true}},
	"<": strCmp{cmpSet{lt: true}}, ">": strCmp{cmpSet{gt: true}},
	"-eq": intCmp{cmpSet{eq: true}}, "-ne": intCmp{cmpSet{lt: true, gt: true}},
	"-lt": intCmp{cmpSet{lt: true}}, "-le": intCmp{cmpSet{lt: true, eq: true}},
	"-gt": intCmp{cmpSet{gt: true}}, "-ge": intCmp{cmpSet{gt: true, eq: true}},
	"-nt": timeCmp{newer: true}, "-ot": timeCmp{}, "-ef": sameFileCmp{},
}

type testCmd struct{ bracket bool }

func (t testCmd) Help() string {
	if t.bracket {
		return "[ expr ]            evaluate a condition (as test)"
	}
	return "test expr           evaluate a condition: files, strings, integers"
}

// Run evaluates the expression: status 0 true, 1 false, 2 an error.
func (t testCmd) Run(s *Shell, args []string, _, _ io.Writer) int {
	ops := args[1:]
	if t.bracket {
		if len(ops) == 0 || ops[len(ops)-1] != "]" {
			s.errorf("[: missing `]'")
			return 2
		}
		ops = ops[:len(ops)-1]
	}
	ok, err := (&testParser{s: s, args: ops}).evaluate()
	if err != nil {
		s.errorf(msgNamed, args[0], err)
		return 2
	}
	return boolStatus(ok)
}

// testParser evaluates test's arguments: by POSIX's rules on the argument
// count up to four, by precedence (! over -a over -o) beyond.
type testParser struct {
	s    *Shell
	args []string
	i    int
}

// evaluate applies the argument-count rules, then the general grammar.
func (p *testParser) evaluate() (bool, error) {
	a := p.args
	switch {
	case len(a) == 0:
		return false, nil
	case len(a) == 1:
		return a[0] != "", nil
	case len(a) == 2:
		return p.two(a)
	case len(a) == 3:
		return p.three(a)
	case len(a) == 4 && a[0] == "!":
		ok, err := p.three(a[1:])
		return !ok, err
	case len(a) == 4 && a[0] == "(" && a[3] == ")":
		return p.two(a[1:3])
	}
	return p.general()
}

// two is `! s` or a unary primary.
func (p *testParser) two(a []string) (bool, error) {
	if a[0] == "!" {
		return a[1] == "", nil
	}
	if u, ok := unaryTests[a[0]]; ok {
		return u.test(p.s, a[1])
	}
	return false, fmt.Errorf("%s: unary operator expected", a[0])
}

// three is a binary primary, `! two`, `( s )`, or -a/-o of two strings.
func (p *testParser) three(a []string) (bool, error) {
	if b, ok := binaryTests[a[1]]; ok {
		return b.test(p.s, a[0], a[2])
	}
	switch {
	case a[1] == "-a":
		return a[0] != "" && a[2] != "", nil
	case a[1] == "-o":
		return a[0] != "" || a[2] != "", nil
	case a[0] == "!":
		ok, err := p.two(a[1:])
		return !ok, err
	case a[0] == "(" && a[2] == ")":
		return a[1] != "", nil
	}
	return false, fmt.Errorf("%s: binary operator expected", a[1])
}

// general parses the whole argument list as an expression.
func (p *testParser) general() (bool, error) {
	ok, err := p.or()
	if err == nil && p.i < len(p.args) {
		err = errors.New("too many arguments")
	}
	return ok, err
}

// peek is the next argument, "" at the end.
func (p *testParser) peek() string {
	if p.i < len(p.args) {
		return p.args[p.i]
	}
	return ""
}

// or is and-expressions joined by -o.
func (p *testParser) or() (bool, error) {
	l, err := p.and()
	for err == nil && p.peek() == "-o" && p.i+1 < len(p.args) {
		p.i++
		var r bool
		r, err = p.and()
		l = l || r
	}
	return l, err
}

// and is not-expressions joined by -a.
func (p *testParser) and() (bool, error) {
	l, err := p.not()
	for err == nil && p.peek() == "-a" && p.i+1 < len(p.args) {
		p.i++
		var r bool
		r, err = p.not()
		l = l && r
	}
	return l, err
}

// not is a primary, negated by each leading !.
func (p *testParser) not() (bool, error) {
	if p.peek() == "!" && p.i+1 < len(p.args) {
		p.i++
		ok, err := p.not()
		return !ok, err
	}
	return p.primary()
}

// primary is ( expr ), a binary or unary primary, or a lone string.
func (p *testParser) primary() (bool, error) {
	a := p.args[p.i:]
	switch {
	case len(a) == 0:
		return false, errors.New("argument expected")
	case a[0] == "(":
		return p.group()
	case len(a) >= 3 && binaryTests[a[1]] != nil:
		p.i += 3
		return binaryTests[a[1]].test(p.s, a[0], a[2])
	case len(a) >= 2 && unaryTests[a[0]] != nil:
		p.i += 2
		return unaryTests[a[0]].test(p.s, a[1])
	}
	p.i++
	return a[0] != "", nil
}

// group is ( expr ).
func (p *testParser) group() (bool, error) {
	p.i++
	ok, err := p.or()
	if err != nil {
		return false, err
	}
	if p.peek() != ")" {
		return false, errors.New("`)' expected")
	}
	p.i++
	return ok, nil
}

type (
	strTest    struct{ empty bool }
	existsTest struct{}
	sizeTest   struct{}
	typeTest   struct {
		want  fs.FileMode
		lstat bool
	}
	bitTest     struct{ bit fs.FileMode }
	accessTest  struct{ mode uint32 }
	ttyTest     struct{}
	strCmp      struct{ ok cmpSet }
	intCmp      struct{ ok cmpSet }
	timeCmp     struct{ newer bool }
	sameFileCmp struct{}
)

func (t strTest) test(_ *Shell, arg string) (bool, error) { return (arg == "") == t.empty, nil }

func (existsTest) test(s *Shell, arg string) (bool, error) {
	_, err := s.fs.Stat(s.abs(arg))
	return err == nil, nil
}

func (sizeTest) test(s *Shell, arg string) (bool, error) {
	fi, err := s.fs.Stat(s.abs(arg))
	return err == nil && fi.Size() > 0, nil
}

func (t typeTest) test(s *Shell, arg string) (bool, error) {
	stat := s.fs.Stat
	if t.lstat {
		stat = s.fs.Lstat
	}
	fi, err := stat(s.abs(arg))
	return err == nil && fi.Mode().Type() == t.want, nil
}

func (t bitTest) test(s *Shell, arg string) (bool, error) {
	fi, err := s.fs.Stat(s.abs(arg))
	return err == nil && fi.Mode()&t.bit != 0, nil
}

func (t accessTest) test(s *Shell, arg string) (bool, error) {
	return s.fs.Access(s.abs(arg), t.mode), nil
}

// test of -t fd: the descriptor is open on a character device, which is
// what a terminal is to this shell.
func (ttyTest) test(s *Shell, arg string) (bool, error) {
	n, err := strconv.Atoi(arg)
	if err != nil || n < 0 || n >= maxFds || s.fds[n] == nil || s.fds[n].file == nil {
		return false, nil
	}
	fi, err := s.fds[n].file.Stat()
	return err == nil && fi.Mode()&os.ModeCharDevice != 0, nil
}

func (c strCmp) test(_ *Shell, a, b string) (bool, error) {
	return c.ok.accepts(strings.Compare(a, b)), nil
}

// test compares integers; a non-integer is an error.
func (c intCmp) test(_ *Shell, a, b string) (bool, error) {
	x, err := testInt(a)
	if err != nil {
		return false, err
	}
	y, err := testInt(b)
	if err != nil {
		return false, err
	}
	return c.ok.accepts(compareInts(x, y)), nil
}

// test compares modification times; a missing file is older than any.
func (c timeCmp) test(s *Shell, a, b string) (bool, error) {
	if !c.newer {
		a, b = b, a
	}
	fa, errA := s.fs.Stat(s.abs(a))
	fb, errB := s.fs.Stat(s.abs(b))
	switch {
	case errA != nil:
		return false, nil
	case errB != nil:
		return true, nil
	}
	return fa.ModTime().After(fb.ModTime()), nil
}

func (sameFileCmp) test(s *Shell, a, b string) (bool, error) {
	fa, errA := s.fs.Stat(s.abs(a))
	fb, errB := s.fs.Stat(s.abs(b))
	return errA == nil && errB == nil && os.SameFile(fa, fb), nil
}

// accepts reports whether the set holds a comparison result (-1, 0, 1).
func (c cmpSet) accepts(r int) bool {
	return r < 0 && c.lt || r == 0 && c.eq || r > 0 && c.gt
}

// testInt reads an integer operand: optional blanks and sign, then digits.
func testInt(s string) (int64, error) {
	v, err := strconv.ParseInt(strings.TrimSpace(s), 10, 64)
	if err != nil {
		return 0, fmt.Errorf("%s: integer expected", s)
	}
	return v, nil
}

// compareInts is -1, 0 or 1.
func compareInts(x, y int64) int {
	switch {
	case x < y:
		return -1
	case x > y:
		return 1
	}
	return 0
}
