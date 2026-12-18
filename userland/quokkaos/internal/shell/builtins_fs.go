package shell

import (
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"syscall"
)

// flagsAndArgs splits leading -x flags from the arguments after the name.
func flagsAndArgs(args []string) (string, []string) {
	var flags strings.Builder
	i := 1
	for ; i < len(args) && strings.HasPrefix(args[i], "-") && len(args[i]) > 1; i++ {
		flags.WriteString(args[i][1:])
	}
	return flags.String(), args[i:]
}

type lsCmd struct{}

func (lsCmd) Help() string { return "ls [-l] [-a] [path…] list a directory" }
func (lsCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	flags, paths := flagsAndArgs(args)
	if len(paths) == 0 {
		paths = []string{"."}
	}
	status := 0
	for _, p := range paths {
		if err := listPath(out, s.abs(p), strings.Contains(flags, "l"), strings.Contains(flags, "a")); err != nil {
			status = s.fail(errOut, "ls", err)
		}
	}
	return status
}

// listPath prints a directory's entries (or a file's own line).
func listPath(out io.Writer, p string, long, all bool) error {
	fi, err := os.Lstat(p)
	if err != nil {
		return err
	}
	if !fi.IsDir() {
		printEntry(out, fi, long)
		return nil
	}
	entries, err := os.ReadDir(p)
	if err != nil {
		return err
	}
	sort.Slice(entries, func(i, j int) bool { return entries[i].Name() < entries[j].Name() })
	for _, e := range entries {
		if !all && strings.HasPrefix(e.Name(), ".") {
			continue
		}
		if info, err := e.Info(); err == nil {
			printEntry(out, info, long)
		}
	}
	return nil
}

// printEntry prints one name, or a long line: mode, size, time, name.
func printEntry(out io.Writer, fi os.FileInfo, long bool) {
	name := fi.Name()
	if fi.IsDir() {
		name += "/"
	}
	if !long {
		_, _ = fmt.Fprintln(out, name)
		return
	}
	_, _ = fmt.Fprintf(out, "%s %10d %s %s\n", fi.Mode(), fi.Size(), fi.ModTime().Format("2006-01-02 15:04"), name)
}

type catCmd struct{}

func (catCmd) Help() string { return "cat [file…]         print files (or standard input)" }
func (catCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	if len(args) == 1 {
		_, _ = io.Copy(out, s.stdin())
		return 0
	}
	status := 0
	for _, p := range args[1:] {
		f, err := os.Open(s.abs(p)) // #nosec G304 -- the user's own file, in their own shell
		if err != nil {
			status = s.fail(errOut, "cat", err)
			continue
		}
		_, _ = io.Copy(out, f)
		_ = f.Close()
	}
	return status
}

type cpCmd struct{}

func (cpCmd) Help() string {
	return "cp src… dst         copy files (into dst when it is a directory)"
}
func (cpCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	_, rest := flagsAndArgs(args)
	if len(rest) < 2 {
		return s.fail(errOut, "cp", fmt.Errorf("usage: cp src… dst"))
	}
	dst := s.abs(rest[len(rest)-1])
	status := 0
	for _, src := range rest[:len(rest)-1] {
		if err := copyFile(s.abs(src), destination(dst, src)); err != nil {
			status = s.fail(errOut, "cp", err)
		}
	}
	return status
}

// destination is dst, or dst/base(src) when dst is a directory.
func destination(dst, src string) string {
	if fi, err := os.Stat(dst); err == nil && fi.IsDir() {
		return filepath.Join(dst, filepath.Base(src))
	}
	return dst
}

// copyFile copies one regular file, keeping its permission bits.
func copyFile(src, dst string) error {
	in, err := os.Open(src) // #nosec G304 -- the user's own file
	if err != nil {
		return err
	}
	defer func() { _ = in.Close() }()
	fi, err := in.Stat()
	if err != nil {
		return err
	}
	outF, err := os.OpenFile(dst, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, fi.Mode().Perm()) // #nosec G304 -- the user's own destination
	if err != nil {
		return err
	}
	if _, err := io.Copy(outF, in); err != nil {
		_ = outF.Close()
		return err
	}
	return outF.Close()
}

type mvCmd struct{}

func (mvCmd) Help() string { return "mv src… dst         move or rename" }
func (mvCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	_, rest := flagsAndArgs(args)
	if len(rest) < 2 {
		return s.fail(errOut, "mv", fmt.Errorf("usage: mv src… dst"))
	}
	dst := s.abs(rest[len(rest)-1])
	status := 0
	for _, src := range rest[:len(rest)-1] {
		if err := os.Rename(s.abs(src), destination(dst, src)); err != nil {
			status = s.fail(errOut, "mv", err)
		}
	}
	return status
}

type rmCmd struct{}

