package accounts

import (
	"sort"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
)

// service is Service over the configuration repository.
type service struct {
	repo   config.Repository
	hasher Hasher
	sealer Sealer
}

// New is the accounts service.
func New(repo config.Repository, hasher Hasher, sealer Sealer) Service {
	return &service{repo: repo, hasher: hasher, sealer: sealer}
}

func (s *service) NeedsSetup() bool {
	doc := s.repo.Snapshot()
	return config.AdminCount(&doc) == 0
}

// Setup hashes first (slow, outside the lock), then checks inside the same
// Update that writes: two simultaneous setups cannot both create an admin.
func (s *service) Setup(name, password string) (Created, error) {
	if !s.NeedsSetup() {
		return Created{}, ErrSetupDone
	}
	rec, creds, err := s.newRecord(name, password, true)
	if err != nil {
		return Created{}, err
	}
	err = s.repo.Update(func(doc *config.Document) error {
		if config.AdminCount(doc) > 0 {
			return ErrSetupDone
		}
		return addUser(doc, rec)
	})
	if err != nil {
		return Created{}, err
	}
	return Created{User: infoOf(rec), S3: creds}, nil
}

func (s *service) Create(name, password string, admin bool) (Created, error) {
	rec, creds, err := s.newRecord(name, password, admin)
	if err != nil {
		return Created{}, err
	}
	if err := s.repo.Update(func(doc *config.Document) error { return addUser(doc, rec) }); err != nil {
		return Created{}, err
	}
	return Created{User: infoOf(rec), S3: creds}, nil
}

// newRecord validates and builds a user record with a fresh S3 key pair.
func (s *service) newRecord(name, password string, admin bool) (config.User, S3Credentials, error) {
	if !ValidName(name) {
		return config.User{}, S3Credentials{}, ErrInvalidName
	}
	if !ValidPassword(password) {
		return config.User{}, S3Credentials{}, ErrWeakPassword
	}
	hash, err := s.hasher.Hash(password)
	if err != nil {
		return config.User{}, S3Credentials{}, ErrWeakPassword
	}
	rec := config.User{Name: name, Hash: hash, Admin: admin, Created: time.Now().UTC()}
	creds, err := s.newKeyPair(&rec)
	return rec, creds, err
}

// newKeyPair gives rec a new access key and sealed secret; the plain secret
// is returned for the one answer that shows it.
func (s *service) newKeyPair(rec *config.User) (S3Credentials, error) {
	key, err := RandomString(accessKeyAlphabet, accessKeyLen)
	if err != nil {
		return S3Credentials{}, err
	}
	secret, err := RandomString(secretAlphabet, secretLen)
	if err != nil {
		return S3Credentials{}, err
	}
	sealed, err := s.sealer.Seal([]byte(secret), []byte(key))
	if err != nil {
		return S3Credentials{}, ErrRandom
	}
	rec.S3AccessKey, rec.S3Secret = key, sealed
	return S3Credentials{AccessKey: key, Secret: secret}, nil
}

// addUser appends rec unless its name or access key is taken.
func addUser(doc *config.Document, rec config.User) error {
	if config.FindUser(doc, rec.Name) >= 0 {
		return ErrExists
	}
	if findAccessKey(doc, rec.S3AccessKey) >= 0 {
		return ErrRandom
	}
	doc.Users = append(doc.Users, rec)
	return nil
}

// findAccessKey is the index of the user holding key, or -1.
func findAccessKey(doc *config.Document, key string) int {
	for i := range doc.Users {
		if key != "" && doc.Users[i].S3AccessKey == key {
			return i
		}
	}
	return -1
}

func (s *service) List() []UserInfo {
	doc := s.repo.Snapshot()
	out := make([]UserInfo, 0, len(doc.Users))
	for _, u := range doc.Users {
		out = append(out, infoOf(u))
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out
}

func (s *service) Get(name string) (UserInfo, bool) {
	doc := s.repo.Snapshot()
	i := config.FindUser(&doc, name)
	if i < 0 {
		return UserInfo{}, false
	}
	return infoOf(doc.Users[i]), true
}

// infoOf is the shown part of a record.
func infoOf(u config.User) UserInfo {
	return UserInfo{Name: u.Name, Admin: u.Admin, S3AccessKey: u.S3AccessKey, Created: u.Created}
}
