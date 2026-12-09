# Connect the Match Organizer bot — step by step

Goal: open Campus Football as a Mini App inside Telegram, with every user logged in by their
real Telegram account. The server checks Telegram's signature with your bot token, so nobody can
pretend to be someone else.

You need: your bot token, a phone with Telegram, and a free tunnel program (Telegram only opens
`https://` addresses, and your server runs on your own computer).

## 1. Put the bot token in `config.txt`

1. Open the `backend` folder (the one containing `CMakeLists.txt`).
2. Copy `config.example.txt` and rename the copy to **`config.txt`**.
   In CLion: right-click `config.example.txt` → *Copy*, right-click `backend` → *Paste*, name it `config.txt`.
3. Open `config.txt` and fill in:
   - `TELEGRAM_BOT_TOKEN=` your token. Get it in Telegram: **@BotFather → /mybots → Match Organizer → API Token**.
   - `BOT_USERNAME=` your bot's username without `@` (shown in BotFather, ends with `bot`).
4. Save. **Never share this file or the token.** If the token ever leaks, send `/revoke` to BotFather to get a new one.

The server reads `config.txt` from its working directory (or one/two folders above it).
In CLion set *Run → Edit Configurations → campus_football_api → Working directory* to the `backend` folder.

## 2. Start the server and check the banner

Run `campus_football_api` from CLion. The console must say:

```
Config file: config.txt
MODE: TELEGRAM LOGIN ENABLED (bot token loaded; sessions valid for 86400 s)
```

If it says `MODE: DEVELOPMENT`, the token was not found — check the file name (not `config.txt.txt`),
the folder, and that the line is `TELEGRAM_BOT_TOKEN=123456789:AA...` with no spaces inside the token.
A badly formatted token stops the server with a clear message instead of starting.

## 3. Give Telegram an https address (tunnel)

Leave the server running and open a second terminal:

- **Cloudflare (recommended):** install `cloudflared` (Windows: `winget install Cloudflare.cloudflared`), then run  
  `cloudflared tunnel --url http://127.0.0.1:8080`  
  It prints an address like `https://something-random.trycloudflare.com`. Copy it.
- **ngrok:** `ngrok http 8080`. Free ngrok can show a "visit site" warning page that may block the
  Mini App inside Telegram; if you see it, use Cloudflare instead.

Test the address in your phone's browser: you should see the *"Open Campus Football in Telegram"* screen.
That screen is correct — it proves the server is reachable and the login protection is on.

**The free tunnel address changes every time you restart the tunnel.** Start it once, set it in
BotFather (next step), and do not restart it while you are demonstrating.

## 4. Tell BotFather where the app is

1. In Telegram open **@BotFather → /mybots → Match Organizer → Bot Settings → Menu Button**
   and set the button's URL to your tunnel address (title e.g. *Play*).
2. Open your bot. Tap the menu button next to the message box. The app should open and sign you in.

(If BotFather's menus look different from this guide, follow its prompts — the goal is only a button
whose URL is your https address. Main Mini App settings live under *Bot Settings → Configure Mini App*.)

### Optional but recommended: invite links

The **Invite friends** button on a match shares a link that opens that exact match. For that:

1. In BotFather send `/newapp`, pick your bot, and follow the prompts (title, description, picture,
   URL = your tunnel address, **short name**, e.g. `campus`).
2. Put the short name in `config.txt` as `MINI_APP_SHORT_NAME=campus`, restart the server.

Invite links look like `https://t.me/<bot>/<shortname>?startapp=m5`. If you only use the menu button and
leave `MINI_APP_SHORT_NAME` empty, the link is `https://t.me/<bot>?startapp=m5`, which needs a Main Mini
App enabled under *Bot Settings → Configure Mini App*. These links have not been tried on a real phone by
the author of this package — test one before the exhibition.

## 5. Load demo data (so the app is not empty)

Easiest way: **before** you create `config.txt`, start the server without it, open
`http://127.0.0.1:8080/` on your laptop, go to **Profile → Load demo players & matches**, then stop the
server and do steps 1–4. The data is stored in `backend/data/` and stays.

Already configured? Add `ALLOW_DEV_IDENTITY=true` to `config.txt`, restart, open
`http://127.0.0.1:8080/` in your laptop browser, click the button, then **remove that line and restart**.
Demo matches start tomorrow, so load them the day before (or the day of) your exhibition.

## 6. What users experience

- First open: name is prefilled from Telegram; they pick positions on the pitch and save.
- Username comes from Telegram automatically (read-only). People without a username are fine — only
  their display name is shown.
- If someone changes their Telegram username, it updates the next time they open the app.
- *My games* shows matches they joined and organize, with history.

## Troubleshooting

| What you see | Meaning / fix |
|---|---|
| "Open Campus Football in Telegram" inside Telegram | The app was opened as a normal web page. Open it through the bot's menu button / `t.me` link, not by pasting the address into a browser. |
| "Session expired" screen | Look at the server console: `[auth] login rejected: …` tells why. *signature mismatch* = the token in `config.txt` belongs to a different bot than the one that opened the app (or the file has a typo). *expired* = the app was open for more than 24 h — reopen it. *auth_date in the future* = this computer's clock is wrong. |
| Blank page / "Cannot reach the server" | Server or tunnel stopped, or BotFather still has an old tunnel address. |
| You changed the code but nothing changed | Rebuild and restart the server; in Telegram close and reopen the app. |
| `Configuration error` at startup | The message names the bad setting in `config.txt`. |

## Exhibition checklist

- [ ] Server banner says `TELEGRAM LOGIN ENABLED`; demo data loaded; no `ALLOW_DEV_IDENTITY` line.
- [ ] Tunnel started once, address set in BotFather, app opened from your phone **today**, not tomorrow.
- [ ] Laptop: plugged in, sleep disabled, same time zone as the phones (matches use the server's local time).
- [ ] Use your phone's hotspot if the venue Wi-Fi blocks tunnels.
- [ ] Copy the `backend/data` folder somewhere safe (that is all your data).
- [ ] Record a 2-minute screen video of the full flow as a backup if the internet fails.
- [ ] Say clearly what is future work: bot notifications/reminders, public hosting.
