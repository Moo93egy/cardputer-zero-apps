package main

import (
	"cmp"
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"os"
	"runtime/debug"
	"sync"
	"time"

	"zerolink/sysx"
)

const registryURL = "https://cardputer.cc/generated/registry.json"

type entry struct {
	Title    string `json:"title"`
	Version  string `json:"version"`
	Summary  string `json:"summary"`
	Icon     string `json:"icon"`
	Download struct {
		Package string `json:"package"`
		URL     string `json:"url"`
		SHA256  string `json:"sha256"`
	} `json:"download"`
}

// registry keeps the parts of the store catalogue that installing and the web page need.
type registry struct {
	mu   sync.Mutex
	url  string
	apps map[string]entry
	at   time.Time
}

func (r *registry) get(ctx context.Context, fresh bool) (map[string]entry, error) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.apps != nil && (!fresh || time.Since(r.at) < 5*time.Minute) {
		return r.apps, nil
	}
	ctx, cancel := context.WithTimeout(ctx, 40*time.Second)
	defer cancel()
	var apps map[string]entry
	if r.url[0] == '/' {
		f, err := os.Open(r.url)
		if err != nil {
			return nil, err
		}
		defer f.Close()
		if apps, err = readRegistry(f); err != nil {
			return nil, err
		}
	} else {
		req, err := http.NewRequestWithContext(ctx, "GET", r.url, nil)
		if err != nil {
			return nil, err
		}
		res, err := http.DefaultClient.Do(req)
		if err != nil {
			return nil, sysx.Errf("needs_wifi", "The store catalogue could not be loaded: %v", err)
		}
		defer res.Body.Close()
		if res.StatusCode != 200 {
			return nil, sysx.Errf("failed", "The store catalogue could not be loaded: %s", res.Status)
		}
		if apps, err = readRegistry(http.MaxBytesReader(nil, res.Body, 32<<20)); err != nil {
			return nil, sysx.Errf("failed", "The store catalogue could not be read: %v", err)
		}
	}
	r.apps, r.at = apps, time.Now()
	freeSoon()
	return apps, nil
}

// readRegistry reads one app after the other, because the whole catalogue is megabytes.
func readRegistry(in io.Reader) (map[string]entry, error) {
	apps := map[string]entry{}
	d := json.NewDecoder(in)
	if t, err := d.Token(); err != nil || t != json.Delim('{') {
		return nil, cmp.Or(err, errors.New("not a catalogue"))
	}
	for d.More() {
		name, err := d.Token()
		if err != nil {
			return nil, err
		}
		if name != "apps" {
			var skip json.RawMessage
			if err := d.Decode(&skip); err != nil {
				return nil, err
			}
			continue
		}
		if t, err := d.Token(); err != nil || t != json.Delim('[') {
			return nil, cmp.Or(err, errors.New("not a catalogue"))
		}
		for d.More() {
			var e entry
			if err := d.Decode(&e); err != nil {
				return nil, err
			}
			if sysx.PkgName.MatchString(e.Download.Package) {
				apps[e.Download.Package] = e
			}
		}
		if _, err := d.Token(); err != nil {
			return nil, err
		}
	}
	_, err := d.Token()
	return apps, err
}

// freeSoon gives memory back to the device a moment after something needed a lot of it.
func freeSoon() { freeing.Reset(5 * time.Second) }

var freeing = time.AfterFunc(time.Hour, debug.FreeOSMemory)
