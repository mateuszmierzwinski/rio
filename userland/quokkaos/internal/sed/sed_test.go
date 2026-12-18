package sed

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// sedCase is one run of sed and what GNU sed prints for it.
type sedCase struct {
	name, stdin string
	args        []string
	out         string
}

// runCases runs each case on a fresh bench and checks its output exactly.
func runCases(t *testing.T, cases []sedCase) {
	t.Helper()
	for _, c := range cases {
		b := coretest.NewBench()
		r := b.Run(sedTool{}, c.stdin, c.args...)
		if r.Out != c.out || r.Status != 0 {
			t.Errorf("%s: sed %q\n got %q (status %d, err %q)\nwant %q", c.name, c.args, r.Out, r.Status, r.Err, c.out)
		}
	}
}

const five = "1\n2\n3\n4\n5\n"

func TestBasicCommands(t *testing.T) {
	runCases(t, []sedCase{
		{"print", "a\nb\n", []string{"p"}, "a\na\nb\nb\n"},
		{"quiet", "a\nb\n", []string{"-n", "p"}, "a\nb\n"},
		{"quiet long", "a\nb\n", []string{"--quiet", "2p"}, "b\n"},
		{"silent", "a\nb\n", []string{"--silent", "1p"}, "a\n"},
		{"hash n", "a\nb\n", []string{"#n\n2p"}, "b\n"},
		{"hash n not first", "a\n", []string{"-e", "p", "-e", "#n"}, "a\na\n"},
		{"delete", five, []string{"2d"}, "1\n3\n4\n5\n"},
		{"last", five, []string{"-n", "$p"}, "5\n"},
		{"line number", "a\nb\n", []string{"="}, "1\na\n2\nb\n"},
		{"count lines", five, []string{"-n", "$="}, "5\n"},
		{"quit", five, []string{"2q"}, "1\n2\n"},
		{"Quit", five, []string{"2Q"}, "1\n"},
		{"zap", "abc\n", []string{"z"}, "\n"},
		{"y", "hello\n", []string{"y/abcdefghij/ABCDEFGHIJ/"}, "HEllo\n"},
		{"y escapes", "a/b\\c\n", []string{`y/\/\\/|-/`}, "a|b-c\n"},
		{"y utf8", "zażółć\n", []string{"y/żółć/zolc/"}, "zazolc\n"},
		{"F", "x\n", []string{"F"}, "-\nx\n"},
		{"empty script", "a\n", []string{""}, "a\n"},
		{"comments", "a\n", []string{"# hi\np # there\n"}, "a\na\n"},
		{"semicolons", "a\n", []string{";;p;;p;"}, "a\na\na\n"},
	})
}

func TestAddresses(t *testing.T) {
	runCases(t, []sedCase{
		{"range", five, []string{"-n", "2,4p"}, "2\n3\n4\n"},
		{"range to last", five, []string{"-n", "3,$p"}, "3\n4\n5\n"},
		{"step", five, []string{"-n", "1~2p"}, "1\n3\n5\n"},
		{"step from 0", five, []string{"-n", "0~2p"}, "2\n4\n"},
		{"step 0", five, []string{"-n", "3~0p"}, "3\n"},
		{"plus", five, []string{"-n", "2,+2p"}, "2\n3\n4\n"},
		{"tilde", five, []string{"-n", "2,~4p"}, "2\n3\n4\n"},
		{"tilde on multiple", five, []string{"-n", "4,~4p"}, "4\n"},
		{"backwards range", five, []string{"-n", "4,2p"}, "4\n"},
		{"regex", "apple\nbanana\ncherry\n", []string{"-n", "/an/p"}, "banana\n"},
		{"regex range", "a\nstart\nb\nend\nc\n", []string{"-n", "/start/,/end/p"}, "start\nb\nend\n"},
		{"regex range repeats", "x\ny\nx\ny\n", []string{"-n", "/x/,/y/p"}, "x\ny\nx\ny\n"},
		{"range end same line", "ab\nc\nb\n", []string{"-n", "/a/,/b/p"}, "ab\nc\nb\n"},
		{"zero range", "ab\nc\nb\n", []string{"-n", "0,/b/p"}, "ab\n"},
		{"custom delimiter", "a/b\nc\n", []string{"-n", `\,a/b,p`}, "a/b\n"},
		{"escaped delimiter", "a%b\nc\n", []string{"-n", `\%a\%b%p`}, "a%b\n"},
		{"I flag", "ABC\nx\n", []string{"-n", "/abc/Ip"}, "ABC\n"},
		{"negate", five, []string{"2,4!d"}, "2\n3\n4\n"},
		{"negate spaced", five, []string{"-n", "1! p"}, "2\n3\n4\n5\n"},
		{"empty regex reuses", "foo\nbar\n", []string{"-n", "/foo/{//p}"}, "foo\n"},
		{"s empty regex", "foo bar\n", []string{"/o/s//0/g"}, "f00 bar\n"},
		{"dollar range", five, []string{"$!d"}, "5\n"},
		{"M flag", "a\nb\n", []string{"-n", "N;/^b$/Mp"}, "a\nb\n"},
		{"no M flag", "a\nb\n", []string{"-n", "N;/^b$/p"}, ""},
		{"spaces around comma", five, []string{"-n", "2 , 3 p"}, "2\n3\n"},
	})
}

