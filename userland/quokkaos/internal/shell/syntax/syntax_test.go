package syntax

import (
	"errors"
	"io"
	"strings"
	"testing"
)

// mustParse parses src or fails the test.
func mustParse(t *testing.T, src string) []*Stmt {
	t.Helper()
	stmts, err := Parse(src, Config{})
	if err != nil {
		t.Fatalf("Parse(%q): %v", src, err)
	}
	return stmts
}

// simpleAt is the i-th statement's first command, as a simple command.
func simpleAt(t *testing.T, stmts []*Stmt, i int) *SimpleCommand {
	t.Helper()
	sc, ok := stmts[i].AndOr.Pipelines[0].Cmds[0].(*SimpleCommand)
	if !ok {
		t.Fatalf("statement %d is %T", i, stmts[i].AndOr.Pipelines[0].Cmds[0])
	}
	return sc
}

func TestSimpleCommandsAndLists(t *testing.T) {
	stmts := mustParse(t, "A=1 B=x$y echo hi 'a b' >out 2>&1 & false || true && :\n\necho done # comment")
	if len(stmts) != 3 || !stmts[0].Background || stmts[2].Line != 3 {
		t.Fatalf("statements %d, bg %v, line %d", len(stmts), stmts[0].Background, stmts[2].Line)
	}
	sc := simpleAt(t, stmts, 0)
	if len(sc.Assigns) != 2 || sc.Assigns[1].Name != "B" || len(sc.Args) != 3 || len(sc.Redirs) != 2 {
		t.Fatalf("%+v", sc)
	}
	if r := sc.Redirs[1]; r.Fd != 2 || r.Op != RedirDupOut {
		t.Fatalf("2>&1 is %+v", r)
	}
	if ops := stmts[1].AndOr.Ops; len(ops) != 2 || ops[0] != "||" || ops[1] != "&&" {
		t.Fatalf("ops %v", ops)
	}
}

func TestCompoundCommands(t *testing.T) {
	src := `if a; then b; elif c; then d; else e; fi
while x; do y; done
until x; do y; done
for i in 1 2 3; do echo $i; done
for i; do :; done
for i
do :; done
case $x in (a|b) one;; *) two ;; esac
{ a; b; } > f
( a; b )
f() { echo $1; }
! a | b | c`
	stmts := mustParse(t, src)
	if len(stmts) != 11 {
		t.Fatalf("%d statements", len(stmts))
	}
	ic := stmts[0].AndOr.Pipelines[0].Cmds[0].(*CompoundCommand).Body.(*IfClause)
	if len(ic.Branches) != 2 || ic.Else == nil {
		t.Fatalf("if: %+v", ic)
	}
	if fc := stmts[3].AndOr.Pipelines[0].Cmds[0].(*CompoundCommand).Body.(*ForClause); !fc.InList || len(fc.Items) != 3 {
		t.Fatalf("for: %+v", fc)
	}
	if fc := stmts[4].AndOr.Pipelines[0].Cmds[0].(*CompoundCommand).Body.(*ForClause); fc.InList {
		t.Fatal("for i; is not a list")
	}
	cc := stmts[6].AndOr.Pipelines[0].Cmds[0].(*CompoundCommand).Body.(*CaseClause)
	if len(cc.Items) != 2 || len(cc.Items[0].Patterns) != 2 {
		t.Fatalf("case: %+v", cc)
	}
	if bg := stmts[7].AndOr.Pipelines[0].Cmds[0].(*CompoundCommand); len(bg.Redirs) != 1 {
		t.Fatal("brace group redirection")
	}
	if fd, ok := stmts[9].AndOr.Pipelines[0].Cmds[0].(*FuncDecl); !ok || fd.Name != "f" {
		t.Fatal("function")
	}
	if pl := stmts[10].AndOr.Pipelines[0]; !pl.Negated || len(pl.Cmds) != 3 {
		t.Fatalf("pipeline %+v", pl)
	}
}

func TestReservedWordsOnlyInCommandPosition(t *testing.T) {
	sc := simpleAt(t, mustParse(t, "echo if then fi { }"), 0)
	if len(sc.Args) != 6 {
		t.Fatalf("%d args", len(sc.Args))
	}
	if _, err := Parse("echo a; fi", Config{}); err == nil {
		t.Fatal("fi accepted as a command")
	}
}

