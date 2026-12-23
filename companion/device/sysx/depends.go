package sysx

import (
	"os/exec"
	"regexp"
	"strings"
)

// One alternative of a Depends field, such as "libc6:any (>= 2.38)".
var dependency = regexp.MustCompile(`^([a-z0-9][a-z0-9+.-]*)(?::any)?(?:\s*\((<<|<=|=|>=|>>)\s*(\S+)\))?$`)

// dependenciesMet says whether dpkg can install the package without apt. In doubt it says no.
func dependenciesMet(path string) bool {
	get := func(f string) string {
		out, err := exec.Command("dpkg-deb", "-f", path, f).Output()
		if err != nil {
			return "?"
		}
		return strings.TrimSpace(string(out))
	}
	if get("Conflicts") != "" || get("Breaks") != "" {
		return false
	}
	out, err := exec.Command("dpkg-query", "-W", "-f=${Package}\t${Version}\t${db:Status-Status}\n").Output()
	if err != nil {
		return false
	}
	have := map[string]string{}
	for _, l := range strings.Split(string(out), "\n") {
		if f := strings.Split(l, "\t"); len(f) == 3 && f[2] == "installed" {
			have[f[0]] = f[1]
		}
	}
	return met(get("Pre-Depends"), have) && met(get("Depends"), have)
}

func met(field string, have map[string]string) bool {
	if field == "" {
		return true
	}
	for _, group := range strings.Split(field, ",") {
		ok := false
		for _, alt := range strings.Split(group, "|") {
			m := dependency.FindStringSubmatch(strings.TrimSpace(alt))
			if m == nil {
				continue
			}
			version := have[m[1]]
			if version != "" && (m[2] == "" || exec.Command("dpkg", "--compare-versions", version, m[2], m[3]).Run() == nil) {
				ok = true
				break
			}
		}
		if !ok {
			return false
		}
	}
	return true
}
