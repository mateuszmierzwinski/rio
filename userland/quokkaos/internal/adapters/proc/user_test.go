package proc

import (
	"os/user"
	"testing"
)

func TestCredentialResolvesAndClearsGroups(t *testing.T) {
	me, err := user.Current()
	if err != nil {
		t.Skip("no current user")
	}
	cred, err := Credential(me.Username)
	if err != nil || cred.Groups == nil || len(cred.Groups) != 0 {
		t.Fatalf("%+v %v", cred, err)
	}
	if byID, err := Credential(me.Uid + ":" + me.Gid); err != nil || byID.Uid != cred.Uid {
		t.Fatalf("numeric: %+v %v", byID, err)
	}
}

func TestAnUnknownUserIsAnErrorNotRoot(t *testing.T) {
	for _, spec := range []string{"no-such-user-q", "root:no-such-group-q"} {
		if cred, err := Credential(spec); err == nil {
			t.Errorf("%q resolved to %+v", spec, cred)
		}
	}
}
