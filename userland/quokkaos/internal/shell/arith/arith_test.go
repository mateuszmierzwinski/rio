package arith

import (
	"errors"
	"testing"
)

// mapVars is an in-memory Vars; readonly names refuse assignment.
type mapVars struct {
	m        map[string]string
	readonly map[string]bool
}

func (v *mapVars) Get(name string) (string, error) { return v.m[name], nil }
func (v *mapVars) Set(name, value string) error {
	if v.readonly[name] {
		return errors.New(name + ": readonly variable")
	}
	v.m[name] = value
	return nil
}

func newVars() *mapVars {
	return &mapVars{m: map[string]string{"x": "5", "y": "a", "a": "b", "b": "7"}}
}

func TestEvalValues(t *testing.T) {
	cases := map[string]int64{
		"": 0, "  ": 0, "1+2*3": 7, "(1+2)*3": 9, "-2**2": 4, "2**10": 1024, "2**3**2": 512,
		"7%3": 1, "-7/2": -3, "-9 % 4": -1, "1<<4": 16, "256>>4": 16, "1<<64": 1,
		"010": 8, "0x1f": 31, "0X1F": 31, "2#101": 5, "64#@_": 4031, "37#z": 35, "36#Z": 35, "0x": 0,
		"x": 5, "x+1": 6, "y+1": 8, "unset_var": 0, "x>3?1:0": 1, "x<3?1:0": 0,
		"!0": 1, "!5": 0, "~5": -6, "~5 ^ 3 | 8 & 12": -7, "!0 && 2 || 0": 1, "1<2==1": 1,
		"1 != 2": 1, "3 <= 3": 1, "3 >= 4": 0, "3 > 2": 1, "9223372036854775807+1": -9223372036854775808,
		"++5": 5, "--5": 5, "1, 2, 3": 3, "6&3": 2, "6|3": 7, "6^3": 5,
		"0 && 1/0": 0, "1 || 1/0": 1, "0 ? 1/0 : 4": 4, "+3": 3,
	}
	for expr, want := range cases {
		got, err := Eval(expr, newVars())
		if err != nil || got != want {
			t.Errorf("Eval(%q) = %d, %v; want %d", expr, got, err, want)
		}
	}
}

func TestEvalAssignments(t *testing.T) {
	v := newVars()
	steps := []struct {
		expr string
		want int64
	}{{"x+=2", 7}, {"x++", 7}, {"++x", 9}, {"x--", 9}, {"--x", 7}, {"x*=2", 14}, {"z=3, z*2", 6}, {"x<<=1", 28}, {"x%=5", 3}}
	for _, s := range steps {
		if got, err := Eval(s.expr, v); err != nil || got != s.want {
			t.Errorf("Eval(%q) = %d, %v; want %d", s.expr, got, err, s.want)
		}
	}
	if v.m["x"] != "3" || v.m["z"] != "3" {
		t.Fatalf("vars after: %v", v.m)
	}
}

func TestEvalErrors(t *testing.T) {
	cases := map[string]string{
		"1/0":       `division by 0 (error token is "0")`,
		"1/0 + 3":   `division by 0 (error token is "0 + 3")`,
		"5/(2-2)":   `division by 0 (error token is "(2-2)")`,
		"5%0":       `division by 0 (error token is "0")`,
		"2**-1":     `exponent less than 0 (error token is "1")`,
		" 1 + ":     `arithmetic syntax error: operand expected (error token is "+ ")`,
		"5++":       `arithmetic syntax error: operand expected (error token is "+")`,
		"1=2":       `attempted assignment to non-variable (error token is "=2")`,
		"1 ? 2":     `` + "`:'" + ` expected for conditional expression (error token is "2")`,
		"1 2":       `arithmetic syntax error in expression (error token is "2")`,
		"08":        `value too great for base (error token is "08")`,
		"y; z":      `arithmetic syntax error: invalid arithmetic operator (error token is "; z")`,
		"(1":        "missing `)' (error token is \"1\")",
		"65#1":      `invalid arithmetic base (error token is "65#1")`,
		"++":        `arithmetic syntax error: operand expected (error token is "+")`,
		"x=08, x+1": `value too great for base (error token is "08, x+1")`,
	}
	for expr, want := range cases {
		_, err := Eval(expr, newVars())
		if err == nil || err.Error() != want {
			t.Errorf("Eval(%q) error = %v; want %s", expr, err, want)
		}
	}
}