func TestSubstitute(t *testing.T) {
	runCases(t, []sedCase{
		{"first", "aaa\n", []string{"s/a/b/"}, "baa\n"},
		{"global", "aaa\n", []string{"s/a/b/g"}, "bbb\n"},
		{"nth", "aaaa\n", []string{"s/a/b/3"}, "aaba\n"},
		{"nth global", "aaaa\n", []string{"s/a/b/2g"}, "abbb\n"},
		{"nth missing", "aa\n", []string{"s/a/b/3"}, "aa\n"},
		{"ampersand", "hello\n", []string{"s/l*/[&]/g"}, "[]h[]e[ll]o[]\n"},
		{"escaped ampersand", "a\n", []string{`s/a/\&/`}, "&\n"},
		{"groups", "john smith\n", []string{`s/\(\w*\) \(\w*\)/\2, \1/`}, "smith, john\n"},
		{"ere groups", "john smith\n", []string{"-E", `s/(\w+) (\w+)/\2 \1/`}, "smith john\n"},
		{"r flag", "aab\n", []string{"-r", `s/a+/X/`}, "Xb\n"},
		{"newline escape", "a,b\n", []string{`s/,/\n/`}, "a\nb\n"},
		{"newline literal", "a,b\n", []string{"s/,/\\\n/"}, "a\nb\n"},
		{"tab", "a,b\n", []string{`s/,/\t/`}, "a\tb\n"},
		{"match newline", "a\nb\n", []string{`N;s/\n/+/`}, "a+b\n"},
		{"upper", "hello world\n", []string{`s/\w\+/\U&/`}, "HELLO world\n"},
		{"upper first", "hello world\n", []string{`s/\w\+/\u&/g`}, "Hello World\n"},
		{"lower then E", "ABC DEF\n", []string{`s/\(ABC\) \(DEF\)/\L\1\E \2/`}, "abc DEF\n"},
		{"lower first upper", "foo bar\n", []string{`s/.*/\L\u&/`}, "Foo bar\n"},
		{"icase", "Hello HELLO\n", []string{"s/hello/x/Ig"}, "x x\n"},
		{"icase lower i", "Hello\n", []string{"s/hello/x/i"}, "x\n"},
		{"print flag", "a\nb\n", []string{"-n", "s/a/x/p"}, "x\n"},
		{"pipe delimiter", "/usr/bin\n", []string{"s|/usr|/opt|"}, "/opt/bin\n"},
		{"escaped delimiter", "a/b\n", []string{`s/\//:/`}, "a:b\n"},
		{"empty matches", "abc\n", []string{"s/x*/-/g"}, "-a-b-c-\n"},
		{"empty after match", "baaac\n", []string{"s/a*/x/g"}, "xbxcx\n"},
		{"dot matches newline", "a\nb\n", []string{"N;s/a.b/X/"}, "X\n"},
		{"multiline", "a\nb\n", []string{"N;s/^/>/Mg"}, ">a\n>b\n"},
		{"anchored global", "aaa\n", []string{"s/^a/x/g"}, "xaa\n"},
		{"bracket newline", "a\nb\n", []string{`N;s/[^\n]*$/X/`}, "a\nX\n"},
		{"leading star literal", "a*b\n", []string{`s/*/x/`}, "axb\n"},
		{"trailing blanks then semicolon", "a\n", []string{"s/a/b/ ; p"}, "b\nb\n"},
		{"close brace after flags", "a\n", []string{"1{s/a/b/g}"}, "b\n"},
	})
}

func TestBranching(t *testing.T) {
	runCases(t, []sedCase{
		{"join lines", "a\nb\nc\n", []string{":a;N;$!ba;s/\\n/ /g"}, "a b c\n"},
		{"t loop", "1234567\n", []string{":a;s/\\B[0-9]\\{3\\}\\>/,&/;ta"}, "1,234,567\n"},
		{"T", "ab\ncd\n", []string{"s/a/x/;T;s/$/!/"}, "xb!\ncd\n"},
		{"b to end", "a\n", []string{"b;p"}, "a\n"},
		{"t resets per line", "a\nb\n", []string{"s/a/x/;n;tdone;s/$/-/;:done"}, "x\nb-\n"},
		{"label space", "a\n", []string{"b end\np\n:end"}, "a\n"},
		{"block", five, []string{"-n", "2,3{p;p}"}, "2\n2\n3\n3\n"},
		{"nested block", five, []string{"-n", "2,4{/3/!{p}}"}, "2\n4\n"},
		{"block brace no semicolon", "a\n", []string{"-n", "{p}"}, "a\n"},
		{"block on lines", "a\nb\n", []string{"-n", "{\np\n}\n"}, "a\nb\n"},
	})
}

