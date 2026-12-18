package accounts

import (
	"errors"
	"strings"
	"sync"
	"testing"

	"mattmierzwinski.com/rio/lib/go/sealed"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config/configtest"
)

// plainHasher is a fast, obviously fake Hasher: "h:" + password.
type plainHasher struct{}

func (plainHasher) Hash(p string) (string, error) { return "h:" + p, nil }
func (plainHasher) Compare(h, p string) error {
	if h != "h:"+p {
		return errors.New("mismatch")
	}
	return nil
}

func newService(t *testing.T) (Service, *configtest.Memory) {
	t.Helper()
	key, _ := sealed.KeyFromEnv(strings.Repeat("ab", 32))
	box, err := sealed.New(key)
	if err != nil {
		t.Fatal(err)
	}
	repo := configtest.New(config.Document{})
	return New(repo, plainHasher{}, box), repo
}

func TestSetupIsOneShot(t *testing.T) {
	s, _ := newService(t)
	if !s.NeedsSetup() {
		t.Fatal("fresh install needs setup")
	}
	c, err := s.Setup("admin", "password1")
	if err != nil || !c.User.Admin || len(c.S3.AccessKey) != accessKeyLen || len(c.S3.Secret) != secretLen {
		t.Fatalf("setup: %+v %v", c, err)
	}
	if s.NeedsSetup() {
		t.Fatal("still needs setup")
	}
	if _, err := s.Setup("evil", "password2"); !errors.Is(err, ErrSetupDone) {
		t.Fatalf("replay err = %v", err)
	}
	if _, ok := s.Get("evil"); ok {
		t.Fatal("replayed setup created a user")
	}
}

func TestConcurrentSetupMakesOneAdmin(t *testing.T) {
	s, repo := newService(t)
	var wg sync.WaitGroup
	for i := range 10 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			_, _ = s.Setup("admin"+string(rune('a'+i)), "password1")
		}()
	}
	wg.Wait()
	doc := repo.Snapshot()
	if config.AdminCount(&doc) != 1 {
		t.Fatalf("%d admins", config.AdminCount(&doc))
	}
}

func TestCreateValidates(t *testing.T) {
	s, _ := newService(t)
	for _, n := range []string{"", "Admin", "1abc", "a b", strings.Repeat("a", 33), "a/b", "../x"} {
		if _, err := s.Create(n, "password1", false); !errors.Is(err, ErrInvalidName) {
			t.Errorf("name %q err = %v", n, err)
		}
	}
	if _, err := s.Create("bob", "short", false); !errors.Is(err, ErrWeakPassword) {
		t.Fatalf("weak err = %v", err)
	}
	if _, err := s.Create("bob", "password1", false); err != nil {
		t.Fatal(err)
	}
	if _, err := s.Create("bob", "password1", false); !errors.Is(err, ErrExists) {
		t.Fatalf("dup err = %v", err)
	}
}

func TestSecretIsSealedAndOpens(t *testing.T) {
	s, repo := newService(t)
	c, _ := s.Create("bob", "password1", false)
	doc := repo.Snapshot()
	if strings.Contains(doc.Users[0].S3Secret, c.S3.Secret) || doc.Users[0].Hash == "password1" {
		t.Fatal("secret stored in the clear")
	}
	user, admin, secret, ok := s.S3Secret(c.S3.AccessKey)
	if !ok || user != "bob" || admin || string(secret) != c.S3.Secret {
		t.Fatal("S3Secret")
	}
	if _, _, _, ok := s.S3Secret("NOPE"); ok {
		t.Fatal("unknown key found")
	}
}

func TestSealedSecretBoundToItsKey(t *testing.T) {
	s, repo := newService(t)
	a, _ := s.Create("alice", "password1", false)
	b, _ := s.Create("bob", "password1", false)
	_ = repo.Update(func(d *config.Document) error {
		d.Users[1].S3Secret = d.Users[0].S3Secret // copy alice's sealed secret onto bob's key
		return nil
	})
	if _, _, _, ok := s.S3Secret(b.S3.AccessKey); ok {
		t.Fatal("a sealed secret opened under another key")
	}
	if _, _, _, ok := s.S3Secret(a.S3.AccessKey); !ok {
		t.Fatal("alice's own secret should open")
	}
}

