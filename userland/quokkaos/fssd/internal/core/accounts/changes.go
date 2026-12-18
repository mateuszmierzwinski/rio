package accounts

import "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"

func (s *service) ChangePassword(name, current, next string) error {
	hash, _, ok := s.PasswordHash(name)
	if !ok {
		return ErrNotFound
	}
	if s.hasher.Compare(hash, current) != nil {
		return ErrWrongPassword
	}
	return s.ResetPassword(name, next)
}

func (s *service) ResetPassword(name, next string) error {
	if !ValidPassword(next) {
		return ErrWeakPassword
	}
	hash, err := s.hasher.Hash(next)
	if err != nil {
		return ErrWeakPassword
	}
	return s.updateUser(name, func(u *config.User) error {
		u.Hash = hash
		return nil
	})
}

func (s *service) SetAdmin(name string, admin bool) error {
	return s.repo.Update(func(doc *config.Document) error {
		i := config.FindUser(doc, name)
		if i < 0 {
			return ErrNotFound
		}
		if !admin && doc.Users[i].Admin && config.AdminCount(doc) == 1 {
			return ErrLastAdmin
		}
		doc.Users[i].Admin = admin
		return nil
	})
}

// Delete removes the user and every grant naming them, in one write, so a
// user created later under the same name does not inherit old grants.
func (s *service) Delete(name string) error {
	return s.repo.Update(func(doc *config.Document) error {
		i := config.FindUser(doc, name)
		if i < 0 {
			return ErrNotFound
		}
		if doc.Users[i].Admin && config.AdminCount(doc) == 1 {
			return ErrLastAdmin
		}
		doc.Users = append(doc.Users[:i], doc.Users[i+1:]...)
		for j := range doc.Shares {
			delete(doc.Shares[j].Grants, name)
		}
		return nil
	})
}

func (s *service) RotateS3(name string) (S3Credentials, error) {
	var creds S3Credentials
	err := s.updateUser(name, func(u *config.User) error {
		var err error
		creds, err = s.newKeyPair(u)
		return err
	})
	if err != nil {
		return S3Credentials{}, err
	}
	return creds, nil
}

// updateUser runs change on one user's record inside an Update.
func (s *service) updateUser(name string, change func(u *config.User) error) error {
	return s.repo.Update(func(doc *config.Document) error {
		i := config.FindUser(doc, name)
		if i < 0 {
			return ErrNotFound
		}
		return change(&doc.Users[i])
	})
}

func (s *service) PasswordHash(name string) (string, bool, bool) {
	doc := s.repo.Snapshot()
	i := config.FindUser(&doc, name)
	if i < 0 {
		return "", false, false
	}
	return doc.Users[i].Hash, doc.Users[i].Admin, true
}

// S3Secret opens the sealed secret bound (as associated data) to its key,
// so a sealed value copied onto another key in the file does not open.
func (s *service) S3Secret(accessKey string) (string, bool, []byte, bool) {
	doc := s.repo.Snapshot()
	i := findAccessKey(&doc, accessKey)
	if i < 0 {
		return "", false, nil, false
	}
	u := doc.Users[i]
	secret, err := s.sealer.Open(u.S3Secret, []byte(u.S3AccessKey))
	if err != nil {
		return "", false, nil, false
	}
	return u.Name, u.Admin, secret, true
}
