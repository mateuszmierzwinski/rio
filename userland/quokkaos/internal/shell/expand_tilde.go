package shell

import (
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// tilde expands a leading ~ or ~user of an unquoted word to the home
// directory, which is then quoted (not split or globbed).
func (s *Shell) tilde(w *syntax.Word) *syntax.Word {
	if len(w.Parts) == 0 {
		return w
	}
	lit, ok := w.Parts[0].(*syntax.Lit)
	if !ok || !strings.HasPrefix(lit.Value, "~") {
		return w
	}
	user, rest, slash := strings.Cut(lit.Value[1:], "/")
	if !slash && len(w.Parts) > 1 {
		return w // the prefix runs on into quoted text: not a tilde-prefix
	}
	dir, ok := s.homeDir(user)
	if !ok {
		return w
	}
	parts := []syntax.WordPart{&syntax.Quoted{Value: dir}}
	if slash {
		parts = append(parts, &syntax.Lit{Value: "/" + rest})
	}
	return &syntax.Word{Parts: append(parts, w.Parts[1:]...)}
}

// tildeAssign expands tildes in an assignment value: at the start and after
// each unquoted colon of its leading literal text, as in PATH=~/bin:~x/bin.
func (s *Shell) tildeAssign(w *syntax.Word) *syntax.Word {
	if len(w.Parts) == 0 {
		return w
	}
	lit, ok := w.Parts[0].(*syntax.Lit)
	if !ok || !strings.Contains(lit.Value, "~") {
		return w
	}
	pieces := strings.Split(lit.Value, ":")
	for i, piece := range pieces {
		last := i == len(pieces)-1
		pieces[i] = s.tildePiece(piece, last && len(w.Parts) > 1)
	}
	parts := []syntax.WordPart{&syntax.Quoted{Value: strings.Join(pieces, ":")}}
	return &syntax.Word{Parts: append(parts, w.Parts[1:]...)}
}

// tildePiece expands one colon-separated piece of an assignment; continued
// is set when the piece runs on into the next part of the word.
func (s *Shell) tildePiece(piece string, continued bool) string {
	if !strings.HasPrefix(piece, "~") {
		return piece
	}
	user, rest, slash := strings.Cut(piece[1:], "/")
	if !slash && continued {
		return piece
	}
	dir, ok := s.homeDir(user)
	if !ok {
		return piece
	}
	if slash {
		return dir + "/" + rest
	}
	return dir
}

// homeDir is $HOME for "", else the user's directory from /etc/passwd.
func (s *Shell) homeDir(user string) (string, bool) {
	if user == "" {
		return s.vars.get("HOME")
	}
	data, err := s.fs.ReadFile("/etc/passwd")
	if err != nil {
		return "", false
	}
	return passwdHome(string(data), user)
}
