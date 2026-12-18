package fields

import (
	"bufio"
	"context"
	"errors"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// newRecordSource reads records ending in delim from r, called name in
// messages.
func newRecordSource(r io.Reader, name string, delim byte) *recordSource {
	return &recordSource{br: bufio.NewReader(r), delim: delim, name: name}
}

// nextRaw is the next record with its delimiter (none on a last record
// that lacked one); ok is false at the end. It stops when ctx ends.
func (s *recordSource) nextRaw(ctx context.Context) (string, bool, error) {
	if err := ctx.Err(); err != nil {
		return "", false, err
	}
	rec, err := s.br.ReadString(s.delim)
	if rec != "" {
		s.count++
		return rec, true, nil
	}
	if errors.Is(err, io.EOF) {
		return "", false, nil
	}
	return "", false, err
}

// next is nextRaw without the delimiter.
func (s *recordSource) next(ctx context.Context) (string, bool, error) {
	rec, ok, err := s.nextRaw(ctx)
	return strings.TrimSuffix(rec, string(s.delim)), ok, err
}

// eachRecord calls fn with every record of r, without its delimiter.
func eachRecord(ctx context.Context, r io.Reader, delim byte, fn func(rec string) error) error {
	src := newRecordSource(r, "", delim)
	for {
		rec, ok, err := src.next(ctx)
		if err != nil || !ok {
			return err
		}
		if err := fn(rec); err != nil {
			return err
		}
	}
}

// readAllRecords is every record of files (standard input for none or
// "-"), in order; the status is 1 when one could not be read, reported as
// "name: file: reason".
func readAllRecords(ctx context.Context, env *coreutils.Env, name string, files []string, delim byte) ([]string, int) {
	var recs []string
	status := coreutils.ForEachInput(env, name, files, func(r io.Reader, _ string) error {
		return eachRecord(ctx, r, delim, func(rec string) error {
			recs = append(recs, rec)
			return nil
		})
	})
	return recs, status
}

// openSources opens each of files for reading records; on a failure the
// ones already open are closed and the *fs.PathError naming the file is
// returned.
func openSources(env *coreutils.Env, files []string, delim byte) (*sourceSet, error) {
	set := &sourceSet{}
	var stdin *recordSource
	for _, f := range files {
		if f == coreutils.Stdin {
			if stdin == nil {
				stdin = newRecordSource(env.Stdin, f, delim)
			}
			set.sources = append(set.sources, stdin)
			continue
		}
		r, err := env.FS.Open(f)
		if err != nil {
			set.close()
			return nil, err
		}
		set.closers = append(set.closers, r)
		set.sources = append(set.sources, newRecordSource(r, f, delim))
	}
	return set, nil
}

// close closes every file the set opened.
func (s *sourceSet) close() {
	for _, c := range s.closers {
		_ = c.Close()
	}
}

// openInput opens one operand for reading, standard input for "-"; the
// returned func closes it.
func openInput(env *coreutils.Env, file string) (io.Reader, func(), error) {
	if file == coreutils.Stdin {
		return env.Stdin, func() { /* standard input is the caller's to close */ }, nil
	}
	f, err := env.FS.Open(file)
	if err != nil {
		return nil, nil, err
	}
	return f, func() { _ = f.Close() }, nil
}
