package ui

import (
	"time"

	"zeronod/engine"
	"zeronod/link"
)

// demo stands in for a computer, to try the app without one and to take the store pictures.
type demo struct {
	a     *App
	pc    link.PC
	chats map[string][]engine.Item
	list  []engine.Session
}

func (a *App) startDemo() {
	now := time.Now().Unix()
	d := &demo{a: a, pc: link.PC{ID: "demo", Name: "Demo PC"}, list: []engine.Session{
		{ID: "1", Title: "Fix the login page on phones", Folder: "/home/me/webshop", State: engine.Needs, Open: true, Updated: now},
		{ID: "2", Title: "Which database should we use?", Folder: "/home/me/notes-app", State: engine.Needs, Open: true, Updated: now - 60},
		{ID: "3", Title: "Write tests for the parser", Folder: "/home/me/parser", State: engine.Idle, Hosted: true, Updated: now - 900},
		{ID: "4", Title: "اشرح لي هذا الكود", Folder: "/home/me/parser", State: engine.Idle, Updated: now - 7200},
		{ID: "5", Title: "Update the API docs", Folder: "/home/me/webshop", State: engine.Idle, Updated: now - 9000, Cloud: "https://claude.ai/code/session_01DemoDemoDemoDemoDemoDe"}},
		chats: map[string][]engine.Item{
			"1": {{K: engine.KUser, S: "The login button is cut off on phones"}, {K: engine.KText, S: "The form has a **fixed width** of 480 pixels. I'll let it shrink:"}},
			"2": {{K: engine.KUser, S: "Add search to the notes app"}, {K: engine.KText, S: "Search needs a database, so I have a question first."}},
			"3": {{K: engine.KUser, S: "Write tests for the parser"}, {K: engine.KTool, S: "Bash: go test ./..."}, {K: engine.KResult, S: "ok   parser   0.412s"},
				{K: engine.KText, S: "All tests pass. I added:\n\n- empty input\n- nested lists\n- broken quotes"}},
			"4": {{K: engine.KUser, S: "اشرح لي هذا الكود"}, {K: engine.KText, S: "هذا الملف يقرأ النص سطرًا بعد سطر، ثم يبني قائمة من 3 أجزاء باستخدام parser.go."}},
			"5": {{K: engine.KUser, S: "Update the API docs"}, {K: engine.KInfo, S: "Claude works on this in the cloud. Read its answers in the Claude app under Code. TAB shows a QR code that opens it."}},
		}}
	a.demo, a.back = d, d
	a.Known(d.pc)
	c := a.computer(d.pc.ID)
	c.up = true
	d.emit(engine.Event{T: "machine", Machine: &engine.Machine{Name: d.pc.Name, Claude: true, Folders: []string{"/home/me/webshop", "/home/me/notes-app", "/home/me/parser"}}})
	d.sessions()
	c.asks = []*engine.Ask{
		{ID: "a", SID: "1", Tool: "Edit", Title: "Change this file?", Detail: []engine.Item{{K: engine.KTool, S: "/home/me/webshop/login.css"},
			{K: engine.KDiff, S: "-  width: 480px;\n+  width: 100%;\n+  max-width: 480px;\n+  box-sizing: border-box;"}}},
		{ID: "b", SID: "2", Tool: "AskUserQuestion", Questions: []engine.Question{{Question: "Which database should the notes app use?", Header: "Database",
			Options: []engine.Option{{Label: "SQLite", Description: "One file, nothing to install. Right for one user."}, {Label: "PostgreSQL", Description: "A server. Better for many users at once."}}}}},
	}
}

func (d *demo) emit(ev engine.Event) { d.a.Event(d.pc, ev) }

func (d *demo) sessions() {
	d.emit(engine.Event{T: "sessions", Sessions: append([]engine.Session{}, d.list...)})
}

func (d *demo) add(sid string, it ...engine.Item) {
	d.chats[sid] = append(d.chats[sid], it...)
	d.emit(engine.Event{T: "items", SID: sid, Items: it})
}

func (d *demo) Send(_ string, c engine.Command) error {
	switch c.T {
	case "open":
		d.emit(engine.Event{T: "items", SID: c.SID, Reset: true, Items: append([]engine.Item{}, d.chats[c.SID]...)})
	case "send":
		if c.SID == "" {
			c.SID = "new"
			d.list = append(d.list, engine.Session{ID: c.SID, Title: c.Text, Folder: c.Folder, State: engine.Idle, Hosted: true, Updated: time.Now().Unix()})
			d.emit(engine.Event{T: "moved", SID: c.SID})
			d.sessions()
		}
		d.add(c.SID, engine.Item{K: engine.KUser, S: c.Text}, engine.Item{K: engine.KText, S: "This is the demo, so nobody is at work here. Connect your PC with P on the first screen."})
	case "answer":
		sid := map[string]string{"a": "1", "b": "2"}[c.ID]
		text := "Done. The login form fits on phones now."
		if sid == "2" {
			text = "Good, I'll use " + c.Answers["Which database should the notes app use?"] + "."
		} else if c.Choice == "deny" {
			text = "All right, I left the file as it was."
		}
		for i := range d.list {
			if d.list[i].ID == sid {
				d.list[i].State = engine.Idle
			}
		}
		d.sessions()
		d.add(sid, engine.Item{K: engine.KText, S: text})
	}
	return nil
}

func (d *demo) Code() string        { return link.NewCode() }
func (d *demo) CloseCode()          {}
func (d *demo) Forget(string) error { return nil }
