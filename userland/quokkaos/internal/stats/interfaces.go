package stats

// Source reads the kernel's synthetic files. The board's /proc in
// production, a map in the tests.
type Source interface {
	ReadFile(path string) ([]byte, error)
	ReadDir(path string) ([]string, error)
}

// PictureSource gives one consistent copy of the kernel's
// system-information area (/dev/system_info): the mapped area in
// production, bytes a test built in the tests.
type PictureSource interface {
	Picture() ([]byte, error)
}