func TestPasswordChanges(t *testing.T) {
	s, _ := newService(t)
	_, _ = s.Create("bob", "password1", false)
	if err := s.ChangePassword("bob", "wrong", "password2"); !errors.Is(err, ErrWrongPassword) {
		t.Fatalf("err = %v", err)
	}
	if err := s.ChangePassword("bob", "password1", "password2"); err != nil {
		t.Fatal(err)
	}
	if h, _, _ := s.PasswordHash("bob"); h != "h:password2" {
		t.Fatal("not changed")
	}
	if err := s.ResetPassword("bob", "x"); !errors.Is(err, ErrWeakPassword) {
		t.Fatal("weak reset accepted")
	}
	if err := s.ResetPassword("nobody", "password3"); !errors.Is(err, ErrNotFound) {
		t.Fatal("reset of missing user")
	}
	if err := s.ChangePassword("nobody", "a", "password3"); !errors.Is(err, ErrNotFound) {
		t.Fatal("change of missing user")
	}
}

func TestLastAdminProtected(t *testing.T) {
	s, _ := newService(t)
	_, _ = s.Setup("admin", "password1")
	if err := s.Delete("admin"); !errors.Is(err, ErrLastAdmin) {
		t.Fatalf("delete err = %v", err)
	}
	if err := s.SetAdmin("admin", false); !errors.Is(err, ErrLastAdmin) {
		t.Fatalf("demote err = %v", err)
	}
	_, _ = s.Create("root2", "password1", true)
	if err := s.SetAdmin("admin", false); err != nil {
		t.Fatal(err)
	}
	if err := s.Delete("admin"); err != nil {
		t.Fatal(err)
	}
	if err := s.Delete("admin"); !errors.Is(err, ErrNotFound) {
		t.Fatal("double delete")
	}
	if err := s.SetAdmin("ghost", true); !errors.Is(err, ErrNotFound) {
		t.Fatal("SetAdmin of missing user")
	}
}

func TestDeleteDropsGrants(t *testing.T) {
	s, repo := newService(t)
	_, _ = s.Setup("admin", "password1")
	_, _ = s.Create("bob", "password1", false)
	_ = repo.Update(func(d *config.Document) error {
		d.Shares = []config.Share{{Name: "m", Grants: map[string]config.Access{"bob": config.AccessWrite}}}
		return nil
	})
	if err := s.Delete("bob"); err != nil {
		t.Fatal(err)
	}
	if _, ok := repo.Snapshot().Shares[0].Grants["bob"]; ok {
		t.Fatal("grant survived the user")
	}
}

func TestRotateS3ReplacesKey(t *testing.T) {
	s, _ := newService(t)
	c, _ := s.Create("bob", "password1", false)
	n, err := s.RotateS3("bob")
	if err != nil || n.AccessKey == c.S3.AccessKey || n.Secret == c.S3.Secret {
		t.Fatalf("rotate: %v", err)
	}
	if _, _, _, ok := s.S3Secret(c.S3.AccessKey); ok {
		t.Fatal("old key still works")
	}
	if _, err := s.RotateS3("ghost"); !errors.Is(err, ErrNotFound) {
		t.Fatal("rotate missing")
	}
}

func TestListSortedWithoutSecrets(t *testing.T) {
	s, _ := newService(t)
	_, _ = s.Create("zed", "password1", false)
	_, _ = s.Create("amy", "password1", true)
	l := s.List()
	if len(l) != 2 || l[0].Name != "amy" || !l[0].Admin {
		t.Fatalf("list %+v", l)
	}
}

func TestWriteFailureSurfaces(t *testing.T) {
	s, repo := newService(t)
	repo.Fail()
	if _, err := s.Create("bob", "password1", false); !errors.Is(err, configtest.ErrInjected) {
		t.Fatalf("err = %v", err)
	}
}
