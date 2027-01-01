package main

import (
	"io"
	"log"
	"os"
	"path/filepath"
	"testing"
)

func TestSharingIsToldToTheKernelAsTheSettingsAsk(t *testing.T) {
	dir := t.TempDir()
	conf, kernel := filepath.Join(dir, "sharing.conf"), filepath.Join(dir, "sharing")
	f := sharingFiles{conf: conf, kernel: kernel, logger: log.New(io.Discard, "", 0)}
	f.Apply() // no settings: off
	if told, _ := os.ReadFile(kernel); string(told) != "off\n" {
		t.Fatalf("%q", told)
	}
	_ = os.WriteFile(conf, []byte("sharing=on\ninput=eth0\noutputs=wlan0\n"), 0o644)
	f.Apply()
	if told, _ := os.ReadFile(kernel); string(told) != "from eth0 to wlan0\n" {
		t.Fatalf("%q", told)
	}
	sharingFiles{conf: conf, kernel: filepath.Join(dir, "none", "sharing"), logger: log.New(io.Discard, "", 0)}.Apply() // nowhere to tell: written down only
}
