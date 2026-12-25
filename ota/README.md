# Updates over Wi-Fi

A board checks its update server once a night (at a minute after 3 AM that's its own), or when
someone presses **Check for updates** on the phone page (under *Messages and updates*). If there's
a newer build, it downloads it, checks it, and restarts into it. **Install updates automatically**
on the phone page turns the nightly check off; the button still works.

- **Signed.** Each channel has a `manifest.json` naming the build number, the app and the art
  pack, with their sizes and SHA-256 hashes, plus `manifest.sig`, an ECDSA P-256 signature made
  with your key. A board takes a manifest only if the signature checks out against the public key
  it was built with (`OTA_PUBKEY`), if it names the board's channel (`OTA_CHANNEL`), and if its
  build is newer than the board's own. Every file has to match its hash before the board uses it.
- **Rollback.** The new app goes into the other app slot and boots on trial. If it crashes or
  restarts before it has run for two minutes, the bootloader goes back to the old one, and that
  build is skipped from then on (publish a newer one to try again).
- **Art.** The pack is rewritten only when its hash differs from what's on the board. Its header
  goes in last, so a download that stops halfway leaves the app drawing with its built-in art
  until the next check fixes it.
- **Private.** The server is a Cloudflare Worker (free plan, no bucket or card needed). The signed
  builds are uploaded with it as its own files, and `run_worker_first` in `wrangler.toml` sends
  every request through `worker.js` first, which hands out a channel's files only to a token for
  that channel. Every deploy checks that a request without a valid token gets nothing (401).
- **Nothing to upload to.** The server only answers GET and HEAD. Builds go up only from your
  computer, with your Cloudflare login, and only builds signed with your key get installed.

## Setting it up (once)

You need a Cloudflare account and Node.js. Run these from this folder (`ota/`) unless noted:

1. `npx wrangler login`
2. Make a token for each board, and keep them in your password manager:
   `python3 -c "import secrets; print(secrets.token_urlsafe(24))"`
3. `npx wrangler secret put TOKENS`, and enter the tokens and their channels as JSON, for
   example `{"<her token>": "gift", "<your token>": "main"}`. (With profiles, put each token in its
   profile's `secrets.h` and run `python3 -I -B tools/ota_publish.py tokens` from the repo root instead.) If wrangler offers to create the
   Worker first, say yes.
4. From the repo root: `python3 -I -B tools/ota_publish.py deploy`. It deploys the Worker, prints
   its address (`https://cyd-ota.<you>.workers.dev`, or set a custom domain in `wrangler.toml`),
   and checks that it refuses requests without a token.
5. Make the signing key (skip if `~/.config/cyd-gift/ota_key.pem` exists already: a new key
   locks out boards built with the old one): `python3 -I -B tools/ota_publish.py keygen` from the
   repo root. Back the key up somewhere safe, like your password manager: without it, boards can
   only be updated over USB.
6. In `src/secrets.h`: `OTA_CHANNEL`, `OTA_PUBKEY` (keygen prints it), `OTA_URL` (the address
   from step 4) and `OTA_TOKEN` (that board's token from step 2). Flash the board over USB once.

## Publishing a build

From the repo root:

```sh
pio run -e app
python3 -I -B tools/ota_publish.py stage gift            # sign it into ota/builds/gift/
python3 -I -B tools/ota_publish.py deploy                # upload, then check nothing is public
python3 -I -B tools/ota_publish.py stage gift --deploy   # ...or both in one go
```

With more than one board, each with its own profile and channel (`tools/profile.py`), `release`
builds and stages them all, each from its own profile (settings, channel, `BOARD_E32`), then links
the profile you were using back in:

```sh
python3 -I -B tools/ota_publish.py release --deploy       # every profile with update settings
python3 -I -B tools/ota_publish.py release gift           # only some, staged but not uploaded
```

A deploy switches every file over at once, so a board never sees a manifest without its files.
`ota/builds/` is the server's whole content (it's gitignored, so builds never reach the repo): a
channel missing from it on your computer is gone from the server after the next deploy, and those
boards just find no update until you stage that channel again.

`stage` refuses a build without a built-in `OTA_URL` and `OTA_TOKEN`: a board that uses the
built-in ones would lose them by installing it and stop updating. `--force` skips that check, for
boards that have both set on their phone page.

To check it from a computer, connect the board over USB and run `python3 -I -B tools/cyd.py ota`
(it only checks) or `tools/cyd.py "ota install"`. Its log lines start with `ota:`.
`python3 -I -B tools/ota_publish.py check URL` checks the server alone.

## The Windows app updates itself too

A personal Windows build (`-DDESK_PERSONAL=ON`, [desktop/README.md](../desktop/README.md)) can take
its updates from the same server, so the app and the boards change together. Give the app a
channel and a token of its own in the profile's `secrets.h`:

```c
#define DESK_OTA_CHANNEL "gift-desk"
#define DESK_OTA_TOKEN "<a new token, made as in step 2>"
```

Then run `python3 -I -B tools/ota_publish.py tokens` once (the server learns the new token), and
`release --deploy` as before: it also builds that profile's `desk-pal.exe` in a podman container
(`build/win-PROFILE/`) and stages it. Hand the first one over by hand; after that the app checks a
minute after it starts and every six hours, takes only a manifest signed with your key for its own
channel, checks the download against the manifest's hash, renames itself to `desk-pal.exe.old`,
puts the new one in its place and restarts. It has to sit in a folder it can write to (not inside
the zip). The public app and the Linux and macOS builds never update themselves.

## Good to know

- A board only installs from its own channel. Build each profile with its own `OTA_CHANNEL`.
- `env:public` has no key, so it never updates itself. The web flasher hands out `env:site`
  instead (next section).
- Unplugging the board in the first two minutes after an update counts as a failed start, and
  that build is skipped. Publish it again with a new build number (rebuild it) if that happens.
- The free plan allows 100,000 requests a day and files up to 25 MiB; an update is four requests.

## Boards flashed from the web flasher

`env:site` is the public build plus updates from the flasher site itself: `OTA_URL` is
`custom_ota_url` in `platformio.ini` (`https://deskpal.nirbhay.dev`), the channel is `public`, and
the key is the public half of yours. No token: there's nothing private in it. `pio run -e site`
then `tools/make_web.py --ota` puts the signed update in `.pio/web/public/` next to the flasher's
files, so deploying the site (`web/README.md`) publishes it too. Builds from source (`env:public`)
never check, so a fork's boards aren't updated from your site. Owners turn it off with **Install
updates automatically** on the phone page.

## Messages and hearts (ntfy)

The board can also get messages through [ntfy](https://ntfy.sh): ntfy.sh, or your own server. Set
them on the phone page under *Messages and updates* (or `NTFY_*` in `src/secrets.h`):

- **Message server:** `https://ntfy.sh` or yours.
- **Topic for messages:** a long random name, since on a shared server the name is the password.
  Send to it from the ntfy app or `curl -d "See you at 7!" -H "Title: Dinner" ntfy.sh/<topic>`. The
  title shows as the message's heading.
- **Topic for hearts back:** another long random name. Subscribe to it in the ntfy app on your phone.
- **Access token:** only for a server with logins.

A message comes in like a letter: your pal brings it, and it's kept under Letters (the newest
eight). A message that's only hearts (❤️, `<3`) gets your pal to show some love instead. On the last
page of a message, and on the Letters page, she can send a heart back.

The board checks every 3 minutes over HTTPS (every 45 seconds over plain HTTP), every half hour
at night (and again soon after she wakes up), and waits longer after each failed check. An HTTPS
request needs more memory than is free while the screen runs, so the pal pauses for a second or
two while it happens (`src/netbg.h`). *Check for messages* on the phone page turns checking off
without losing the settings.
