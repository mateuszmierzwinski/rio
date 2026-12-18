package shell

import (
	"io/fs"
	"path"
	"sort"
	"strings"
)

// completionMax bounds the candidates one TAB gathers: a directory of
// thousands lists nothing useful and costs a long read.
const completionMax = 2000

// accessExecute is access(2)'s X_OK.
const accessExecute uint32 = 1

// shellCompleter is the line editor's Completer: a command name where a
// command goes, a path anywhere else (or once the word has a slash).
type shellCompleter struct{ s *Shell }

// Complete answers for the word that ends at the cursor.
func (c shellCompleter) Complete(line []rune, cursor int) (int, []string) {
	start := wordStart(line, cursor)
	word := string(line[start:cursor])
	if strings.ContainsRune(word, '/') || !commandPosition(string(line[:start])) {
		return start, c.s.completePath(word)
	}
	return start, c.s.completeCommand(word)
}

// completeCommand is every built-in, function and program on $PATH whose
// name starts with prefix, sorted, once each.
func (s *Shell) completeCommand(prefix string) []string {
	seen := map[string]bool{}
	for name := range s.builtins {
		seen[name] = true
	}
	for name := range s.funcs {
		seen[name] = true
	}
	pathVar, _ := s.vars.get("PATH")
	for _, dir := range strings.Split(pathVar, ":") {
		s.addPrograms(seen, dir, prefix)
	}
	return withPrefix(seen, prefix)
}

// addPrograms adds dir's executable files that start with prefix.
func (s *Shell) addPrograms(seen map[string]bool, dir, prefix string) {
	if dir == "" {
		return
	}
	entries, err := s.fs.ReadDir(dir)
	if err != nil {
		return
	}
	for _, e := range entries {
		name := e.Name()
		if len(seen) < completionMax && strings.HasPrefix(name, prefix) && !e.IsDir() &&
			s.fs.Access(path.Join(dir, name), accessExecute) {
			seen[name] = true
		}
	}
}

// completePath is the entries of word's directory that start with its last
// element, as whole words: a directory ends in "/". Dot files only when the
// element starts with a dot. A leading "~/" is looked up in $HOME and kept.
func (s *Shell) completePath(word string) []string {
	dirPart, base := splitPathWord(word)
	entries, err := s.fs.ReadDir(s.completionDir(dirPart))
	if err != nil {
		return nil
	}
	var out []string
	for _, e := range entries {
		name := e.Name()
		if !strings.HasPrefix(name, base) || (strings.HasPrefix(name, ".") && !strings.HasPrefix(base, ".")) {
			continue
		}
		cand := dirPart + name
		if s.isDirEntry(dirPart, e) {
			cand += "/"
		}
		out = append(out, cand)
		if len(out) == completionMax {
			break
		}
	}
	sort.Strings(out)
	return out
}

// completionDir is where the typed directory part is on disk.
func (s *Shell) completionDir(dirPart string) string {
	if rest, ok := strings.CutPrefix(dirPart, "~/"); ok {
		home, _ := s.vars.get("HOME")
		return path.Join(home, rest)
	}
	if dirPart == "" {
		return s.dir
	}
	if path.IsAbs(dirPart) {
		return dirPart
	}
	return path.Join(s.dir, dirPart)
}

// isDirEntry says whether an entry is a directory, following a symbolic
// link (ReadDir reports the link itself).
func (s *Shell) isDirEntry(dirPart string, e fs.DirEntry) bool {
	if e.Type()&fs.ModeSymlink == 0 {
		return e.IsDir()
	}
	info, err := s.fs.Stat(path.Join(s.completionDir(dirPart), e.Name()))
	return err == nil && info.IsDir()
}
