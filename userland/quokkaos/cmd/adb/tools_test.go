package main

import (
	"bytes"
	"errors"
	"io"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/fastboot"
)

var (
	debugger = usbbulk.Interface{Device: 4, Vendor: 0x18d1, Product: 0x4ee7, Class: 0xff, Subclass: 0x42, Protocol: 1}
	loader   = usbbulk.Interface{Device: 6, Vendor: 0x18d1, Product: 0x4ee0, Class: 0xff, Subclass: 0x42, Protocol: 3}
	files    = usbbulk.Interface{Device: 4, Class: 6, Subclass: 1, Protocol: 1}
)

type fakeAdb struct {
	connected bool
	ran       string
	refuse    error
}

func (f *fakeAdb) Connect() (string, error) {
	f.connected = f.refuse == nil
	return "device::", f.refuse
}

func (f *fakeAdb) Shell(command string, w io.Writer) error {
	f.ran = command
	_, err := io.WriteString(w, "ok\n")
	return err
}

type fakeLoader struct{ sent []string }

func (f *fakeLoader) Command(c string) (string, []string, error) {
	f.sent = append(f.sent, c)
	switch c {
	case "getvar:product":
		return "walleye", nil, nil
	case "getvar:all":
		return "", []string{"product: walleye", "secure: yes"}, nil
	case "getvar:none":
		return "", nil, &fastboot.FailError{Reason: "unknown variable"}
	}
	return "", nil, nil
}

func (f *fakeLoader) Getvar(name string) (string, error) {
	v, _, err := f.Command("getvar:" + name)
	return v, err
}

func TestDevicesArePickedByTheirProtocol(t *testing.T) {
	all := []usbbulk.Interface{files, debugger, loader}
	if got, err := pick(all, protocolAdb, -1); err != nil || got != debugger {
		t.Fatalf("the debugger: %+v, %v", got, err)
	}
	if got, err := pick(all, protocolFastboot, 6); err != nil || got != loader {
		t.Fatalf("the boot loader: %+v, %v", got, err)
	}
	if _, err := pick(all, protocolFastboot, 4); !errors.Is(err, errNoDevice) {
		t.Fatalf("a boot loader on a device that has none: %v", err)
	}
	var out bytes.Buffer
	if err := (devicesCommand{all, protocolAdb, &out}).Run(nil); err != nil || out.String() != "device 4\t18d1:4ee7\n" {
		t.Fatalf("the list: %q, %v", out.String(), err)
	}
}

func TestShell(t *testing.T) {
	phone := &fakeAdb{}
	var out bytes.Buffer
	if err := (shellCommand{phone, &out}).Run([]string{"getprop", "ro.product.model"}); err != nil {
		t.Fatal(err)
	}
	if !phone.connected || phone.ran != "getprop ro.product.model" || out.String() != "ok\n" {
		t.Fatalf("ran %q, out %q", phone.ran, out.String())
	}
	if err := (shellCommand{phone, &out}).Run(nil); !errors.Is(err, errUsage) {
		t.Fatalf("no command: %v", err)
	}
	refused := errors.New("not allowed")
	if err := (shellCommand{&fakeAdb{refuse: refused}, &out}).Run([]string{"id"}); !errors.Is(err, refused) {
		t.Fatalf("a device that does not let us in: %v", err)
	}
}

func TestTheBootLoadersCommands(t *testing.T) {
	boot := &fakeLoader{}
	var out bytes.Buffer
	if err := (getvarCommand{boot, &out}).Run([]string{"product"}); err != nil || out.String() != "product: walleye\n" {
		t.Fatalf("a variable: %q, %v", out.String(), err)
	}
	out.Reset()
	if err := (getvarCommand{boot, &out}).Run([]string{"all"}); err != nil || !strings.Contains(out.String(), "secure: yes") {
		t.Fatalf("all: %q, %v", out.String(), err)
	}
	var refused *fastboot.FailError
	if err := (getvarCommand{boot, &out}).Run([]string{"none"}); !errors.As(err, &refused) {
		t.Fatalf("an unknown variable: %v", err)
	}
	if err := (getvarCommand{boot, &out}).Run(nil); !errors.Is(err, errUsage) {
		t.Fatalf("no name: %v", err)
	}
	if err := (plainCommand{boot, "reboot", &out}).Run(nil); err != nil || boot.sent[len(boot.sent)-1] != "reboot" {
		t.Fatalf("reboot: %v", err)
	}
}

func TestTheKeyIsMadeOnceAndReadOnlyByItsOwner(t *testing.T) {
	path := filepath.Join(t.TempDir(), "keys", "adbkey")
	signer := newKeyFile(path, keyName)
	first, err := signer.PublicKey()
	if err != nil || !bytes.HasSuffix(first, []byte(" root@rio\x00")) {
		t.Fatalf("the key: %v", err)
	}
	again, err := newKeyFile(path, keyName).PublicKey()
	if err != nil || !bytes.Equal(first, again) {
		t.Fatalf("a second use made another key: %v", err)
	}
	if signature, err := signer.Sign(bytes.Repeat([]byte{1}, 20)); err != nil || len(signature) != 256 {
		t.Fatalf("a signature: %d bytes, %v", len(signature), err)
	}
	if info, err := filepath.Glob(path); err != nil || len(info) != 1 {
		t.Fatalf("the file: %v", err)
	}
}
