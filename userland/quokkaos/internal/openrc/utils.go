package openrc

import (
	"path"
	"path/filepath"
	"strings"
)

// passthrough are the caller's variables a script still sees. Everything
// else in the environment of whoever ran openrc-run is dropped, so a
// service starts the same from init, from rc-service and from a login
// shell with odd settings.
var passthrough = []string{"TERM", "LANG", "LC_ALL", "LC_CTYPE", "RC_RUNLEVEL", "RC_GOINGDOWN", "EINFO_QUIET", "EINFO_VERBOSE"}

// defaultPath is the PATH every script runs with.
const defaultPath = "/sbin:/bin:/usr/sbin:/usr/bin"

// ParseService reads a service's name from its script's path: the file
// name, with what follows its first dot as the instance.
func ParseService(script string) (Service, error) {
	name := filepath.Base(script)
	if !ValidName(name) {
		return Service{}, ErrBadName
	}
	base, instance, _ := strings.Cut(name, ".")
	return Service{Name: name, Base: base, Instance: instance}, nil
}

// ValidName reports whether s can name a service, an instance or a stored
// option: letters, digits, and . _ + - inside, never a path component that
// could step out of a directory.
func ValidName(s string) bool {
	if s == "" || s[0] == '.' || s[0] == '-' || len(s) > 128 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !nameByte(c) {
			return false
		}
	}
	return true
}

// PathsFor are a service's files under root.
func PathsFor(root string, svc Service) Paths {
	at := func(p string) string { return path.Join("/", root, p) }
	return Paths{
		Conf: at("/etc/rc.conf"), ConfdBase: at("/etc/conf.d/" + svc.Base), Confd: at("/etc/conf.d/" + svc.Name),
		SvcDir: at("/run/openrc"), Pidfiles: at("/run"),
	}
}

// environFor is the environment a script starts with: a fixed PATH, the
// passthrough variables the caller set, and the service's RC_ names.
func environFor(caller []string, script string, svc Service) []string {
	env := []string{"PATH=" + defaultPath, "RC_SVCNAME=" + svc.Name, "SVCNAME=" + svc.Name, "RC_SERVICE=" + script}
	if svc.Instance != "" {
		env = append(env, "RC_INSTANCE="+svc.Instance)
	}
	for _, kv := range caller {
		name, _, _ := strings.Cut(kv, "=")
		for _, keep := range passthrough {
			if name == keep {
				env = append(env, kv)
			}
		}
	}
	return env
}

// splitWords splits command_args into arguments as a shell would quote
// them — '…', "…" and backslashes group and are removed — but expands
// nothing: no $, no `, no globs. A value from conf.d cannot run code by
// reaching a command line.
func splitWords(s string) ([]string, error) {
	sp := &wordSplitter{}
	for i := 0; i < len(s); i++ {
		i = sp.feed(s, i)
	}
	if sp.quote != 0 {
		return nil, errUnquoted
	}
	return sp.finish(), nil
}

// wordSplitter is splitWords' state.
type wordSplitter struct {
	words  []string
	cur    strings.Builder
	inWord bool
	quote  byte
}

// feed consumes the byte at i (and, for a backslash in double quotes, the
// next one) and returns the index of the last byte used.
func (w *wordSplitter) feed(s string, i int) int {
	c := s[i]
	switch {
	case w.quote == '\'':
		w.closeOr(c, '\'')
	case c == '\\' && w.quote != '\'' && i+1 < len(s):
		w.add(s[i+1])
		return i + 1
	case w.quote == '"':
		w.closeOr(c, '"')
	case c == '\'' || c == '"':
		w.quote, w.inWord = c, true
	case c == ' ' || c == '\t' || c == '\n':
		w.end()
	default:
		w.add(c)
	}
	return i
}

// closeOr ends the quote at q, or adds c inside it.
func (w *wordSplitter) closeOr(c, q byte) {
	if c == q {
		w.quote = 0
		return
	}
	w.add(c)
}

func (w *wordSplitter) add(c byte) {
	w.cur.WriteByte(c)
	w.inWord = true
}

// end closes the current word.
func (w *wordSplitter) end() {
	if w.inWord {
		w.words = append(w.words, w.cur.String())
		w.cur.Reset()
		w.inWord = false
	}
}

func (w *wordSplitter) finish() []string {
	w.end()
	return w.words
}

// yes reports whether a value means yes, as OpenRC's yesno reads it.
func yes(v string) bool {
	switch strings.ToLower(v) {
	case "yes", "true", "on", "1":
		return true
	}
	return false
}

// no reports whether a value plainly means no.
func no(v string) bool {
	switch strings.ToLower(v) {
	case "no", "false", "off", "0":
		return true
	}
	return false
}

// nameByte reports whether c may appear in a service name.
func nameByte(c byte) bool {
	return c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || strings.IndexByte("._+-", c) >= 0
}