func TestHoldAndMultiline(t *testing.T) {
	runCases(t, []sedCase{
		{"reverse", "1\n2\n3\n", []string{"-n", "1!G;h;$p"}, "3\n2\n1\n"},
		{"exchange", "a\nb\n", []string{"x"}, "\na\n"},
		{"g", "a\nb\n", []string{"1h;2g"}, "a\na\n"},
		{"H", "a\nb\n", []string{"-n", "H;${x;p}"}, "\na\nb\n"},
		{"N pairs", "1\n2\n3\n4\n", []string{"N;s/\\n/-/"}, "1-2\n3-4\n"},
		{"N at end prints", "1\n2\n3\n", []string{"N;s/\\n/-/"}, "1-2\n3\n"},
		{"N at end quiet", "1\n2\n3\n", []string{"-n", "N;p"}, "1\n2\n"},
		{"P D", "a\nb\nc\n", []string{"-n", "N;P;D"}, "a\nb\n"},
		{"last two lines", five, []string{"$!N;$!D"}, "4\n5\n"},
		{"D restart", "a\nb\n", []string{"N;P;D"}, "a\nb\n"},
		{"n", five, []string{"-n", "n;p"}, "2\n4\n"},
		{"n at end autoprints", "1\n2\n3\n", []string{"n;d"}, "1\n3\n"},
		{"G on empty hold", "a\n", []string{"G"}, "a\n\n"},
	})
}

func TestText(t *testing.T) {
	runCases(t, []sedCase{
		{"append one-liner", "a\nb\n", []string{"1a  hello"}, "a\nhello\nb\n"},
		{"insert one-liner", "a\n", []string{"i\\hi"}, "hi\na\n"},
		{"append posix", "a\n", []string{"a\\\nfoo\\\nbar"}, "a\nfoo\nbar\n"},
		{"append keeps blanks", "a\n", []string{"a\\  x"}, "a\n  x\n"},
		{"append semicolon is text", "a\n", []string{"a x; p"}, "a\nx; p\n"},
		{"append across -e", "a\n", []string{"-e", "a\\", "-e", "foo"}, "a\nfoo\n"},
		{"append then command", "a\n", []string{"-e", "a foo", "-e", "p"}, "a\na\nfoo\n"},
		{"append tab escape", "a\n", []string{`a x\ty`}, "a\nx\ty\n"},
		{"change", five, []string{"2c\\\nX"}, "1\nX\n3\n4\n5\n"},
		{"change range", five, []string{"2,4c X"}, "1\nX\n5\n"},
		{"change negated", "a\nb\n", []string{"1!c X"}, "a\nX\n"},
		{"insert before q", "a\nb\n", []string{"1{i X\nq}"}, "X\na\n"},
		{"append before quit", "a\nb\n", []string{"1{a X\nq}"}, "a\nX\n"},
		{"append with n", "1\n2\n", []string{"1{a foo\nn}"}, "1\nfoo\n2\n"},
		{"append on deleted", "a\n", []string{"a X\nd"}, "X\n"},
		{"l", "a\tb\\c\x01é\n", []string{"-n", "l"}, "a\\tb\\\\c\\001\\303\\251$\n"},
	})
}

func TestListWrapping(t *testing.T) {
	long := ""
	for range 75 {
		long += "x"
	}
	runCases(t, []sedCase{
		{"default 70", long + "\n", []string{"-n", "l"}, long[:69] + "\\\n" + long[69:] + "$\n"},
		{"l 10", "abcdefghijkl\n", []string{"-n", "l 10"}, "abcdefghi\\\njkl$\n"},
		{"-l 5", "abcdefgh\n", []string{"-n", "-l", "5", "l"}, "abcd\\\nefgh$\n"},
		{"l 0", long + "\n", []string{"-n", "l 0"}, long + "$\n"},
		{"escape not split", "abc\td\n", []string{"-n", "l 5"}, "abc\\\n\\td$\n"},
	})
}

func TestMissingNewline(t *testing.T) {
	runCases(t, []sedCase{
		{"kept", "a\nb", []string{"s/b/c/"}, "a\nc"},
		{"p twice", "a", []string{"p"}, "a\na"},
		{"append after", "a", []string{"a X"}, "a\nX\n"},
		{"G", "a", []string{"G"}, "a\n"},
		{"N joins", "a\nb", []string{"N"}, "a\nb"},
		{"equals", "a", []string{"-n", "$="}, "1\n"},
		{"empty input", "", []string{"p"}, ""},
	})
}

func TestNullData(t *testing.T) {
	runCases(t, []sedCase{
		{"z", "a\x00b\x00", []string{"-z", "s/^/>/"}, ">a\x00>b\x00"},
		{"z newline in record", "a\nb\x00", []string{"-z", "s/\\n/,/"}, "a,b\x00"},
		{"z N", "a\x00b\x00", []string{"-z", "N;s/\\x00/x/"}, "a\x00b\x00"},
	})
}
