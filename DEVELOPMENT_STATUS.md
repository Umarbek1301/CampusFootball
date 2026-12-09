# Development status

## Milestone 4 — Telegram login + finished frontend (this package)

### Added
- **Telegram Mini App login** (`telegram_auth`, `crypto`): `Authorization: tma <initData>` verified with
  HMAC-SHA256 (key `WebAppData` + bot token), constant-time compare, `auth_date` freshness window, duplicate/malformed
  field rejection. Self-contained SHA-256/HMAC — no OpenSSL needed.
- **Config** (`app_config`): `backend/config.txt` and/or environment variables. Token set → Telegram-only mode;
  no token → development mode with a visible banner. Malformed token/values stop the server with a clear message.
- Telegram-owned profile fields (username, photo) come from the verified login, not the request body, and re-sync on
  every login. Rosters/organizer expose public fields only. `GET /api/config`.
- Frontend: **My games** (joined / organizing, upcoming / past & cancelled, counts, summary), login gate and
  session-expired screens, username optional with friendly wording, invite/share links + `startapp` deep links,
  Telegram BackButton, avatar fallback, demo-data loader (dev only), 4-tab navigation.
- `TELEGRAM_SETUP.md`, `config.example.txt`, updated README.

### Changed from Milestone 3
- Idle-connection timeout 1 s → 2 s (requests may arrive through a tunnel).
- Roster/organizer JSON no longer includes `studentId`, `school`, `community` (own profile still does).

### Verification performed (Linux, g++ 13.3, CMake Release, Chromium via Playwright)
- Core tests: 121 checks, 0 failures (incl. RFC 4231 HMAC vectors, SHA-256 padding edge lengths, Python-signed initData).
- `api_test.py` 73 · `telegram_auth_test.py` 46 · `e2e_test.py` 66 · `e2e_telegram_test.py` 35 — all 0 failures, no console errors.
- Found and fixed while testing: broken-image icon when a Telegram photo URL fails to load.
- `node --check frontend/app.js`: passed. Clean Release build from the extracted ZIP: no warnings.

### Not verified
- Behaviour inside the real Telegram app (iOS/Android/Desktop WebViews), BotFather menus as they look today, share-sheet deep links.
- Windows/CLion build and run.

### Still outstanding (future work)
Bot notifications and reminders, `/start` replies from a bot process, public hosting, concurrency-safe storage, rate limiting.

## Milestone 3 — frontend integration
Real API integration for matches, profile, create/join/leave and organizer actions; idle-connection and SIGPIPE
fixes; static serving of the frontend; organizer profile in match JSON.
