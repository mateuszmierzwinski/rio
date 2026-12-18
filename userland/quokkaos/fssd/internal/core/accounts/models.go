package accounts

import "time"

// UserInfo is a user as the panel shows it: never a hash or a secret.
type UserInfo struct {
	Name        string
	Admin       bool
	S3AccessKey string
	Created     time.Time
}

// S3Credentials is an S3 key pair, shown to its owner once.
type S3Credentials struct {
	AccessKey string
	Secret    string
}

// Created is a newly made user with the S3 key pair it was given.
type Created struct {
	User UserInfo
	S3   S3Credentials
}
