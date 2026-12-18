package shell

import (
	"bufio"
	"errors"
	"io"
	"io/fs"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/pattern"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// errnoText is strerror(3) for the errors a shell reports, so messages read
// as bash's do ("No such file or directory", not Go's lower-case text).
var errnoText = map[syscall.Errno]string{
	syscall.ENOENT: "No such file or directory", syscall.EACCES: "Permission denied",
	syscall.ENOTDIR: "Not a directory", syscall.EISDIR: "Is a directory", syscall.EEXIST: "File exists",
	syscall.EPERM: "Operation not permitted", syscall.ENOTEMPTY: "Directory not empty",
	syscall.EROFS: "Read-only file system", syscall.ENOSPC: "No space left on device",
	syscall.ENOEXEC: "Exec format error", syscall.ESRCH: "No such process", syscall.EBADF: "Bad file descriptor",
	syscall.EINVAL: "Invalid argument", syscall.ELOOP: "Too many levels of symbolic links",
	syscall.ENAMETOOLONG: "File name too long", syscall.EXDEV: "Invalid cross-device link",
	syscall.ENOSYS: "Function not implemented", syscall.E2BIG: "Argument list too long",
}

// errText is an error as the C library would word it, without Go's
// "open /path:" prefix.
func errText(err error) string {
	var errno syscall.Errno
	if errors.As(err, &errno) {
		if text, ok := errnoText[errno]; ok {
			return text
		}
	}
	var pe *fs.PathError
	if errors.As(err, &pe) {
		return pe.Err.Error()
	}
	return err.Error()
}

// absPath resolves p against dir.
func absPath(dir, p string) string {
	if filepath.IsAbs(p) {
		return filepath.Clean(p)
	}
	return filepath.Join(dir, p)
}

// closeAll closes every closer, ignoring errors (they are pipe ends and
// redirection files whose writes have already been reported).
func closeAll(cs []io.Closer) {
	for _, c := range cs {
		_ = c.Close()
	}
}

// flatten concatenates lists of closers.
func flatten(lists [][]io.Closer) []io.Closer {
	var out []io.Closer
	for _, l := range lists {
		out = append(out, l...)
	}
	return out
}

// boolStatus is 0 for true and 1 for false.
func boolStatus(ok bool) int {
	if ok {
		return 0
	}
	return 1
}

// isName reports whether s is a valid variable name.
func isName(s string) bool { return syntax.IsName(s) }

// isAllDigits reports whether s is a non-empty run of decimal digits.
func isAllDigits(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return s != ""
}

// firstByte is the first byte of s as a string ("" for "").
func firstByte(s string) string {
	if s == "" {
		return ""
	}
	return s[:1]
}

// trimPrefix removes the shortest (or longest) prefix of val matching pat.
func trimPrefix(val, pat string, long bool) string {
	if !pattern.HasMeta(pat) {
		return strings.TrimPrefix(val, pattern.Unescape(pat))
	}
	for i := range len(val) + 1 {
		n := i
		if long {
			n = len(val) - i
		}
		if pattern.Match(pat, val[:n]) {
			return val[n:]
		}
	}
	return val
}

// trimSuffix removes the shortest (or longest) suffix of val matching pat.
func trimSuffix(val, pat string, long bool) string {
	if !pattern.HasMeta(pat) {
		return strings.TrimSuffix(val, pattern.Unescape(pat))
	}
	for i := range len(val) + 1 {
		n := len(val) - i
		if long {
			n = i
		}
		if pattern.Match(pat, val[n:]) {
			return val[:n]
		}
	}
	return val
}

// traceMeta are the bytes that make set -x quote a word.
const traceMeta = " \t\n'\"\\|&;()<>!{}*[]?^$`"

// traceQuote quotes a word for set -x output the way bash does: single
// quotes when it holds a metacharacter (or is empty), an embedded quote
// closed, escaped and reopened.
func traceQuote(w string) string {
	if w != "" && !strings.ContainsAny(w, traceMeta) && w[0] != '#' && w[0] != '~' {
		return w
	}
	return "'" + strings.ReplaceAll(w, "'", `'\''`) + "'"
}

// passwdHome is a user's home directory from /etc/passwd text.
func passwdHome(passwd, user string) (string, bool) {
	for _, line := range strings.Split(passwd, "\n") {
		f := strings.Split(line, ":")
		if len(f) >= 6 && f[0] == user {
			return f[5], true
		}
	}
	return "", false
}

// singleQuote quotes a value for the shell to read back: as is when it is
// safe, otherwise in single quotes.
func singleQuote(v string) string {
	if v != "" && !strings.ContainsAny(v, traceMeta) && !strings.ContainsAny(v, "#~=%") {
		return v
	}
	return "'" + strings.ReplaceAll(v, "'", `'\''`) + "'"
}

// doubleQuote quotes a value in double quotes, escaping \ " $ and `, as
// export -p and readonly -p print it.
func doubleQuote(v string) string {
	r := strings.NewReplacer(`\`, `\\`, `"`, `\"`, `$`, `\$`, "`", "\\`")
	return `"` + r.Replace(v) + `"`
}

// onOff is "on" or "off".
func onOff(on bool) string {
	if on {
		return "on"
	}
	return "off"
}

// optionSign is - for an option that is on, + for one that is off.
func optionSign(on bool) byte {
	if on {
		return '-'
	}
	return '+'
}

// wordBreaks end a word for completion: blanks and the operators that
// start a new one.
const wordBreaks = " \t;|&<>()`"

// wordStart is where the word that ends at cursor begins.
func wordStart(line []rune, cursor int) int {
	start := cursor
	for start > 0 && !strings.ContainsRune(wordBreaks, line[start-1]) {
		start--
	}
	return start
}

// commandWords are reserved words after which a command name comes.
var commandWords = map[string]bool{
	"then": true, "do": true, "else": true, "elif": true, "if": true, "while": true,
	"until": true, "!": true, "{": true, "time": true, "exec": true, "command": true,
}

// commandPosition says whether a word after before names a command: at the
// start, after an operator, or after a reserved word such as `then`.
func commandPosition(before string) bool {
	trimmed := strings.TrimRight(before, " \t")
	if trimmed == "" || strings.ContainsAny(trimmed[len(trimmed)-1:], ";|&(`") {
		return true
	}
	fields := strings.Fields(trimmed)
	return commandWords[fields[len(fields)-1]]
}

// withPrefix is the names that start with prefix, sorted.
func withPrefix(names map[string]bool, prefix string) []string {
	var out []string
	for name := range names {
		if strings.HasPrefix(name, prefix) {
			out = append(out, name)
		}
	}
	sort.Strings(out)
	return out
}

// splitPathWord splits a typed path into its directory part, kept as typed
// with its slash, and the element being completed.
func splitPathWord(word string) (dirPart, base string) {
	i := strings.LastIndexByte(word, '/')
	return word[:i+1], word[i+1:]
}

// endsInContinuation says whether src ends in a backslash-newline that
// joins the next line to it (POSIX 2.2.1): the newline is preceded by an
// odd number of backslashes. One in single quotes or a comment is not one,
// and is left to the parser, which reads the whole text.
func endsInContinuation(src string) bool {
	body, found := strings.CutSuffix(src, "\n")
	if !found {
		return false
	}
	n := len(body) - len(strings.TrimRight(body, `\`))
	if n%2 == 0 {
		return false
	}
	last := body[strings.LastIndexByte(body, '\n')+1:]
	return !strings.Contains(last, "#") && strings.Count(last, "'")%2 == 0
}

// isTextOption is whether word is one of head's or tail's options rather
// than a file: a dash and more (not `--`, not a lone `-`), or for tail a
// `+N` count.
func isTextOption(word string, tail bool) bool {
	if len(word) < 2 || word == "--" {
		return false
	}
	return word[0] == '-' || (tail && word[0] == '+' && isDigits(word[1:]))
}

// isDigits is whether s is one or more ASCII digits.
func isDigits(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

// parseCount is a head or tail count: digits, with a leading + meaning
// "from line (or byte) N on", which only tail has; head takes +N as N.
func parseCount(v string, tail bool) (int64, bool, error) {
	digits, plus := strings.CutPrefix(v, "+")
	if !isDigits(digits) {
		return 0, false, optionError(errBadCount, v)
	}
	n, err := strconv.ParseInt(digits, 10, 64)
	if err != nil {
		return 0, false, optionError(errBadCount, v)
	}
	return n, plus && tail, nil
}

// copyLines copies the first n lines of r to out as they are, a last line
// without its newline included. It stops reading at the nth newline, so a
// writer that never ends (`yes | head`) does not keep it.
func copyLines(out io.Writer, r *bufio.Reader, n int64) error {
	for ; n > 0; n-- {
		line, err := r.ReadBytes('\n')
		if err := writeSome(out, line); err != nil {
			return err
		}
		if err != nil {
			return ignoreEOF(err)
		}
	}
	return nil
}

// skipLines reads past the first n lines of r.
func skipLines(r *bufio.Reader, n int64) error {
	for ; n > 0; n-- {
		if _, err := r.ReadBytes('\n'); err != nil {
			return ignoreEOF(err)
		}
	}
	return nil
}

// ignoreEOF is err, or nil when it is only the end of the input.
func ignoreEOF(err error) error {
	if errors.Is(err, io.EOF) {
		return nil
	}
	return err
}

// lastLines is the last n lines of r, read to its end; for a stream that
// cannot seek. Only n lines are held at a time.
func lastLines(r *bufio.Reader, n int64) ([][]byte, error) {
	var kept [][]byte
	for {
		line, err := r.ReadBytes('\n')
		if len(line) > 0 && n > 0 {
			kept = append(kept, line)
			if int64(len(kept)) > n {
				kept = kept[1:]
			}
		}
		if err != nil {
			return kept, ignoreEOF(err)
		}
	}
}

// lastBytes is the last n bytes of r, read to its end; for a stream that
// cannot seek. At most 2n bytes are held at a time.
func lastBytes(r io.Reader, n int64) ([]byte, error) {
	var kept []byte
	buf := make([]byte, 32*1024)
	for {
		got, err := r.Read(buf)
		kept = append(kept, buf[:got]...)
		if int64(len(kept)) > 2*n {
			kept = append([]byte(nil), kept[int64(len(kept))-n:]...)
		}
		if err != nil {
			return kept[max(int64(len(kept))-n, 0):], ignoreEOF(err)
		}
	}
}

// lastLinesOffset is where the last n lines of a file of size end begin,
// found by reading backwards from the end a block at a time, so a large
// log is not read whole. A newline ending the file does not count as a
// line break of its own.
func lastLinesOffset(r io.ReaderAt, end, n int64) (int64, error) {
	if n == 0 {
		return end, nil
	}
	buf := make([]byte, 4096)
	seen := int64(0)
	for pos := end; pos > 0; {
		size := min(int64(len(buf)), pos)
		pos -= size
		if _, err := r.ReadAt(buf[:size], pos); err != nil && !errors.Is(err, io.EOF) {
			return 0, err
		}
		for i := size - 1; i >= 0; i-- {
			if buf[i] != '\n' || pos+i == end-1 {
				continue
			}
			if seen++; seen == n {
				return pos + i + 1, nil
			}
		}
	}
	return 0, nil
}

// writeSome writes p, and nothing at all when p is empty: a write of zero
// bytes is a system call that some descriptors refuse.
func writeSome(out io.Writer, p []byte) error {
	if len(p) == 0 {
		return nil
	}
	_, err := out.Write(p)
	return err
}
