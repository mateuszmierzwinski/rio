package ftp

// pwdCmd answers the working directory, quoted per RFC 959 (257).
type pwdCmd struct{}

func (pwdCmd) handle(s *session, _ string) {
	s.reply(257, quotePath(s.cwd)+" is the current directory.")
}

// changeDirCmd moves the working directory to a directory that exists and
// that the caller may see; ".." is taken in the virtual namespace, so it
// leaves a share's root for "/" and never goes above it.
type changeDirCmd struct{ code int }

func (c changeDirCmd) handle(s *session, arg string) {
	t := s.resolve(arg)
	if err := s.checkDir(t); err != nil {
		s.replyError(err)
		return
	}
	s.cwd = t.path
	s.reply(c.code, msgDirChanged)
}

// cdupCmd is CWD ".." (RFC 959 answers it 200).
type cdupCmd struct{}

func (cdupCmd) handle(s *session, _ string) {
	changeDirCmd{code: 200}.handle(s, "..")
}
