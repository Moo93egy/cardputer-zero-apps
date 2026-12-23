// Package secure implements the ZeroLink handshake and encrypted channel (see PROTOCOL.md).
package secure

import (
	"bytes"
	"crypto/aes"
	"crypto/cipher"
	"crypto/ecdh"
	"crypto/hkdf"
	"crypto/rand"
	"crypto/sha256"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"errors"
	"sync"
)

// Conn moves whole messages. TCP and Bluetooth LE both provide one.
type Conn interface {
	ReadMsg() ([]byte, error)
	WriteMsg([]byte) error
	Close() error
	Kind() string // "tcp" or "ble"
}

type hello struct {
	V   int    `json:"v"`
	K   string `json:"k,omitempty"`
	E   string `json:"e,omitempty"`
	N   string `json:"n,omitempty"`
	Err string `json:"err,omitempty"`
}

var B64 = base64.RawURLEncoding

var (
	ErrUnknownKey = errors.New("unknown key")
	errHello      = errors.New("bad hello")
)

func Random(n int) []byte {
	b := make([]byte, n)
	rand.Read(b)
	return b
}

type Channel struct {
	Conn
	KeyID string
	in    cipher.AEAD
	out   cipher.AEAD
	inN   uint64
	mu    sync.Mutex
	outN  uint64
}

func nonce(n uint64) []byte {
	b := make([]byte, 12)
	binary.BigEndian.PutUint64(b[4:], n)
	return b
}

func aead(key []byte) cipher.AEAD {
	block, err := aes.NewCipher(key)
	if err != nil {
		panic(err)
	}
	g, err := cipher.NewGCM(block)
	if err != nil {
		panic(err)
	}
	return g
}

func derive(priv *ecdh.PrivateKey, peer string, psk, first, second []byte) (a, b cipher.AEAD, err error) {
	raw, err := B64.DecodeString(peer)
	if err != nil {
		return nil, nil, errHello
	}
	pub, err := ecdh.P256().NewPublicKey(raw)
	if err != nil {
		return nil, nil, errHello
	}
	shared, err := priv.ECDH(pub)
	if err != nil {
		return nil, nil, errHello
	}
	salt := sha256.Sum256(append(bytes.Clone(first), second...))
	keys, err := hkdf.Key(sha256.New, append(shared, psk...), salt[:], "zerolink v1", 64)
	if err != nil {
		return nil, nil, err
	}
	return aead(keys[:32]), aead(keys[32:]), nil
}

// Accept runs the device side. lookup returns the pre-shared key of a key id.
func Accept(c Conn, lookup func(id string) []byte) (*Channel, error) {
	first, err := c.ReadMsg()
	if err != nil {
		return nil, err
	}
	var h hello
	if json.Unmarshal(first, &h) != nil || h.V != 1 {
		return nil, errHello
	}
	if n, err := B64.DecodeString(h.N); err != nil || len(n) != 16 {
		return nil, errHello
	}
	psk := lookup(h.K)
	if len(psk) < 16 {
		out, _ := json.Marshal(hello{V: 1, Err: "unknown_key"})
		c.WriteMsg(out)
		return nil, ErrUnknownKey
	}
	priv, err := ecdh.P256().GenerateKey(rand.Reader)
	if err != nil {
		return nil, err
	}
	second, _ := json.Marshal(hello{V: 1, E: B64.EncodeToString(priv.PublicKey().Bytes()), N: B64.EncodeToString(Random(16))})
	in, out, err := derive(priv, h.E, psk, first, second)
	if err != nil {
		return nil, err
	}
	if err := c.WriteMsg(second); err != nil {
		return nil, err
	}
	return &Channel{Conn: c, KeyID: h.K, in: in, out: out}, nil
}

// Dial runs the phone side. Used by the tests and the command-line client.
func Dial(c Conn, keyID string, psk []byte) (*Channel, error) {
	priv, err := ecdh.P256().GenerateKey(rand.Reader)
	if err != nil {
		return nil, err
	}
	first, _ := json.Marshal(hello{V: 1, K: keyID, E: B64.EncodeToString(priv.PublicKey().Bytes()), N: B64.EncodeToString(Random(16))})
	if err := c.WriteMsg(first); err != nil {
		return nil, err
	}
	second, err := c.ReadMsg()
	if err != nil {
		return nil, err
	}
	var h hello
	if json.Unmarshal(second, &h) != nil || h.V != 1 {
		return nil, errHello
	}
	if h.Err != "" {
		return nil, ErrUnknownKey
	}
	out, in, err := derive(priv, h.E, psk, first, second)
	if err != nil {
		return nil, err
	}
	return &Channel{Conn: c, KeyID: keyID, in: in, out: out}, nil
}

func (c *Channel) Send(plain []byte) error {
	c.mu.Lock()
	defer c.mu.Unlock()
	sealed := c.out.Seal(nil, nonce(c.outN), plain, nil)
	c.outN++
	return c.WriteMsg(sealed)
}

func (c *Channel) Recv() ([]byte, error) {
	sealed, err := c.ReadMsg()
	if err != nil {
		return nil, err
	}
	plain, err := c.in.Open(nil, nonce(c.inN), sealed, nil)
	if err != nil {
		return nil, err
	}
	c.inN++
	return plain, nil
}
