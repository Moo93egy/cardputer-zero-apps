package screen

import (
	"bytes"
	"context"
	_ "embed"
	"encoding/json"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"log"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"

	qrcode "github.com/skip2/go-qrcode"
	"golang.org/x/image/font"
	"golang.org/x/image/font/opentype"
	"golang.org/x/image/math/fixed"

	"zerolink/sysx"
)

//go:embed fonts/DejaVuSansCondensed.ttf
var regularTTF []byte

//go:embed fonts/DejaVuSansCondensed-Bold.ttf
var boldTTF []byte

var (
	bg     = color.RGBA{0x08, 0x0A, 0x0B, 255}
	card   = color.RGBA{0x17, 0x18, 0x1B, 255}
	line   = color.RGBA{0x35, 0x3A, 0x37, 255}
	text   = color.RGBA{0xF5, 0xF6, 0xF2, 255}
	dim    = color.RGBA{0x9A, 0xA0, 0x9C, 255}
	green  = color.RGBA{0x20, 0xE4, 0x7C, 255}
	amber  = color.RGBA{0xFF, 0xB3, 0x4D, 255}
	white  = color.RGBA{255, 255, 255, 255}

	small, normal, strong, big font.Face
)

// loadFonts is not done at the start of the program, because the service needs none.
func loadFonts() {
	small, normal = face(regularTTF, 11), face(regularTTF, 13)
	strong, big = face(boldTTF, 13), face(boldTTF, 22)
}

func face(ttf []byte, size float64) font.Face {
	f, err := opentype.Parse(ttf)
	if err != nil {
		panic(err)
	}
	fc, err := opentype.NewFace(f, &opentype.FaceOptions{Size: size, DPI: 72, Hinting: font.HintingFull})
	if err != nil {
		panic(err)
	}
	return fc
}

func fill(img draw.Image, r image.Rectangle, c color.Color) {
	draw.Draw(img, r, image.NewUniform(c), image.Point{}, draw.Src)
}

// box draws a rounded rectangle.
func box(img *image.RGBA, r image.Rectangle, rad int, c color.Color) {
	for y := r.Min.Y; y < r.Max.Y; y++ {
		for x := r.Min.X; x < r.Max.X; x++ {
			dx := max(r.Min.X+rad-x, x-(r.Max.X-1-rad), 0)
			dy := max(r.Min.Y+rad-y, y-(r.Max.Y-1-rad), 0)
			if dx*dx+dy*dy <= rad*rad+rad/2 {
				img.Set(x, y, c)
			}
		}
	}
}

func write(img draw.Image, f font.Face, x, y int, c color.Color, s string, width int) {
	for len(s) > 0 && font.MeasureString(f, s).Ceil() > width {
		r := []rune(s)
		if len(r) > 2 && r[len(r)-1] == '…' {
			r = r[:len(r)-1]
		}
		s = string(r[:len(r)-1])
		if len(r) > 2 {
			s += "…"
		}
	}
	d := font.Drawer{Dst: img, Src: image.NewUniform(c), Face: f, Dot: fixed.P(x, y)}
	d.DrawString(s)
}

func centered(img draw.Image, f font.Face, y int, c color.Color, s string) {
	w := font.MeasureString(f, s).Ceil()
	write(img, f, max((W-w)/2, 4), y, c, s, W-8)
}

type Phone struct {
	ID   string `json:"id"`
	Name string `json:"name"`
}

// Info is what the service tells the screen.
type Info struct {
	Name      string  `json:"name"`
	IP        string  `json:"ip"`
	SSID      string  `json:"ssid"`
	Bluetooth bool    `json:"bluetooth"`
	BTError   string  `json:"btError"`
	Phones    []Phone `json:"phones"`
	Paired    string  `json:"paired"`
	Job       string  `json:"job"`
	Packages  int     `json:"packages"`
	Apps      int     `json:"apps"`

	Status sysx.Status `json:"status"`
}

