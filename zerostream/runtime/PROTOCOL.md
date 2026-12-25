# Between the app and the extension host

The app starts `zerostream.HostKt` and talks to it over standard input and output: one JSON object per line, one answer
per request, in order. Standard error is a log. The end of the input ends the program.

First line from the host: `{"ready":true}`. Then:

| Request | Answer |
|---|---|
| `{"id":1,"cmd":"load","jars":["/path/a.jar"]}` | `providers`: `key`, `name`, `lang`, `jar`, `types`, `sections` (names on the home page); `failed`: `jar`, `error` |
| `cmd: home`, `provider`, `section` (index), `page` | `rows`: `name`, `wide`, `items`; `more` |
| `cmd: search`, `provider`, `query`, `page` | `items`, `more` |
| `cmd: open`, `provider`, `url` | `name`, `url`, `type`, `poster`, `backdrop`, `plot`, `year`, `minutes`, `score`, `tags`, `cast`, `similar`, `comingSoon`, and either `data` (a film; `live` for a channel) or `episodes` (`data`, `name`, `season`, `episode`, `poster`, `plot`, `minutes`, `version`) with `seasons` (`season`, `name`) |
| `cmd: links`, `provider`, `data` | `links`: `name`, `url`, `quality` (lines, 400 = unknown), `type`, `headers`, `audio`; `subtitles`: `lang`, `url`, `headers` |

An item is `name`, `url`, `type`, `poster`, `posterHeaders`. Every answer has the `id` of its request and `ok`; when `ok` is
false, `error` says why in words for the person.
