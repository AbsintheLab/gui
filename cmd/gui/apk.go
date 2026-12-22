package main

import (
	"archive/zip"
	"bytes"
	"compress/flate"
	"crypto"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/rsa"
	"crypto/sha256"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/binary"
	"encoding/pem"
	"errors"
	"fmt"
	"hash/crc32"
	"io/fs"
	"math/big"
	"os"
	"path/filepath"
	"time"
)

// apk is the zip an app is installed from.
type apk struct {
	buf bytes.Buffer
	zip *zip.Writer
}

func newAPK() *apk {
	a := &apk{}
	a.zip = zip.NewWriter(&a.buf)
	return a
}

// store adds a file as it is, starting at a multiple of align, so the system maps it from the APK
// instead of extracting it.
func (a *apk) store(name string, data []byte, align int) error {
	if err := a.zip.Flush(); err != nil {
		return err
	}
	const header = 30
	at := a.buf.Len() + header + len(name)
	h := &zip.FileHeader{
		Name:               name,
		Method:             zip.Store,
		CRC32:              crc32.ChecksumIEEE(data),
		CompressedSize64:   uint64(len(data)),
		UncompressedSize64: uint64(len(data)),
		Extra:              make([]byte, (align-at%align)%align),
	}
	w, err := a.zip.CreateRaw(h)
	if err == nil {
		_, err = w.Write(data)
	}
	return err
}

func (a *apk) compress(name string, data []byte) error {
	var small bytes.Buffer
	f, _ := flate.NewWriter(&small, flate.BestCompression)
	f.Write(data)
	f.Close()
	if small.Len() >= len(data) {
		return a.store(name, data, 4)
	}
	w, err := a.zip.CreateRaw(&zip.FileHeader{
		Name:               name,
		Method:             zip.Deflate,
		CRC32:              crc32.ChecksumIEEE(data),
		CompressedSize64:   uint64(small.Len()),
		UncompressedSize64: uint64(len(data)),
	})
	if err == nil {
		_, err = w.Write(small.Bytes())
	}
	return err
}

// Signing, with APK Signature Scheme v2: https://source.android.com/docs/security/features/apksigning/v2

type signer struct {
	key  crypto.Signer
	cert []byte // DER
}

// prefixed puts the length of data before it.
func prefixed(data ...[]byte) []byte {
	all := bytes.Join(data, nil)
	return append(binary.LittleEndian.AppendUint32(nil, uint32(len(all))), all...)
}

// digest is of the APK's sections, in chunks of 1 MiB.
func digest(sections ...[]byte) []byte {
	const size = 1 << 20
	var digests []byte
	n := uint32(0)
	for _, s := range sections {
		for len(s) > 0 {
			chunk := s[:min(size, len(s))]
			s = s[len(chunk):]
			h := sha256.New()
			h.Write(binary.LittleEndian.AppendUint32([]byte{0xa5}, uint32(len(chunk))))
			h.Write(chunk)
			digests = h.Sum(digests)
			n++
		}
	}
	h := sha256.New()
	h.Write(binary.LittleEndian.AppendUint32([]byte{0x5a}, n))
	h.Write(digests)
	return h.Sum(nil)
}

// sign finishes the APK and returns it signed.
func (a *apk) sign(s *signer) ([]byte, error) {
	if err := a.zip.Close(); err != nil {
		return nil, err
	}
	all := a.buf.Bytes()
	end := all[len(all)-22:] // the zip has no comment
	dirAt := binary.LittleEndian.Uint32(end[16:])
	files, dir := all[:dirAt], all[dirAt:len(all)-22]

	algorithm := uint32(0x0201) // ECDSA with SHA-256
	if _, ok := s.key.Public().(*rsa.PublicKey); ok {
		algorithm = 0x0103 // RSA PKCS #1 v1.5 with SHA-256
	}
	public, err := x509.MarshalPKIXPublicKey(s.key.Public())
	if err != nil {
		return nil, err
	}
	id := binary.LittleEndian.AppendUint32(nil, algorithm)
	signed := bytes.Join([][]byte{
		prefixed(prefixed(id, prefixed(digest(files, dir, end)))),
		prefixed(prefixed(s.cert)),
		prefixed(), // no additional attributes
	}, nil)
	hash := sha256.Sum256(signed)
	signature, err := s.key.Sign(rand.Reader, hash[:], crypto.SHA256)
	if err != nil {
		return nil, err
	}
	one := prefixed(prefixed(signed), prefixed(prefixed(id, prefixed(signature))), prefixed(public))
	block := prefixed(one)

	pair := binary.LittleEndian.AppendUint64(nil, uint64(4+len(block)))
	pair = binary.LittleEndian.AppendUint32(pair, 0x7109871a)
	pair = append(pair, block...)
	size := binary.LittleEndian.AppendUint64(nil, uint64(len(pair)+8+16))

	end = bytes.Clone(end)
	binary.LittleEndian.PutUint32(end[16:], dirAt+uint32(8+len(pair)+8+16))
	return bytes.Join([][]byte{files, size, pair, size, []byte("APK Sig Block 42"), dir, end}, nil), nil
}

// newKey writes a new signing key and its certificate to path.
func newKey(path string) error {
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return err
	}
	serial, err := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 63))
	if err != nil {
		return err
	}
	now := time.Now()
	info := &x509.Certificate{
		SerialNumber: serial,
		Subject:      pkix.Name{CommonName: "Android app"},
		NotBefore:    now.Add(-24 * time.Hour),
		NotAfter:     now.AddDate(30, 0, 0),
	}
	cert, err := x509.CreateCertificate(rand.Reader, info, info, key.Public(), key)
	if err != nil {
		return err
	}
	der, err := x509.MarshalPKCS8PrivateKey(key)
	if err != nil {
		return err
	}
	out := pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: der})
	out = append(out, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: cert})...)
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600) // never over another key
	if err != nil {
		return err
	}
	if _, err := f.Write(out); err != nil {
		f.Close()
		return err
	}
	return f.Close()
}

// loadKey reads the key at path or, without one, this computer's debug key, made the first time.
func loadKey(path string) (*signer, error) {
	if path == "" {
		dir, err := os.UserConfigDir()
		if err != nil {
			return nil, err
		}
		path = filepath.Join(dir, "gui", "debug.pem")
		if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
			return nil, err
		}
		if err := newKey(path); err != nil && !errors.Is(err, fs.ErrExist) {
			return nil, err
		}
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	s := &signer{}
	for block, rest := pem.Decode(data); block != nil; block, rest = pem.Decode(rest) {
		switch block.Type {
		case "CERTIFICATE":
			if s.cert == nil {
				s.cert = block.Bytes
			}
		case "PRIVATE KEY":
			key, err := x509.ParsePKCS8PrivateKey(block.Bytes)
			if err != nil {
				return nil, fmt.Errorf("%s: %w", path, err)
			}
			s.key, _ = key.(crypto.Signer)
		}
	}
	if s.key == nil || s.cert == nil {
		return nil, fmt.Errorf("%s: it must hold a PRIVATE KEY and its CERTIFICATE", path)
	}
	return s, nil
}
