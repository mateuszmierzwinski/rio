package api

import (
	"errors"
	"net/http"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
)

func TestClassifyNeverLeaksUnknownErrors(t *testing.T) {
	status, text := classify(errors.New("open /volumes/DATA/secret: permission denied"))
	if status != http.StatusInternalServerError || text != ErrInternal.Error() {
		t.Fatalf("%d %q", status, text)
	}
	if s, _ := classify(fsys.ErrBadOffset); s != http.StatusRequestedRangeNotSatisfiable {
		t.Fatal("ErrBadOffset")
	}
	if errorClass(errors.New("/x")) != "unclassified" || errorClass(fsys.ErrIO) != "unclassified" || errorClass(ErrCSRF) == "unclassified" {
		t.Fatal("errorClass")
	}
	if stateOr("") != supervisor.StateStopped || stateOr(supervisor.StateRunning) != supervisor.StateRunning {
		t.Fatal("stateOr")
	}
}
