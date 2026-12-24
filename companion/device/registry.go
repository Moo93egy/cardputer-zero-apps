package main

import (
	"context"
	"encoding/json"
	"net/http"
	"os"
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
	var doc struct {
		Apps []entry `json:"apps"`
	}
	if r.url[0] == '/' {
		f, err := os.Open(r.url)
		if err != nil {
			return nil, err
		}
		defer f.Close()
		if err := json.NewDecoder(f).Decode(&doc); err != nil {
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
		if err := json.NewDecoder(http.MaxBytesReader(nil, res.Body, 32<<20)).Decode(&doc); err != nil {
			return nil, sysx.Errf("failed", "The store catalogue could not be read: %v", err)
		}
	}
	apps := make(map[string]entry, len(doc.Apps))
	for _, e := range doc.Apps {
		if sysx.PkgName.MatchString(e.Download.Package) {
			apps[e.Download.Package] = e
		}
	}
	r.apps, r.at = apps, time.Now()
	return apps, nil
}