func TestEvalRecursionIsBounded(t *testing.T) {
	v := &mapVars{m: map[string]string{"r": "r+1"}}
	if _, err := Eval("r", v); err == nil {
		t.Fatal("self-referencing variable evaluated")
	}
}

func TestEvalReadonlyAssignmentFails(t *testing.T) {
	v := newVars()
	v.readonly = map[string]bool{"x": true}
	for _, expr := range []string{"x=1", "x++", "x+=1"} {
		if _, err := Eval(expr, v); err == nil {
			t.Errorf("%q assigned a readonly variable", expr)
		}
	}
}

func FuzzEval(f *testing.F) {
	for _, s := range []string{"1+2*3", "x++ + ++x", "a ? b : c", "2**62", "1<<-1", "64#zz", "((((1))))", "-9223372036854775807-1/-1"} {
		f.Add(s)
	}
	f.Fuzz(func(t *testing.T, expr string) {
		_, _ = Eval(expr, &mapVars{m: map[string]string{"a": "a+1", "b": "3"}})
	})
}

func BenchmarkEval(b *testing.B) {
	v := newVars()
	for b.Loop() {
		_, _ = Eval("(x + 3) * 2 ** 4 / 7 % 5 << 2", v)
	}
}

func BenchmarkCompute(b *testing.B) {
	for b.Loop() {
		compute("**", 3, 40)
	}
}

func BenchmarkParseNumber(b *testing.B) {
	for b.Loop() {
		parseNumber("64#Quokka")
	}
}

func TestParseNumberAndDigits(t *testing.T) {
	if v, msg := parseNumber("0777"); v != 511 || msg != "" {
		t.Fatalf("0777 = %d %q", v, msg)
	}
	if _, msg := parseNumber("2#102"); msg != msgBase {
		t.Fatalf("2#102: %q", msg)
	}
	if _, msg := parseNumber("1#0"); msg != msgInvalidBase {
		t.Fatalf("1#0: %q", msg)
	}
	if digitValue('?', 64) != -1 || digitValue('A', 64) != 36 || digitValue('A', 16) != 10 {
		t.Fatal("digitValue")
	}
	if power(2, 63) != -9223372036854775808 || power(7, 0) != 1 {
		t.Fatal("power")
	}
	if operandStart(&unaryNode{op: "-", x: &numNode{val: 1, pos: 4}, pos: 3}) != 4 {
		t.Fatal("operandStart")
	}
	if boolInt(true) != 1 || boolInt(false) != 0 {
		t.Fatal("boolInt")
	}
}

func BenchmarkDigitValue(b *testing.B) {
	for b.Loop() {
		digitValue('Z', 64)
	}
}

func BenchmarkPower(b *testing.B) {
	for b.Loop() {
		power(3, 40)
	}
}

func BenchmarkOperandStart(b *testing.B) {
	n := &unaryNode{op: "-", x: &unaryNode{op: "-", x: &numNode{pos: 2}}}
	for b.Loop() {
		operandStart(n)
	}
}

func BenchmarkBinaryOps(b *testing.B) {
	for b.Loop() {
		compute("<=", 3, 4)
	}
}

func BenchmarkBoolInt(b *testing.B) {
	for b.Loop() {
		boolInt(true)
	}
}

func BenchmarkParseDigits(b *testing.B) {
	for b.Loop() {
		parseDigits("ffffffff", 16)
	}
}
