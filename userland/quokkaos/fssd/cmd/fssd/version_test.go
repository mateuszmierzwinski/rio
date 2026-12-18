package main

import "testing"

func TestVersionOf(t *testing.T) {
	cases := map[[2]string]string{
		{"1.0", "1761000000"}:        "1.0.1761000000",
		{"1.0", ""}:                  "1.0.0",
		{"1.0", "{BUILD_TIMESTAMP}"}: "1.0.0",
	}
	for in, want := range cases {
		if got := versionOf(in[0], in[1]); got != want {
			t.Errorf("versionOf(%q, %q) = %q; want %q", in[0], in[1], got, want)
		}
	}
	if version() == "" {
		t.Fatal("version")
	}
}

func TestPanelPort(t *testing.T) {
	if p, err := panelPort(":8070"); err != nil || p != 8070 {
		t.Fatal("panelPort")
	}
	if _, err := panelPort("8070"); err == nil {
		t.Fatal("bad address accepted")
	}
}
