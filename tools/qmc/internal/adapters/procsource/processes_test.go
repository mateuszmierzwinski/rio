package procsource

import (
	"errors"
	"os"
	"strconv"
	"strings"
	"testing"
)

// fakeTree is a filesystem whose directories are implied by its files'
// paths, so a test lays out a /proc/ps/by-pid tree as a map.
type fakeTree struct {
	fakeFiles
	listErr error
}

func (f *fakeTree) ReadDir(path string) ([]string, error) {
	if f.listErr != nil {
		return nil, f.listErr
	}
	seen := map[string]bool{}
	var out []string
	for p := range f.content {
		rest, ok := strings.CutPrefix(p, path+"/")
		if !ok {
			continue
		}
		name, _, _ := strings.Cut(rest, "/")
		if !seen[name] {
			seen[name] = true
			out = append(out, name)
		}
	}
	if len(out) == 0 {
		return nil, &os.PathError{Op: "open", Path: path, Err: os.ErrNotExist}
	}
	return out, nil
}

// boardProcess lays out one pid's directory as minikern writes it: one
// value and a newline per file.
func boardProcess(into map[string]string, pid, ppid, name string) {
	at := PathProcesses + "/" + pid + "/"
	for file, value := range map[string]string{
		filePID: pid, filePPID: ppid, fileName: name, fileState: "R",
		fileMemory: "8151040", fileAlive: "5892", fileFDs: "12", "niceness": "0", "uid": "0",
	} {
		into[at+file] = value + "\n"
	}
}

// boardTree is the live board's table as statsd saw it: init and three
// services.
func boardTree() *fakeTree {
	content := map[string]string{}
	boardProcess(content, "1", "0", "init")
	boardProcess(content, "3", "1", "statsd")
	boardProcess(content, "2", "1", "boardfsd")
	boardProcess(content, "10", "1", "qmcd")
	return &fakeTree{fakeFiles: fakeFiles{content: content}}
}

func TestProcessesReadsTheBoardsTableSortedByPID(t *testing.T) {
	list, err := Processes(boardTree(), PathProcesses).Processes()
	if err != nil {
		t.Fatalf("Processes: %v", err)
	}
	var names []string
	for _, p := range list {
		names = append(names, p.Name)
	}
	if strings.Join(names, ",") != "init,boardfsd,statsd,qmcd" {
		t.Fatalf("order = %v, want by pid", names)
	}
	p := list[2]
	if p.PID != 3 || p.PPID != 1 || p.State != "R" || p.MemoryBytes != 8151040 || p.AliveSec != 5892 || p.FDs != 12 {
		t.Fatalf("row = %+v", p)
	}
}

func TestProcessesWithoutTheTreeSaysWhy(t *testing.T) {
	src := Processes(&fakeTree{fakeFiles: fakeFiles{content: map[string]string{}}}, PathProcesses)
	if _, err := src.Processes(); err == nil || !strings.Contains(err.Error(), PathProcesses) {
		t.Fatalf("err = %v, want one naming the missing directory", err)
	}
	if src.Name() != PathProcesses {
		t.Fatalf("name = %q", src.Name())
	}
}

func TestAProcessThatExitedMidReadIsLeftOut(t *testing.T) {
	tree := boardTree()
	delete(tree.content, PathProcesses+"/3/"+fileFDs)
	tree.content[PathProcesses+"/2/"+fileMemory] = "lots\n"
	tree.content[PathProcesses+"/self/"+filePID] = "1\n"
	list, err := Processes(tree, PathProcesses).Processes()
	if err != nil {
		t.Fatalf("Processes: %v", err)
	}
	if len(list) != 2 || list[0].Name != "init" || list[1].Name != "qmcd" {
		t.Fatalf("list = %+v, want the two whole rows", list)
	}
}

func TestProcessesOfAnEmptyListingIsAnEmptyTable(t *testing.T) {
	tree := &fakeTree{fakeFiles: fakeFiles{content: map[string]string{PathProcesses + "/x": ""}}}
	list, err := Processes(tree, PathProcesses).Processes()
	if err != nil || list == nil || len(list) != 0 {
		t.Fatalf("list = %+v, %v; want an empty, non-nil table", list, err)
	}
}

func TestProcessesIsBounded(t *testing.T) {
	content := map[string]string{}
	for i := range maxProcesses + 5 {
		boardProcess(content, strconv.Itoa(i+1), "1", "p")
	}
	list, err := Processes(&fakeTree{fakeFiles: fakeFiles{content: content}}, PathProcesses).Processes()
	if err != nil || len(list) != maxProcesses {
		t.Fatalf("len = %d, %v; want %d", len(list), err, maxProcesses)
	}
}

func TestProcessesReportsAListingThatFailed(t *testing.T) {
	tree := boardTree()
	tree.listErr = errors.New("permission denied")
	if _, err := Processes(tree, PathProcesses).Processes(); err == nil {
		t.Fatal("a failed listing produced a table")
	}
}

func TestProcessNameIsMadeSafeForATerminal(t *testing.T) {
	tree := boardTree()
	tree.content[PathProcesses+"/1/"+fileName] = "evil\x1b[2Jname\n"
	list, _ := Processes(tree, PathProcesses).Processes()
	if strings.ContainsRune(list[0].Name, 0x1b) || list[0].Name != "evil?[2Jname" {
		t.Fatalf("name = %q", list[0].Name)
	}
}

func TestOSTreeListsARealDirectory(t *testing.T) {
	if _, err := OSTree().ReadDir("/proc/self"); err != nil {
		t.Skipf("no readable /proc on this machine: %v", err)
	}
	if _, err := OSTree().ReadDir("/proc/definitely-not-a-dir"); err == nil {
		t.Fatal("a missing directory was listed without error")
	}
}

func BenchmarkProcesses(b *testing.B) {
	src := Processes(boardTree(), PathProcesses)
	for b.Loop() {
		_, _ = src.Processes()
	}
}