type client struct{ http.Client }

func newClient(sock string) *client {
	return &client{http.Client{Timeout: 5 * time.Second, Transport: &http.Transport{
		DialContext: func(ctx context.Context, _, _ string) (net.Conn, error) {
			var d net.Dialer
			return d.DialContext(ctx, "unix", sock)
		}}}}
}

func (c *client) get(path string) ([]byte, error) {
	res, err := c.Get("http://zerolink" + path)
	if err != nil {
		return nil, err
	}
	defer res.Body.Close()
	var b bytes.Buffer
	_, err = b.ReadFrom(res.Body)
	if err == nil && res.StatusCode != 200 {
		err = fmt.Errorf("%s", res.Status)
	}
	return b.Bytes(), err
}

func (c *client) post(path string) (string, error) {
	res, err := c.Post("http://zerolink"+path, "text/plain", nil)
	if err != nil {
		return "", err
	}
	defer res.Body.Close()
	var b bytes.Buffer
	_, err = b.ReadFrom(res.Body)
	return b.String(), err
}

const (
	pgInfo = iota
	pgPair
	pages
)

type ui struct {
	c       *client
	page    int
	info    Info
	err     error
	link    string
	esc     time.Time // since when ESC is held
	hint    bool      // how to leave
	phone   int
	confirm bool
	web     bool // the code is for a browser
	img     *image.RGBA
}

func (u *ui) refresh() {
	b, err := u.c.get("/info")
	if err == nil {
		var in Info
		if err = json.Unmarshal(b, &in); err == nil {
			u.info = in
		}
	}
	u.err = err
	u.phone = max(0, min(u.phone, len(u.info.Phones)-1))
}

func (u *ui) enter() {
	u.confirm = false
	if u.page == pgPair {
		path := "/pair"
		if u.web {
			path += "?web"
		}
		u.link, _ = u.c.post(path)
	} else if u.link != "" {
		u.c.post("/unpair")
		u.link = ""
	}
}

func (u *ui) draw() *image.RGBA {
	if u.img == nil {
		u.img = image.NewRGBA(image.Rect(0, 0, W, H))
	}
	img := u.img
	fill(img, img.Bounds(), bg)
	if u.err != nil {
		centered(img, strong, 70, amber, "The ZeroLink service is not answering")
		centered(img, small, 92, dim, "sudo systemctl restart zerolink.socket")
		u.leaving(img)
		return img
	}
	switch u.page {
	case pgInfo:
		u.drawInfo(img)
	case pgPair:
		u.drawPair(img)
	}
	if u.info.Job != "" {
		fill(img, image.Rect(0, 118, W, 156), bg)
		box(img, image.Rect(10, 134, 310, 153), 7, color.RGBA{0x12, 0x2A, 0x1E, 255})
		centered(img, small, 148, green, u.info.Job)
	}
	next := "→ Pair a phone"
	if u.page == pgPair {
		next = "← Info"
	}
	write(img, small, 10, 167, dim, next, 140)
	if u.page == pgPair && u.info.Paired == "" {
		other := "ENTER: iPhone, iPad"
		if u.web {
			other = "ENTER: Android app"
		}
		write(img, small, 70, 167, green, other, 145)
	}
	write(img, small, W-10-font.MeasureString(small, "Hold ESC to exit").Ceil(), 167, dim, "Hold ESC to exit", 140)
	u.leaving(img)
	return img
}

