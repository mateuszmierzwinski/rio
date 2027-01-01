package ptp

import (
	"bytes"
	"errors"
	"testing"
)

func TestADeviceSaysWhoItIsAndWhatItHolds(t *testing.T) {
	d := NewDevice(aPhone())
	info, err := d.Open()
	if err != nil || info.Model != "Phone One" || info.Manufacturer != "Maker" || info.Serial != "SERIAL1" {
		t.Fatalf("open: %+v, %v", info, err)
	}
	storages, err := d.Storages()
	if err != nil || len(storages) != 1 || storages[0].Description != "Internal shared storage" || storages[0].Free != 10<<30 {
		t.Fatalf("storages: %+v, %v", storages, err)
	}
	top, err := d.Children(storages[0].ID, RootFolder)
	if err != nil || len(top) != 2 || top[0].Name != "DCIM" || !top[0].IsFolder() {
		t.Fatalf("top: %+v, %v", top, err)
	}
	if err := d.Close(); err != nil {
		t.Fatalf("close: %v", err)
	}
}

func TestAFileIsFoundByItsPathAndFetchedWhole(t *testing.T) {
	for _, shape := range []struct {
		name              string
		chunk             int
		unknown, zeroTail bool
	}{{"one transfer", 0, false, false}, {"packets of 512", 512, false, false}, {"whole transfers and an empty one", 32768, false, true},
		{"no length told", 32768, true, false}} {
		phone := aPhone()
		phone.chunk, phone.unknown, phone.zeroTail = shape.chunk, shape.unknown, shape.zeroTail
		d := NewDevice(phone)
		if _, err := d.Open(); err != nil {
			t.Fatalf("%s: open: %v", shape.name, err)
		}
		o, err := Find(d, 0x00010001, "/dcim/Camera/img_0002.jpg")
		if err != nil || o.Handle != 5 || o.Size != 100_000 || o.Modified != "20261231T120500" {
			t.Fatalf("%s: find: %+v, %v", shape.name, o, err)
		}
		var got bytes.Buffer
		n, err := d.Fetch(o.Handle, &got)
		if err != nil || n != 100_000 || !bytes.Equal(got.Bytes(), phone.files[4].data) {
			t.Fatalf("%s: fetch: %d bytes, %v", shape.name, n, err)
		}
	}
}

func TestWhatIsNotThereAndWhatIsRefused(t *testing.T) {
	phone := aPhone()
	d := NewDevice(phone)
	if _, err := d.Open(); err != nil {
		t.Fatal(err)
	}
	if _, err := Find(d, 0x00010001, "DCIM/Nothing"); !errors.Is(err, ErrNotFound) {
		t.Fatalf("a missing name: %v", err)
	}
	var refused *ResponseError
	if _, err := d.Fetch(99, &bytes.Buffer{}); !errors.As(err, &refused) || refused.Code != 0x2009 {
		t.Fatalf("a wrong handle: %v", err)
	}
	phone.locked = true
	if _, err := d.Storages(); !errors.Is(err, ErrLocked) {
		t.Fatalf("a locked phone: %v", err)
	}
}

func TestASessionLeftOpenIsTakenOver(t *testing.T) {
	phone := aPhone()
	phone.open = true
	if info, err := NewDevice(phone).Open(); err != nil || info.Model != "Phone One" {
		t.Fatalf("open over an open session: %+v, %v", info, err)
	}
}

func TestSafeNames(t *testing.T) {
	for in, want := range map[string]string{"a.jpg": "a.jpg", "../../etc/passwd": ".._.._etc_passwd", "..": "_", "": "_", ".": "_",
		"a\\b": "a_b", "x\x00y\n": "x_y_"} {
		if got := SafeName(in); got != want {
			t.Errorf("SafeName(%q) = %q, want %q", in, got, want)
		}
	}
}

func BenchmarkDecodeObjectInfo(b *testing.B) {
	phone := aPhone()
	raw := phone.objectInfo(phone.files[4])
	for b.Loop() {
		_, _ = decodeObjectInfo(5, raw)
	}
}

func BenchmarkDecodeDeviceInfo(b *testing.B) {
	raw := aPhone().deviceInfo()
	for b.Loop() {
		_, _ = decodeDeviceInfo(raw)
	}
}

func BenchmarkDecodeStorageInfo(b *testing.B) {
	raw := aPhone().storageInfo()
	for b.Loop() {
		_, _ = decodeStorageInfo(1, raw)
	}
}

func BenchmarkDecodeHandles(b *testing.B) {
	raw := array32(make([]uint32, 1000))
	for b.Loop() {
		_, _ = decodeHandles(raw)
	}
}

func BenchmarkEncodeCommand(b *testing.B) {
	for b.Loop() {
		_ = encodeCommand(opGetObjectHandles, 7, 1, 0, RootFolder)
	}
}

func BenchmarkDecodeResponse(b *testing.B) {
	raw := []byte{12, 0, 0, 0, 3, 0, 1, 0x20, 7, 0, 0, 0}
	for b.Loop() {
		_, _ = decodeResponse(raw)
	}
}

func BenchmarkSafeName(b *testing.B) {
	for b.Loop() {
		_ = SafeName("../DCIM/IMG_0001.JPG")
	}
}

func BenchmarkResponseName(b *testing.B) {
	for b.Loop() {
		_ = responseName(0x2009)
	}
}
