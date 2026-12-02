# Web flasher

A page that installs the public build from the browser, with
[ESP Web Tools](https://github.com/esphome/esp-web-tools) (Chrome or Edge on a computer).

## Building it

```sh
pio run -e site
python3 -I -B tools/make_web.py --ota --repo https://github.com/<you>/<repo>   # --repo is optional
```

`env:site` is the public build plus updates from this site (`ota/README.md`), and `--ota` adds them:
the app, the art pack and a manifest signed with your key, in `.pio/web/public/`. Without your key,
build `env:public` and leave out `--ota`: boards installed from the page then never update.

The site lands in `.pio/web/`: the page, `manifest.json`, the firmware parts and the screenshots
from `docs/media/`. The script stops if anything personal made it into the public build: a value
from `src/secrets.h`, a line of `letters/letters.txt`, or a private pal's name. It names what
leaked, never the value.

To try it before deploying: `python3 -m http.server -d .pio/web 8000`, then open
`http://localhost:8000` in Chrome or Edge (USB access works on localhost) and install to a board.

## Deploying it (Cloudflare Pages)

Once: `npx wrangler login`, then `npx wrangler pages project create desk-pal --production-branch main`.

Each release:

```sh
npx wrangler pages deploy .pio/web --project-name desk-pal --branch main
```

It's served at `https://desk-pal.pages.dev`. A custom domain goes on in the Cloudflare dashboard
(Workers & Pages, desk-pal, Custom domains); this project's is `https://deskpal.nirbhay.dev`.

Before the first deploy, refresh `docs/media/` from the public build: those screenshots are the
page's gallery.

## How it writes the board

Five parts, each at its own address: the bootloader (0x1000), the partition table (0x8000),
boot_app0 (0xe000, start from the first app slot), the app (0x10000) and the art pack (0x350000).
They are never merged into one image, because merging fills the gaps between them, and the gap
after the partition table holds the board's settings (0x9000 to 0xe000). Written separately, an
update keeps Wi-Fi, names and everything else.

A first install asks to erase the board. After that the board runs touch setup (tap the four
targets) and then shows the QR code for phone setup.