// leaving explains the ways out, and counts while ESC is held.
func (u *ui) leaving(img *image.RGBA) {
	held := time.Duration(0)
	if !u.esc.IsZero() {
		held = time.Since(u.esc)
	}
	if !u.hint && held < 300*time.Millisecond {
		return
	}
	box(img, image.Rect(24, 38, 296, 132), 10, green)
	box(img, image.Rect(25, 39, 295, 131), 9, card)
	if held >= 300*time.Millisecond {
		centered(img, strong, 70, text, "Keep holding to turn ZeroLink off")
		fill(img, image.Rect(50, 90, 270, 96), line)
		fill(img, image.Rect(50, 90, 50+int(220*min(held.Seconds()/holdToExit.Seconds(), 1)), 96), green)
		return
	}
	centered(img, strong, 60, text, "Hold ESC for 3s to exit")
	centered(img, small, 77, dim, "Turns the phone link off and frees its memory")
	centered(img, strong, 104, green, "ENTER")
	centered(img, small, 120, dim, "Leave, but stay reachable for the phone")
}

func message(title, sub string) *image.RGBA {
	img := image.NewRGBA(image.Rect(0, 0, W, H))
	fill(img, img.Bounds(), bg)
	centered(img, strong, 82, text, title)
	centered(img, small, 102, dim, sub)
	return img
}

func bytesText(n int64) string {
	switch {
	case n >= 10<<30:
		return fmt.Sprintf("%d GB", n>>30)
	case n >= 1<<30:
		return fmt.Sprintf("%.1f GB", float64(n)/(1<<30))
	}
	return fmt.Sprintf("%d MB", n>>20)
}

func uptimeText(s int64) string {
	switch {
	case s >= 86400:
		return fmt.Sprintf("%dd %dh", s/86400, s%86400/3600)
	case s >= 3600:
		return fmt.Sprintf("%dh %dm", s/3600, s%3600/60)
	}
	return fmt.Sprintf("%d min", s/60)
}

func (u *ui) drawInfo(img *image.RGBA) {
	st := u.info.Status
	write(img, strong, 10, 17, text, u.info.Name, 210)
	if st.Battery >= 0 {
		s := fmt.Sprintf("%d%%", st.Battery)
		c := green
		if st.Battery <= 20 {
			c = amber
		}
		if st.Charging {
			s = "charging " + s
		}
		write(img, small, W-10-font.MeasureString(small, s).Ceil(), 17, c, s, 90)
	}
	net := "Not on a network"
	if u.info.IP != "" {
		net = strings.Trim(u.info.SSID+"  "+u.info.IP, " ")
	}
	write(img, small, 10, 33, dim, net, 300)

	percent := func(n int) string {
		if n < 0 {
			return "-"
		}
		return fmt.Sprintf("%d%%", n)
	}
	temp := "-"
	if st.Temp > 0 {
		temp = fmt.Sprintf("%.0f °C", st.Temp)
	}
	swap := "none"
	if st.SwapTotal > 0 {
		swap = bytesText(st.SwapFree) + " free"
	}
	// used is the filled part of a bar, or negative for no bar.
	used := func(free, total int64) float64 {
		if total <= 0 {
			return -1
		}
		return 1 - float64(free)/float64(total)
	}
	cells := []struct {
		label, value string
		used         float64
	}{
		{"Packages", fmt.Sprint(u.info.Packages), -1},
		{"Apps", fmt.Sprint(u.info.Apps), -1},
		{"Running for", uptimeText(st.Uptime), -1},
		{"Storage", bytesText(st.DiskFree) + " free", used(st.DiskFree, st.DiskTotal)},
		{"Memory", bytesText(st.MemFree) + " free", used(st.MemFree, st.MemTotal)},
		{"Swap", swap, used(st.SwapFree, st.SwapTotal)},
		{"Processor", percent(st.CPU), float64(st.CPU) / 100},
		{"Chip", temp, -1},
		{"Phones", fmt.Sprint(len(u.info.Phones)), -1},
	}
	for i, c := range cells {
		x, y := 8+i%3*102, 40+i/3*39
		box(img, image.Rect(x, y, x+99, y+36), 6, card)
		write(img, small, x+8, y+13, dim, c.label, 84)
		write(img, strong, x+8, y+27, text, c.value, 84)
		if c.used >= 0 {
			fill(img, image.Rect(x+8, y+31, x+91, y+33), line)
			col := green
			if c.used > 0.85 {
				col = amber
			}
			fill(img, image.Rect(x+8, y+31, x+8+int(83*min(c.used, 1)), y+33), col)
		}
	}
}

