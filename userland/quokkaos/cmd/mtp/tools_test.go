package main

import (
	"bytes"
	"errors"
	"io"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ptp"
)

// fakeDevice is a phone's tree in memory.
type fakeDevice struct {
	objects []ptp.Object
	data    map[uint32][]byte
	failAt  uint32 // a handle whose fetch fails half way
}

func (d *fakeDevice) Open() (ptp.DeviceInfo, error) { return ptp.DeviceInfo{Model: "Phone One"}, nil }
func (d *fakeDevice) Close() error                  { return nil }

func (d *fakeDevice) Storages() ([]ptp.Storage, error) {
	return []ptp.Storage{{ID: 1, Description: "Internal", Capacity: 64 << 30, Free: 10 << 30}}, nil
}

func (d *fakeDevice) Children(_, folder uint32) ([]ptp.Object, error) {
	if folder == ptp.RootFolder {
		folder = 0
	}
	var out []ptp.Object
	for _, o := range d.objects {
		if o.Parent == folder {
			out = append(out, o)
		}
	}
	return out, nil
}

func (d *fakeDevice) Fetch(handle uint32, w io.Writer) (int64, error) {
	b := d.data[handle]
	if handle == d.failAt {
		n, _ := w.Write(b[:len(b)/2])
		return int64(n), ptp.ErrShort
	}
	n, err := w.Write(b)
	return int64(n), err
}

// memStore is a store in memory.
type memStore struct {
	files     map[string][]byte
	dirs      map[string]bool
	abandoned int
}

type memFile struct {
	bytes.Buffer
	s    *memStore
	path string
}

func (f *memFile) Keep() error {
	f.s.files[f.path] = f.Bytes()
	return nil
}

func (f *memFile) Abandon() { f.s.abandoned++ }

func (s *memStore) MkdirAll(dir string) error { s.dirs[dir] = true; return nil }
func (s *memStore) Create(path string) (newFile, error) {
	return &memFile{s: s, path: path}, nil
}
func (s *memStore) Size(path string) (int64, bool) {
	b, there := s.files[path]
	return int64(len(b)), there
}

func folder(handle, parent uint32, name string) ptp.Object {
	return ptp.Object{Handle: handle, Parent: parent, Name: name, Format: ptp.FormatFolder}
}

func file(handle, parent uint32, name string, size int) ptp.Object {
	return ptp.Object{Handle: handle, Parent: parent, Name: name, Format: 0x3801, Size: uint32(size), Modified: "20261231T120000"}
}

func aBrowser() (*browser, *fakeDevice, *memStore, *bytes.Buffer) {
	dev := &fakeDevice{
		objects: []ptp.Object{folder(1, 0, "DCIM"), folder(2, 1, "100APPLE"), file(3, 2, "IMG_0001.JPG", 5), file(4, 2, "IMG_0002.JPG", 9),
			folder(5, 1, "../escape"), file(6, 5, "x/../../y.jpg", 3), file(7, 0, "notes.txt", 4)},
		data: map[uint32][]byte{3: []byte("first"), 4: []byte("second!!!"), 6: []byte("bad"), 7: []byte("note")},
	}
	files := &memStore{files: map[string][]byte{}, dirs: map[string]bool{}}
	out := &bytes.Buffer{}
	return &browser{dev: dev, files: files, out: out}, dev, files, out
}

func TestAboutAndList(t *testing.T) {
	b, _, _, out := aBrowser()
	if err := (aboutCommand{b, ptp.DeviceInfo{Manufacturer: "Maker", Model: "Phone One"}}).Run(nil); err != nil {
		t.Fatal(err)
	}
	if err := (listCommand{b}).Run([]string{"DCIM/100APPLE"}); err != nil {
		t.Fatal(err)
	}
	if err := (listCommand{b}).Run(nil); err != nil {
		t.Fatal(err)
	}
	text := out.String()
	for _, want := range []string{"Maker Phone One", "storage 0: Internal, 10240 MiB free of 65536", "         5  20261231T120000  IMG_0001.JPG", "DCIM/", "notes.txt"} {
		if !strings.Contains(text, want) {
			t.Errorf("no %q in:\n%s", want, text)
		}
	}
	if err := (listCommand{b}).Run([]string{"DCIM/none"}); !errors.Is(err, ptp.ErrNotFound) {
		t.Fatalf("a folder that is not there: %v", err)
	}
}

