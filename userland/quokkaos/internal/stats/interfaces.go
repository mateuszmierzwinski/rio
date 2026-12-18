package stats

// Source reads the kernel's synthetic files. The board's /proc in
// production, a map in the tests.
type Source interface {
	ReadFile(path string) ([]byte, error)
	ReadDir(path string) ([]string, error)
}
