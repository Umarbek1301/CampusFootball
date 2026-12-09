# Campus Football — Telegram Mini App + C++ backend

C++17 backend and browser frontend for organizing campus football matches (7v7 and 11v11).
The frontend runs inside Telegram as a Mini App and signs users in with their Telegram account;
the server verifies Telegram's signature with your bot token.

**Start here for Telegram: [TELEGRAM_SETUP.md](TELEGRAM_SETUP.md)** (put the token in `backend/config.txt`, run a tunnel, set the URL in BotFather).

> Not production hosting. Bot notifications, reminders and public hosting are future work
> (see [Limitations](#limitations)).

## What works

- **Telegram login:** `initData` is verified (HMAC-SHA256 with the bot token, freshness check). Username and photo come from Telegram; the dev header is rejected when a token is configured.
- Match list with **All / 7 vs 7 / 11 vs 11** filters, real rosters and player profile info
- **My games:** matches you joined and matches you organize, each with Upcoming and Past & cancelled (history)
- Profile with the football-pitch position selector (tap once = can play, twice = main, third = clear)
- Create matches (30–90 min, future kickoff, no stadium overlap, back-to-back allowed), join / leave (3-hour cutoff)
- Organizer controls: rename teams, reschedule, cancel, remove players
- **Invite friends** (share sheet with a deep link that opens the match) when `BOT_USERNAME` is set
- Telegram niceties: BackButton, theme colors; friendly screens for "open from Telegram" and "session expired"
- Development mode (no token): account switcher and a **Load demo players & matches** button

## Companion bot and production deploy

`bot/bot.py` (Python 3, standard library only) is the Telegram side of the app:

- `/start` welcome card with a banner and the **Open app** button; the chat menu button opens the Mini App
- `/matches`, `/my`, `/help`, `/lang` — English by default, Russian for Russian-language Telegram clients or after `/lang`
- invite links `t.me/<bot>?start=m<ID>` reply with a button that opens that match (`/?match=<ID>`)
- notifications: someone joined/left your match, match full, match rescheduled or cancelled, reminder 2 h before kickoff
- on start it sets the bot's commands, descriptions and menu button

It reads matches from `GET /api/internal/matches` with the `X-Internal-Key` header (`INTERNAL_API_KEY`, same value in
`config.txt` and the bot's environment). Keep that path closed in the reverse proxy (`location /api/internal/ { return 404; }`).

Production (the current server): `campus-football-api.service` runs the API on 127.0.0.1:8097 with `TZ=Asia/Tashkent`,
`campus-football-bot.service` runs the bot with `bot/bot.env`, nginx + Let's Encrypt serve `https://futbol.raxel.uz`.

## Layout

```
bot/        bot.py — Telegram bot (menu, /matches, notifications, reminders)
backend/    C++17 service layer, TXT storage, HTTP API (also serves the frontend), config.example.txt
frontend/   index.html, app.js, styles.css, assets/
tests/      api_test.py, telegram_auth_test.py, e2e_test.py, e2e_telegram_test.py
TELEGRAM_SETUP.md   step-by-step bot connection, troubleshooting, exhibition checklist
```

## Build and run

Requirements: a C++17 compiler and CMake 3.16+. No other libraries (SHA-256/HMAC are built in).

```bash
cd backend
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure   # core tests
./build/campus_football_api                              # http://127.0.0.1:8080
```

Windows: the executable is `build\Release\campus_football_api.exe` (MSVC) or `build\campus_football_api.exe` (MinGW). A port can be given as the first argument.

The server creates `data/` (`profiles.txt`, `matches.txt`) in its **working directory** — start it from `backend/` so data always lives in one place, and back that folder up. One server per data folder.

**CLion:** open the `backend` folder as the project; in *Run → Edit Configurations → campus_football_api* set *Working directory* to the `backend` folder. The frontend folder and `config.txt` are found automatically from `backend/`, `backend/cmake-build-*/` or the project root.

### Settings (`backend/config.txt`, copied from `config.example.txt`)

| Key | Meaning |
|---|---|
| `TELEGRAM_BOT_TOKEN` | Your bot token. Set = Telegram login required. Empty/missing = development mode. |
| `BOT_USERNAME`, `MINI_APP_SHORT_NAME` | Optional; enable share links and the "Open in Telegram" button. |
| `AUTH_MAX_AGE_SECONDS` | Login validity (default 86400). |
| `ALLOW_DEV_IDENTITY` | Testing only: also accept the dev header. Default false when a token is set. |

Environment variables with the same names override the file. `config.txt` is git-ignored; never share it.

## Tests

```bash
python3 tests/api_test.py              # 73 HTTP checks, development mode (stdlib only)
python3 tests/telegram_auth_test.py    # 46 HTTP checks, Telegram login with a fake bot token (stdlib only)
pip install playwright && playwright install chromium
python3 tests/e2e_test.py              # 66 browser checks, two users, development mode
python3 tests/e2e_telegram_test.py     # 35 browser checks, mocked Telegram WebApp + signed initData
node --check frontend/app.js
```

Core C++ tests (`campus_football_core_tests`, 121 checks) include SHA-256/HMAC against published vectors and
`initData` samples signed by Python's `hashlib`. Tests start their own servers in temporary folders and never touch
your `data/` or `config.txt`. Set `CF_API_BIN` if the API binary is not at `backend/build/campus_football_api`.

## HTTP API

JSON bodies. Identity: `Authorization: tma <initData>` (Telegram mode) or `X-Dev-Telegram-Id` (development only).

| Method | Endpoint | Purpose |
|---|---|---|
| GET | `/api/health`, `/api/config` | Public. `/api/config` tells the frontend the auth mode and bot username. |
| GET | `/api/matches`, `/api/matches/{id}` | Matches with rosters, public player profiles and `organizer` (login required in Telegram mode) |
| GET / PUT | `/api/profile` | Current user's profile (username/photo taken from Telegram when logged in) |
| POST | `/api/matches` | Create match |
| POST | `/api/matches/{id}/join` · `leave` | `{team: "A"\|"B", position}` · unregister |
| POST | `/api/matches/{id}/rename` · `reschedule` · `cancel` · `remove-player` | Organizer only |

`date` = `DD/MM/YYYY`, times `HH:MM` (server local time), `playersPerTeam` 7 or 11, positions `GK CB LB RB CDM CM AM LW RW CF`.
Errors: `{"ok":false,"message":"..."}` with 400/401/403/404/413. Rosters show only public profile fields
(no student ID, school or community).

## Limitations

- **Not tested inside the real Telegram app.** The login algorithm follows Telegram's documentation and is verified against an independent implementation and a mocked WebApp, but the first real-phone run is yours — follow TELEGRAM_SETUP.md and test before the exhibition. Invite links in particular are untested on a phone.
- **Tunnel, not hosting.** The server binds to `127.0.0.1` and is reached through a tunnel; the free tunnel address changes when restarted.
- **Windows** builds (Winsock, timeouts, file replace) have not been compiled by the author; everything was verified on Linux (g++ 13, Chromium).
- Single-threaded server (one request at a time, idle connections dropped after 2 s) and TXT storage that is not safe for concurrent writers — fine for a demo, not for large traffic.
- Matches are interpreted in the server's local time zone; phones are assumed to be in the same zone.
- Logins are valid for 24 h (`AUTH_MAX_AGE_SECONDS`); a Mini App left open longer asks the user to reopen it.

## Future work (not implemented)

Telegram bot messages (notifications, reminders, `/start` replies), public HTTPS hosting, profile editing of
student ID / school / community, concurrency-safe storage, rate limiting.