func (u *ui) drawPair(img *image.RGBA) {
	if u.info.Paired != "" {
		centered(img, big, 66, green, "Connected")
		centered(img, normal, 90, text, u.info.Paired+" is paired")
		centered(img, small, 114, dim, "ENTER pairs another phone")
		return
	}
	if u.link == "" {
		if u.web {
			centered(img, strong, 66, amber, "iPhone and iPad need Wi-Fi")
			centered(img, small, 86, dim, "Join the Zero to the same Wi-Fi as the phone first")
			return
		}
		centered(img, normal, 80, dim, "Making a code...")
		return
	}
	q, err := qrcode.New(u.link, qrcode.Low)
	if err != nil {
		centered(img, normal, 80, amber, err.Error())
		return
	}
	q.DisableBorder = true
	bits := q.Bitmap()
	px := 142 / len(bits)
	size := px * len(bits)
	fill(img, image.Rect(4, 4, 4+size+12, 4+size+12), white)
	for y, row := range bits {
		for x, on := range row {
			if on {
				fill(img, image.Rect(10+x*px, 10+y*px, 10+x*px+px, 10+y*px+px), color.Black)
			}
		}
	}
	x := size + 28
	head, how := "Pair Android", [2]string{"Scan this code in the", "ZeroLink phone app."}
	if u.web {
		head, how = "Pair iPhone or iPad", [2]string{"Scan this code with the", "camera, open in Safari."}
	}
	write(img, strong, x, 24, text, head, W-x-4)
	write(img, small, x, 44, dim, how[0], W-x-4)
	write(img, small, x, 58, dim, how[1], W-x-4)
	y := 78
	if u.web {
		write(img, small, x, y, amber, "● Use the same Wi-Fi", W-x-4)
	} else if u.info.Bluetooth {
		write(img, small, x, y, green, "● Bluetooth ready", W-x-4)
	} else {
		write(img, small, x, y, amber, "● "+u.info.BTError, W-x-4)
	}
	switch {
	case u.info.SSID != "":
		write(img, small, x, y+16, green, "● "+u.info.SSID, W-x-4)
	case u.info.IP != "":
		write(img, small, x, y+16, green, "● "+u.info.IP, W-x-4)
	default:
		write(img, small, x, y+16, dim, "○ No Wi-Fi yet: the", W-x-4)
		write(img, small, x, y+30, dim, "phone can set it up", W-x-4)
	}
	if n := len(u.info.Phones); n > 0 {
		fill(img, image.Rect(x, 118, W-10, 119), line)
		name := u.info.Phones[u.phone].Name
		if n > 1 {
			name = fmt.Sprintf("%d/%d %s", u.phone+1, n, name)
		}
		write(img, small, x, 133, text, name, W-x-6)
		switch {
		case u.confirm:
			write(img, small, x, 148, amber, "DEL again removes it", W-x-6)
		case n > 1:
			write(img, small, x, 148, dim, "↑↓ choose, DEL removes", W-x-6)
		default:
			write(img, small, x, 148, dim, "Paired, DEL removes", W-x-6)
		}
	}
}