func TestGet(t *testing.T) {
	b, _, files, _ := aBrowser()
	if err := (getCommand{b}).Run([]string{"notes.txt"}); err != nil || string(files.files["notes.txt"]) != "note" {
		t.Fatalf("to its own name: %v, %q", err, files.files["notes.txt"])
	}
	if err := (getCommand{b}).Run([]string{"dcim/100apple/img_0002.jpg", "/tmp/two.jpg"}); err != nil || string(files.files["/tmp/two.jpg"]) != "second!!!" {
		t.Fatalf("to a place named: %v", err)
	}
	if err := (getCommand{b}).Run([]string{"DCIM"}); !errors.Is(err, errIsFolder) {
		t.Fatalf("a folder: %v", err)
	}
	if err := (getCommand{b}).Run(nil); !errors.Is(err, errUsage) {
		t.Fatalf("nothing named: %v", err)
	}
	b.storage = 3
	if err := (getCommand{b}).Run([]string{"notes.txt"}); !errors.Is(err, errNoStorage) {
		t.Fatalf("a storage that is not there: %v", err)
	}
}

func TestPicturesAreCopiedOnceAndStayInsideTheFolder(t *testing.T) {
	b, _, files, out := aBrowser()
	if err := (picturesCommand{b}).Run([]string{"/root/Phone"}); err != nil {
		t.Fatal(err)
	}
	if string(files.files["/root/Phone/100APPLE/IMG_0001.JPG"]) != "first" || string(files.files["/root/Phone/100APPLE/IMG_0002.JPG"]) != "second!!!" {
		t.Fatalf("copied: %v", files.files)
	}
	for name := range files.files {
		if !strings.HasPrefix(name, "/root/Phone/") || strings.Contains(name, "..") && !strings.Contains(name, ".._") {
			t.Errorf("a file outside the folder: %q", name)
		}
	}
	if _, there := files.files["/root/Phone/.._escape/x_.._.._y.jpg"]; !there {
		t.Errorf("the hostile names were not made harmless: %v", files.files)
	}
	if !strings.Contains(out.String(), "3 copied (0 MiB), 0 already there") {
		t.Errorf("the count: %s", out.String())
	}
	out.Reset()
	if err := (picturesCommand{b}).Run([]string{"/root/Phone"}); err != nil || !strings.Contains(out.String(), "0 copied (0 MiB), 3 already there") {
		t.Fatalf("the second run: %v, %s", err, out.String())
	}
}

func TestAFileThatFailsHalfWayIsNotKept(t *testing.T) {
	b, dev, files, _ := aBrowser()
	dev.failAt = 4
	err := (picturesCommand{b}).Run([]string{"/p"})
	if !errors.Is(err, ptp.ErrShort) || !strings.Contains(err.Error(), "IMG_0002.JPG") {
		t.Fatalf("the failure: %v", err)
	}
	if _, there := files.files["/p/100APPLE/IMG_0002.JPG"]; there {
		t.Fatal("half a file was kept under its name")
	}
	if files.abandoned != 1 {
		t.Fatalf("abandoned %d files, want 1", files.abandoned)
	}
}

func TestFoldersNestedWithoutEnd(t *testing.T) {
	b, dev, _, _ := aBrowser()
	dev.objects = []ptp.Object{folder(1, 0, "DCIM")}
	for h := uint32(2); h < 40; h++ {
		dev.objects = append(dev.objects, folder(h, h-1, "deeper"))
	}
	if err := (picturesCommand{b}).Run([]string{"/p"}); !errors.Is(err, errTooDeep) {
		t.Fatalf("forty folders deep: %v", err)
	}
}

func TestTheInterfaceChosen(t *testing.T) {
	debugger := usbbulk.Interface{Device: 4, Class: 0xff, Subclass: 0x42, Protocol: 1}
	camera := usbbulk.Interface{Device: 6, Class: 6, Subclass: 1, Protocol: 1}
	android := usbbulk.Interface{Device: 7, Class: 0xff, Subclass: 0xff, Protocol: 0}
	all := []usbbulk.Interface{debugger, android, camera}
	if got, err := choose(all, -1); err != nil || got != camera {
		t.Fatalf("the first that gives files: %+v, %v", got, err)
	}
	if got, err := choose(all, 7); err != nil || got != android {
		t.Fatalf("the one asked for: %+v, %v", got, err)
	}
	if _, err := choose(all, 4); !errors.Is(err, errNoDevice) {
		t.Fatalf("a debugger is no file store: %v", err)
	}
	if _, err := choose(nil, -1); !errors.Is(err, errNoDevice) {
		t.Fatalf("nothing plugged in: %v", err)
	}
}