func TestWordParts(t *testing.T) {
	sc := simpleAt(t, mustParse(t, `echo a"b $c ${d:-e f}"'g'\h $(i j) `+"`k`"+` $((1+$l)) ${#m} ${n##*/} $1 $@ ${10}`), 0)
	parts := sc.Args[1].Parts
	if _, ok := parts[0].(*Lit); !ok {
		t.Fatalf("%T", parts[0])
	}
	dq := parts[1].(*DoubleQuoted)
	pe := dq.Parts[3].(*ParamExp)
	if pe.Name != "d" || pe.Op != ParamDefault || !pe.Colon {
		t.Fatalf("%+v", pe)
	}
	if _, ok := parts[2].(*Quoted); !ok {
		t.Fatalf("%T", parts[2])
	}
	checks := []struct {
		i    int
		want string
	}{{2, "*syntax.CmdSubst"}, {3, "*syntax.CmdSubst"}, {4, "*syntax.ArithExp"}}
	for _, c := range checks {
		if got := typeName(sc.Args[c.i].Parts[0]); got != c.want {
			t.Errorf("arg %d: %s", c.i, got)
		}
	}
	if pe := sc.Args[5].Parts[0].(*ParamExp); pe.Op != ParamLength || pe.Name != "m" {
		t.Fatalf("${#m}: %+v", pe)
	}
	if pe := sc.Args[6].Parts[0].(*ParamExp); pe.Op != ParamTrimPrefixLong {
		t.Fatalf("${n##*/}: %+v", pe)
	}
	if pe := sc.Args[9].Parts[0].(*ParamExp); pe.Name != "10" {
		t.Fatalf("${10}: %+v", pe)
	}
}

// typeName is a part's dynamic type, for messages.
func typeName(p WordPart) string {
	switch p.(type) {
	case *CmdSubst:
		return "*syntax.CmdSubst"
	case *ArithExp:
		return "*syntax.ArithExp"
	}
	return "other"
}

func TestHereDocuments(t *testing.T) {
	stmts := mustParse(t, "cat <<EOF; cat <<-'E2'\nhello $x\nEOF\n\t\tliteral $y\n\tE2\necho after\n")
	sc := simpleAt(t, stmts, 0)
	body := sc.Redirs[0].HereDoc
	if len(body.Parts) != 3 {
		t.Fatalf("body parts %d", len(body.Parts))
	}
	lit := simpleAt(t, stmts, 1).Redirs[0].HereDoc.Parts[0].(*Quoted)
	if lit.Value != "literal $y\n" {
		t.Fatalf("quoted body %q", lit.Value)
	}
	if simpleAt(t, stmts, 2).Line != 6 {
		t.Fatalf("line after heredocs %d", simpleAt(t, stmts, 2).Line)
	}
	p := NewParser("cat <<EOF\nno end", Config{})
	if _, err := p.parseAll(); err != nil || len(p.Warnings()) != 1 {
		t.Fatalf("unterminated: %v %v", err, p.Warnings())
	}
	_, err := NewParser("cat <<EOF\nno end", Config{Interactive: true}).parseAll()
	var se *Error
	if !errors.As(err, &se) || !se.Incomplete {
		t.Fatalf("interactive unterminated: %v", err)
	}
}

func TestErrorsCarryLinesAndBashMessages(t *testing.T) {
	cases := []struct {
		src, msg   string
		line       int
		incomplete bool
	}{
		{"echo a; fi; echo b", "syntax error near unexpected token `fi'", 1, false},
		{"if true; then echo x", "syntax error: unexpected end of file from `if' command on line 1", 1, true},
		{"if true; then\nwhile :; do\necho\n", "syntax error: unexpected end of file from `while' command on line 2", 4, true},
		{"echo 'open", "unexpected EOF while looking for matching `''", 1, true},
		{"echo \"open", "unexpected EOF while looking for matching `\"'", 1, true},
		{"echo $(true", "unexpected EOF while looking for matching `)'", 1, true},
		{"\n\n( )", "syntax error near unexpected token `)'", 3, false},
		{"| x", "syntax error near unexpected token `|'", 1, false},
		{"case x in a) ;; b esac", "syntax error near unexpected token `esac'", 1, false},
		{"f() echo", "syntax error near unexpected token `echo'", 1, false},
		{"for 1 in a; do :; done", "syntax error near unexpected token `1'", 1, false},
		{"echo 999>x", "999: file descriptor out of range", 1, false},
	}
	for _, c := range cases {
		_, err := Parse(c.src, Config{})
		var se *Error
		if !errors.As(err, &se) || se.Msg != c.msg || se.Line != c.line || se.Incomplete != c.incomplete {
			t.Errorf("Parse(%q) = %#v; want %q line %d incomplete %v", c.src, err, c.msg, c.line, c.incomplete)
		}
	}
}

func TestNextRunsLineByLine(t *testing.T) {
	p := NewParser("echo one\necho a; fi\n", Config{})
	if stmts, err := p.Next(); err != nil || len(stmts) != 1 {
		t.Fatalf("first line: %v %v", stmts, err)
	}
	if _, err := p.Next(); err == nil {
		t.Fatal("second line parsed")
	}
	if _, err := NewParser("  \n# only a comment\n", Config{}).Next(); err != io.EOF {
		t.Fatalf("empty source: %v", err)
	}
}

