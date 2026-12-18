package lines

import (
	"bufio"
	"context"
	"errors"
	"io"
	"unicode"
	"unicode/utf8"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const wcUsage = "wc [-clLmw] [file]..."

// wcTool counts lines, words, characters, bytes and the widest line of
// each input, with a total line for several.
type wcTool struct{}

// Run is wc.
func (wcTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "wc")
	sel, files, err := parseWcArgs(env, args)
	if err != nil {
		return s.argStatus(err)
	}
	named := len(files) > 0
	if !named {
		files = []string{coreutils.Stdin}
	}
	rep := wcReport{sel: sel, width: wcWidth(env, files, sel.count()), named: named}
	total, status := s.countEach(files, rep)
	if len(files) > 1 {
		_, _ = s.out.WriteString(formatCounts(total, sel, rep.width, "total"))
	}
	return s.finish(status)
}

// countEach counts and prints every input in turn, and returns their total
// and the status: 1 when any could not be read.
func (s *session) countEach(files []string, rep wcReport) (wcCounts, int) {
	var total wcCounts
	status := 0
	for _, f := range files {
		status = max(status, s.each([]string{f}, func(r io.Reader, file string) error {
			c, err := countInput(r)
			if err == nil {
				_, _ = s.out.WriteString(formatCounts(c, rep.sel, rep.width, wcName(rep.named, file)))
				total = total.plus(c)
			}
			return err
		}))
	}
	return total, status
}

// parseWcArgs reads wc's switches; with none it counts lines, words and
// bytes.
func parseWcArgs(env *coreutils.Env, args []string) (wcSelection, []string, error) {
	fs := getopt.NewFlagSet("wc", wcUsage, env.Stderr)
	var sel wcSelection
	boolFlag(fs, &sel.bytes, "c", "bytes", "print the byte counts")
	boolFlag(fs, &sel.chars, "m", "chars", "print the character counts")
	boolFlag(fs, &sel.lines, "l", "lines", "print the newline counts")
	boolFlag(fs, &sel.words, "w", "words", "print the word counts")
	boolFlag(fs, &sel.maxWidth, "L", "max-line-length", "print the maximum display width")
	files, err := getopt.Parse(fs, args, "cmlwL", "")
	if sel == (wcSelection{}) {
		sel = wcSelection{lines: true, words: true, bytes: true}
	}
	return sel, files, err
}

// wcName is the name wc prints after the counts: none when it read
// standard input for want of operands.
func wcName(named bool, file string) string {
	if !named {
		return ""
	}
	return coreutils.Printable(file)
}

// wcWidth is GNU's column width: 1 for one count of one input, or when the
// first input cannot be examined; otherwise the digits of the regular
// files' total size, at least 7 when an input is not a regular file.
func wcWidth(env *coreutils.Env, files []string, selected int) int {
	if len(files) == 1 && selected == 1 {
		return 1
	}
	minWidth, total := 1, int64(0)
	for i, f := range files {
		if f == coreutils.Stdin {
			minWidth = 7
			continue
		}
		info, err := env.FS.Stat(f)
		switch {
		case err != nil && i == 0:
			return 1
		case err != nil:
		case !info.Mode().IsRegular():
			minWidth = 7
		default:
			total += info.Size()
		}
	}
	return max(digits(total), minWidth)
}

// countInput counts r a rune at a time.
func countInput(r io.Reader) (wcCounts, error) {
	br := bufio.NewReaderSize(r, bufSize)
	var k wcCounter
	for {
		ch, size, err := br.ReadRune()
		if errors.Is(err, io.EOF) {
			return k.c, nil
		}
		if err != nil {
			return k.c, err
		}
		k.add(ch, size)
	}
}

// add counts one rune of size bytes; a byte that is not UTF-8 is counted
// as a byte (and a word's part) but not as a character.
func (k *wcCounter) add(r rune, size int) {
	k.c.bytes += int64(size)
	if r != utf8.RuneError || size > 1 {
		k.c.chars++
	}
	if unicode.IsSpace(r) {
		k.inWord = false
		k.space(r)
		return
	}
	if !k.inWord {
		k.c.words++
		k.inWord = true
	}
	if unicode.IsPrint(r) {
		k.col++
		k.c.maxWidth = max(k.c.maxWidth, k.col)
	}
}

// space moves the display column for a white space rune and counts a
// newline: a tab to the next multiple of 8, a line end back to 0.
func (k *wcCounter) space(r rune) {
	switch r {
	case '\n':
		k.c.lines++
		k.col = 0
	case '\r', '\f':
		k.col = 0
	case '\t':
		k.col += 8 - k.col%8
	case ' ':
		k.col++
	}
	k.c.maxWidth = max(k.c.maxWidth, k.col)
}

// plus is the counts of two inputs together; the widest line is the
// wider of the two.
func (c wcCounts) plus(o wcCounts) wcCounts {
	return wcCounts{lines: c.lines + o.lines, words: c.words + o.words, chars: c.chars + o.chars,
		bytes: c.bytes + o.bytes, maxWidth: max(c.maxWidth, o.maxWidth)}
}

// values is the selected counts of c, in GNU's order.
func (s wcSelection) values(c wcCounts) []int64 {
	var v []int64
	on := [...]bool{s.lines, s.words, s.chars, s.bytes, s.maxWidth}
	counts := [...]int64{c.lines, c.words, c.chars, c.bytes, c.maxWidth}
	for i := range on {
		if on[i] {
			v = append(v, counts[i])
		}
	}
	return v
}

// count is how many counts are selected.
func (s wcSelection) count() int { return len(s.values(wcCounts{})) }