func (rmCmd) Help() string { return "rm [-r] [-f] path…  remove files (-r: directories too)" }
func (rmCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	flags, rest := flagsAndArgs(args)
	status := 0
	for _, p := range rest {
		target := s.abs(p)
		if target == "/" {
			status = s.fail(errOut, "rm", fmt.Errorf("refusing to remove /"))
			continue
		}
		var err error
		if strings.Contains(flags, "r") {
			err = os.RemoveAll(target)
		} else {
			err = os.Remove(target)
		}
		if forced := strings.Contains(flags, "f") && os.IsNotExist(err); err != nil && !forced {
			status = s.fail(errOut, "rm", err)
		}
	}
	return status
}

type mkdirCmd struct{}

func (mkdirCmd) Help() string { return "mkdir [-p] dir…     make directories" }
func (mkdirCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	flags, rest := flagsAndArgs(args)
	status := 0
	for _, p := range rest {
		var err error
		if strings.Contains(flags, "p") {
			err = os.MkdirAll(s.abs(p), 0o755) // #nosec G301 -- mkdir -p's usual mode, as any shell makes it
		} else {
			err = os.Mkdir(s.abs(p), 0o755) // #nosec G301 -- mkdir's usual mode, as any shell makes it
		}
		if err != nil {
			status = s.fail(errOut, "mkdir", err)
		}
	}
	return status
}

type rmdirCmd struct{}

func (rmdirCmd) Help() string { return "rmdir dir…          remove empty directories" }
func (rmdirCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	status := 0
	for _, p := range args[1:] {
		if err := syscall.Rmdir(s.abs(p)); err != nil {
			status = s.fail(errOut, "rmdir", err)
		}
	}
	return status
}

type touchCmd struct{}

func (touchCmd) Help() string { return "touch file…         create empty files" }
func (touchCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	status := 0
	for _, p := range args[1:] {
		f, err := os.OpenFile(s.abs(p), os.O_WRONLY|os.O_CREATE, 0o644) // #nosec G302 G304 -- the user's own file, at the usual 0644
		if err != nil {
			status = s.fail(errOut, "touch", err)
			continue
		}
		_ = f.Close()
	}
	return status
}

type chmodCmd struct{}

func (chmodCmd) Help() string {
	return "chmod MODE file…    set permission bits (octal 600, or symbolic u+x,go-w)"
}
func (chmodCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	if len(args) < 3 {
		return s.fail(errOut, "chmod", fmt.Errorf("usage: chmod MODE file…"))
	}
	status := 0
	for _, p := range args[2:] {
		if err := s.chmodOne(args[1], p); err != nil {
			status = s.fail(errOut, "chmod", err)
		}
	}
	return status
}

type lnCmd struct{}

func (lnCmd) Help() string { return "ln -s target name   make a symbolic link" }
func (lnCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	flags, rest := flagsAndArgs(args)
	if !strings.Contains(flags, "s") || len(rest) != 2 {
		return s.fail(errOut, "ln", fmt.Errorf("usage: ln -s target name"))
	}
	if err := os.Symlink(rest[0], s.abs(rest[1])); err != nil {
		return s.fail(errOut, "ln", err)
	}
	return 0
}

type writeCmd struct{}

func (writeCmd) Help() string {
	return "write file          copy standard input into file (until end of input)"
}
func (writeCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	if len(args) != 2 {
		return s.fail(errOut, "write", fmt.Errorf("usage: write file"))
	}
	f, err := os.OpenFile(s.abs(args[1]), os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o644) // #nosec G302 G304 -- the user's own file, at the usual 0644
	if err != nil {
		return s.fail(errOut, "write", err)
	}
	if _, err := io.Copy(f, s.stdin()); err != nil {
		_ = f.Close()
		return s.fail(errOut, "write", err)
	}
	if err := f.Close(); err != nil {
		return s.fail(errOut, "write", err)
	}
	return 0
}

type dfCmd struct{}

func (dfCmd) Help() string { return "df [path]           free space of the filesystem holding path" }
func (dfCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	p := s.dir
	if len(args) > 1 {
		p = s.abs(args[1])
	}
	var st syscall.Statfs_t
	if err := syscall.Statfs(p, &st); err != nil {
		return s.fail(errOut, "df", err)
	}
	block := uint64(st.Bsize) // #nosec G115 -- a block size is positive
	total, free := st.Blocks*block, st.Bavail*block
	_, _ = fmt.Fprintf(out, "%s: %d MiB total, %d MiB free\n", p, total>>20, free>>20)
	return 0
}

// chmodOne applies an octal mode (600) or a symbolic one (+x, u=rw,go-w)
// to one file. Symbolic clauses without u, g, o or a honour the umask, as
// chmod(1) does.
func (s *Shell) chmodOne(spec, p string) error {
	path := s.abs(p)
	if mode, err := strconv.ParseUint(spec, 8, 32); err == nil && mode <= 0o7777 {
		return os.Chmod(path, os.FileMode(mode))
	}
	fi, err := os.Stat(path)
	if err != nil {
		return err
	}
	perm := uint32(fi.Mode().Perm())
	for _, clause := range strings.Split(spec, ",") {
		var ok bool
		if perm, ok = applySymbolic(clause, perm, 0o777&^s.umask); !ok {
			return fmt.Errorf("invalid mode: %q", spec)
		}
	}
	return os.Chmod(path, os.FileMode(perm))
}
