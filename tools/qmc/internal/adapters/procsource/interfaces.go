package procsource

// Files is everything these sources need from a filesystem: one whole
// small file at a time.
//
// It is an interface for a specific reason, not for form's sake. The point
// of these sources is what they do when a file is *absent* — on the board's
// kernel most of /proc does not exist — and a test that had to arrange a
// missing /proc/meminfo on the machine running it could not test that at
// all.
type Files interface {
	// ReadFile is a whole file's bytes, or the error that says why there
	// are none. That error's text becomes what the console shows, so it is
	// never flattened into a bool.
	ReadFile(path string) ([]byte, error)
}

// Tree is Files that can also list a directory, which is what reading a
// table of processes needs: /proc/ps/by-pid holds one directory per pid,
// and which pids exist is only known by listing it.
type Tree interface {
	Files
	// ReadDir is a directory's entry names, or why there are none.
	ReadDir(path string) ([]string, error)
}
