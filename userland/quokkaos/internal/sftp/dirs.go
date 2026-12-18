package sftp

// opendirHandler serves OPENDIR: the listing is read once and served in batches.
type opendirHandler struct{}

func (opendirHandler) handle(s *session, id uint32, r *reader) []byte {
	p := s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	infos, err := s.fs.ReadDir(p)
	if err != nil {
		return errorReply(id, err)
	}
	entries := make([]nameEntry, 0, len(infos))
	for _, fi := range infos {
		entries = append(entries, nameEntry{name: fi.Name(), longName: longName(fi), attrs: toAttributes(fi)})
	}
	name, err := s.add(&openHandle{path: p, entries: entries, isDir: true})
	if err != nil {
		return errorReply(id, err)
	}
	return handleReply(id, name)
}

// readdirHandler serves READDIR: the next batch, EOF when none is left.
type readdirHandler struct{}

func (readdirHandler) handle(s *session, id uint32, r *reader) []byte {
	name := r.string()
	if r.err != nil {
		return errorReply(id, r.err)
	}
	h, err := s.lookup(name)
	if err == nil && !h.isDir {
		err = ErrNotADirectory
	}
	if err != nil {
		return errorReply(id, err)
	}
	if len(h.entries) == 0 {
		return statusReply(id, statusEOF, "end of directory")
	}
	n := min(len(h.entries), dirBatch)
	batch := h.entries[:n]
	h.entries = h.entries[n:]
	return nameReply(id, batch)
}

// removeHandler serves REMOVE and RMDIR.
type removeHandler struct{}

func (removeHandler) handle(s *session, id uint32, r *reader) []byte {
	p := s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	return errorReply(id, s.fs.Remove(p))
}

// mkdirHandler serves MKDIR.
type mkdirHandler struct{}

func (mkdirHandler) handle(s *session, id uint32, r *reader) []byte {
	p, a := s.path(r), r.attrs()
	if r.err != nil {
		return errorReply(id, r.err)
	}
	return errorReply(id, s.fs.Mkdir(p, permOr(a, 0o755)))
}

// realpathHandler serves REALPATH: the absolute, cleaned path.
type realpathHandler struct{}

func (realpathHandler) handle(s *session, id uint32, r *reader) []byte {
	p := s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	return nameReply(id, []nameEntry{{name: p, longName: p}})
}

// renameHandler serves RENAME, which refuses to replace an existing file (v3).
type renameHandler struct{}

func (renameHandler) handle(s *session, id uint32, r *reader) []byte {
	from, to := s.path(r), s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	if _, err := s.fs.Lstat(to); err == nil {
		return errorReply(id, ErrTargetExists)
	}
	return errorReply(id, s.fs.Rename(from, to))
}

// readlinkHandler serves READLINK.
type readlinkHandler struct{}

func (readlinkHandler) handle(s *session, id uint32, r *reader) []byte {
	p := s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	target, err := s.fs.Readlink(p)
	if err != nil {
		return errorReply(id, err)
	}
	return nameReply(id, []nameEntry{{name: target, longName: target}})
}

// symlinkHandler serves SYMLINK with OpenSSH's argument order (target first,
// then the link), which every OpenSSH client sends.
type symlinkHandler struct{}

func (symlinkHandler) handle(s *session, id uint32, r *reader) []byte {
	target, link := r.string(), s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	return errorReply(id, s.fs.Symlink(target, link))
}

// extendedHandler serves the advertised extensions: posix-rename (replace
// atomically, as an upload wants) and fsync.
type extendedHandler struct{}

func (extendedHandler) handle(s *session, id uint32, r *reader) []byte {
	switch name := r.string(); name {
	case extPosixRename:
		from, to := s.path(r), s.path(r)
		if r.err != nil {
			return errorReply(id, r.err)
		}
		return errorReply(id, s.fs.Rename(from, to))
	case extFsync:
		h, err := s.fileHandle(r)
		if err != nil {
			return errorReply(id, err)
		}
		return errorReply(id, h.file.Sync())
	}
	return errorReply(id, errOpUnsupported)
}