// key reports false when the app should close and leave the service running.
func (u *ui) key(k key) bool {
	hint := u.hint
	if k != kEsc && k != kEscUp {
		u.hint = false
	}
	switch k {
	case kEsc:
		u.esc = time.Now()
		return true
	case kEscUp:
		if !u.esc.IsZero() {
			u.hint = !hint && !u.confirm
			u.confirm = false
		}
		u.esc = time.Time{}
		return true
	case kLeft, kRight:
		if !hint {
			u.page = (u.page + 1) % pages
			u.enter()
		}
	case kUp, kDown:
		d := 1
		if k == kUp {
			d = -1
		}
		u.confirm = false
		if n := len(u.info.Phones); u.page == pgPair && n > 0 {
			u.phone = (u.phone + d + n) % n
		}
	case kEnter:
		if hint {
			return false
		}
		if u.page == pgPair {
			if u.info.Paired == "" {
				u.web = !u.web
			}
			u.enter()
		}
	case kDel:
		if u.page == pgPair && len(u.info.Phones) > 0 {
			if u.confirm {
				u.c.post("/forget?id=" + url.QueryEscape(u.info.Phones[u.phone].ID))
			}
			u.confirm = !u.confirm
		}
	}
	u.refresh()
	return true
}

// Open makes sure that the service runs, also after Close: systemd starts it for whoever connects.
func Open(sock string) error {
	c := newClient(sock)
	for end := time.Now().Add(15 * time.Second); ; time.Sleep(300 * time.Millisecond) {
		if _, err := c.post("/open"); err == nil || time.Now().After(end) {
			return err
		}
	}
}

// Close ends the service, so that it uses no memory, Bluetooth or network until the app is opened again.
func Close(sock string) error {
	_, err := newClient(sock).post("/close")
	return err
}

const holdToExit = 3 * time.Second // the same as in the launcher, which sends SIGTERM then

// Run shows the app until ESC is held.
func Run(sock string) error {
	loadFonts()
	fb, err := openFB()
	if err != nil {
		return err
	}
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGTERM, syscall.SIGINT, syscall.SIGHUP)
	fb.show(message("Starting ZeroLink...", ""))
	if err := Open(sock); err != nil {
		log.Printf("the service did not start: %v", err)
	}
	u := &ui{c: newClient(sock)}
	u.refresh()
	if u.err == nil && len(u.info.Phones) == 0 {
		u.page = pgPair
		u.enter()
	}
	closed := false
	defer func() {
		if u.link != "" && !closed { // any call would start it again
			u.c.post("/unpair")
		}
	}()
	in := make(chan key, 16)
	keys(in)
	exit := func() {
		closed = true
		if u.info.Job != "" {
			fb.show(message("Closing", "This is finished first: "+u.info.Job))
		} else {
			fb.show(message("ZeroLink is off", "Open it again to use the phone app"))
		}
		Close(sock)
	}
	tick := time.NewTicker(100 * time.Millisecond)
	defer tick.Stop()
	made, seen := time.Now(), time.Now()
	fb.show(u.draw())
	for {
		select {
		case <-stop:
			exit()
			return nil
		case k := <-in:
			made = time.Now()
			if !u.key(k) {
				return nil
			}
		case <-tick.C:
			if !u.esc.IsZero() {
				if time.Since(u.esc) >= holdToExit {
					exit()
					time.Sleep(700 * time.Millisecond) // to read it
					return nil
				}
				break
			}
			if time.Since(seen) < 2*time.Second {
				continue
			}
			seen = time.Now()
			// A code is good for 10 minutes; draw a new one shortly before.
			if u.page == pgPair && time.Since(made) > 9*time.Minute+30*time.Second {
				u.c.post("/unpair")
				u.enter()
				made = time.Now()
			}
			u.refresh()
		}
		fb.show(u.draw())
	}
}

// Shots writes every page as a PNG, for the store listing and for checking the layout.
func Shots(sock, dir string) error {
	loadFonts()
	u := &ui{c: newClient(sock)}
	for p := 0; p <= pages; p++ { // the last one is the pairing page for a browser
		u.page = min(p, pgPair)
		u.web = p == pages
		u.enter()
		u.refresh()
		f, err := os.Create(fmt.Sprintf("%s/%d.png", dir, p+1))
		if err != nil {
			return err
		}
		if err := png.Encode(f, u.draw()); err != nil {
			return err
		}
		f.Close()
	}
	return nil
}