func TestNestingDepthIsBounded(t *testing.T) {
	deep := strings.Repeat("(", 10000) + strings.Repeat(")", 10000)
	if _, err := Parse(deep, Config{}); err == nil || !strings.Contains(err.Error(), "too deep") {
		t.Fatalf("deep subshells: %v", err)
	}
	subst := strings.Repeat("$(", 5000) + strings.Repeat(")", 5000)
	if _, err := Parse("echo "+subst, Config{}); err == nil {
		t.Fatal("deep substitutions accepted")
	}
	if _, err := Parse("echo "+strings.Repeat("${x:-", 5000), Config{}); err == nil {
		t.Fatal("deep parameter words accepted")
	}
}

func TestArithmeticOrSubshell(t *testing.T) {
	sc := simpleAt(t, mustParse(t, "echo $((1 + (2*3))) $( (echo a); (echo b) )"), 0)
	if _, ok := sc.Args[1].Parts[0].(*ArithExp); !ok {
		t.Fatal("$(( … )) is arithmetic")
	}
	if _, ok := sc.Args[2].Parts[0].(*CmdSubst); !ok {
		t.Fatal("$( (…); (…) ) is a command substitution")
	}
}

func FuzzParse(f *testing.F) {
	for _, s := range []string{
		"if a; then b; fi", "case $x in a|b) c;; esac", "f() { local x=${1:-y}; }", "cat <<-EOF\n\tx $y\n\tEOF\n",
		"echo \"$(echo `echo ${x#*/}`)\" $((1+2)) 2>&1 >/dev/null", "for i in *; do [ -f \"$i\" ] && break; done &",
	} {
		f.Add(s)
	}
	f.Fuzz(func(t *testing.T, src string) {
		_, _ = Parse(src, Config{})
		_, _ = Parse(src, Config{Interactive: true})
	})
}

func BenchmarkParse(b *testing.B) {
	src := strings.Repeat("if [ -n \"${x:-}\" ]; then echo \"$x\" | while read l; do case $l in a*) :;; esac; done; fi\n", 20)
	for b.Loop() {
		_, _ = Parse(src, Config{})
	}
}

func TestUtils(t *testing.T) {
	if !isName("_a1") || isName("1a") || isName("") || isName("a-b") {
		t.Fatal("isName")
	}
	if !isAllDigits("123") || isAllDigits("") || isAllDigits("1a") {
		t.Fatal("isAllDigits")
	}
	if arithEnd("1+(2)))", 0) != 5 || arithEnd("a); (b)", 0) != -1 || arithEnd("(", 0) != -1 {
		t.Fatal("arithEnd")
	}
	if sourceLine("a\nb\nc", 2) != "b" || sourceLine("a", 5) != "" {
		t.Fatal("sourceLine")
	}
	if a := assignment(&Word{Parts: []WordPart{&Lit{Value: "X="}}}); a == nil || a.Name != "X" || len(a.Value.Parts) != 0 {
		t.Fatal("empty assignment")
	}
	if assignment(&Word{Parts: []WordPart{&Quoted{Value: "X=1"}}}) != nil || assignment(&Word{}) != nil {
		t.Fatal("quoted name is not an assignment")
	}
	if l, ok := literal(&Word{Parts: []WordPart{&Lit{Value: "fi"}}}); !ok || l != "fi" {
		t.Fatal("literal")
	}
	if unterminated('`') != "unexpected EOF while looking for matching ``'" {
		t.Fatal("unterminated")
	}
}

func BenchmarkIsName(b *testing.B) {
	for b.Loop() {
		isName("command_background")
	}
}

func BenchmarkArithEnd(b *testing.B) {
	for b.Loop() {
		arithEnd("1 + (2 * (3 - x)) ))", 0)
	}
}

func BenchmarkAssignment(b *testing.B) {
	w := &Word{Parts: []WordPart{&Lit{Value: "pidfile=/run/"}, &ParamExp{Name: "x"}}}
	for b.Loop() {
		assignment(w)
	}
}

func BenchmarkSourceLine(b *testing.B) {
	src := strings.Repeat("echo line\n", 100)
	for b.Loop() {
		sourceLine(src, 90)
	}
}

func BenchmarkLiteral(b *testing.B) {
	w := &Word{Parts: []WordPart{&Lit{Value: "esac"}}}
	for b.Loop() {
		literal(w)
	}
}

func BenchmarkIsAllDigits(b *testing.B) {
	for b.Loop() {
		isAllDigits("1234")
	}
}

func BenchmarkUnterminated(b *testing.B) {
	for b.Loop() {
		unterminated('"')
	}
}

func TestUnsupportedParameterFormFailsWhenRun(t *testing.T) {
	sc := simpleAt(t, mustParse(t, "x=${a/b} y"), 0)
	pe, ok := sc.Assigns[0].Value.Parts[0].(*ParamExp)
	if !ok || pe.Op != ParamBad || pe.Name != "a/b" {
		t.Fatalf("${a/b} parsed as %+v", sc.Assigns[0].Value.Parts[0])
	}
	if _, err := Parse("x=${a/b", Config{}); err == nil {
		t.Fatal("an unclosed ${ parsed")
	}
}
