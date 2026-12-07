# PS5 Payload Hub (`ps5_hub.elf`)

A headless, self-updating PS5 native ELF payload launcher built with [`ps5-payload-dev/sdk`](https://github.com/ps5-payload-dev/sdk).

Designed to be invoked directly by [`itsPLK/ps5-webkit-autoloader`](https://github.com/itsPLK/ps5-webkit-autoloader) (via `autoload.txt`), launch your ordered payload chain with configurable delays, auto-discover extra dropped `.elf`/`.bin` payloads, and keep everything — including itself and the WebKit Autoloader — up to date from GitHub Releases.

## Default Payload Chain

1. **`kstuff.elf`** (`EchoStretch/kstuff-ng`) → **10-second pause**
2. **`nanodns.elf`** (`drakmor/nanoDNS`) → 1.5s pause
3. **`shadowmountplus.elf`** (`drakmor/ShadowMountPlus`) → 1.5s pause
4. **`ps5upload.elf`** (`phantomptr/ps5upload`) → 1.5s pause
5. **`pldmgr.elf`** (`itsPLK/ps5-payload-manager`) → 1.5s pause
6. **`ftpsrv-ps5.elf`** (`ps5-payload-dev/ftpsrv`) → 1.0s pause
7. **Any extra `.elf`/`.bin` files** dropped into `/data/ps5_hub/payloads/` (or `/mnt/usb0/ps5_hub/payloads/`)

## How Updates Work

- **Fast & Offline-Safe Boots**: Existing payloads launch immediately. After launching, `ps5_hub.elf` checks GitHub Releases in the background and stages any newer binaries atomically (`.tmp` → ELF magic validation → `fsync` → `rename`) for the next boot.
- **First-Run Bootstrap**: On your very first boot (if `/data/ps5_hub/payloads/` is empty and the PS5 is online), `ps5_hub.elf` automatically downloads the 6 configured payloads before launching them.
- **Drop-In Payloads + Trusted Catalog**: Drop any extra `.elf` or `.bin` into `/data/ps5_hub/payloads/` (or onto a USB drive at `/ps5_hub/payloads/`). It is automatically discovered and launched. If it matches the built-in catalog (e.g., `websrv`, `klogsrv`, `shsrv`, `gdbsrv`, `offact`, `elfldr`, `etaHEN`) or your optional `/data/ps5_hub/catalog.json`, it will also auto-update from its official GitHub repo.
- **WebKit Autoloader Auto-Update**: Checks `itsPLK/ps5-webkit-autoloader` for new releases. When a new version appears, downloads `webkit-autoloader-installer_*.elf`, runs it at the end of the sequence, and shows a PS5 toast notification reminding you to reboot when ready.
- **Self-Update**: Set `self_update.repo` in `/data/ps5_hub/config.json` to your GitHub repo (`"your-user/ps5-payload-hub"`). Whenever you tag a release (`v1.0.1`, etc.), GitHub Actions builds and publishes `ps5_hub.elf`, and your PS5 automatically updates `/data/ps5_autoloader/ps5_hub.elf` for the next boot.

## On-PS5 Folder Layout

```text
/data/ps5_autoloader/
├── autoload.txt                  # Contains a single line: ps5_hub.elf
└── ps5_hub.elf                   # This headless app

/data/ps5_hub/
├── config.json                   # Auto-created on first boot; edit to customize order/delays/repos
├── state.json                    # Tracks last installed GitHub release tags
├── catalog.json                  # Optional custom catalog to auto-match extra dropped payloads
├── hub.log                       # Timestamped run & updater log (auto-rotates at 256 KB)
└── payloads/
    ├── kstuff.elf
    ├── nanodns.elf
    ├── shadowmountplus.elf
    ├── ps5upload.elf
    ├── pldmgr.elf
    ├── ftpsrv-ps5.elf
    └── (any extra .elf/.bin you drop here)
```

## Installation on PS5

1. Build `ps5_hub.elf` via **GitHub Actions** (or Docker on an x86_64 PC — see below).
2. Copy `ps5_hub.elf` and `config/autoload.txt` into `/data/ps5_autoloader/` on your PS5 (via FTP, PS5Upload, or USB).
3. *(Optional)* Pre-copy `config/config.example.json` to `/data/ps5_hub/config.json` if you want to set `self_update.repo` right away. Otherwise `ps5_hub.elf` generates a default `config.json` automatically on first run.
4. *(Tip)* Make sure Payload Manager's own internal **Autoload** tab is left empty so it doesn't launch duplicate payloads alongside `ps5_hub.elf`.
5. Launch **WebKit Autoloader** from your PS5 homescreen!
   - *DNS Note:* If you use `nanoDNS` on `127.0.0.1`, make sure either your 6 payloads are already in `/data/ps5_hub/payloads/` or temporarily use normal DNS on the very first run so bootstrap can fetch `nanodns.elf`. Once `nanodns.elf` is installed, it launches before the updater runs and forwards GitHub queries normally.

## Building `ps5_hub.elf`

### Option A: GitHub Actions (Recommended — works from Android/Termux)

1. Push this directory to a GitHub repository.
2. GitHub Actions (`.github/workflows/build.yml`) automatically runs host unit tests, caches `ps5-payload-sdk` + `mbedTLS` + `libcurl`, and compiles `ps5_hub.elf`.
3. Download `ps5_hub.elf` from the workflow run's **Artifacts** — or push a tag (`git tag v1.0.0 && git push --tags`) to automatically publish a **GitHub Release** that powers on-PS5 self-updates!

### Option B: Docker on x86_64 Linux / Windows / macOS

```bash
docker build -t ps5-hub-sdk -f Dockerfile.sdk .
docker run --rm -v "$(pwd)":/src -w /src ps5-hub-sdk make clean all
```

### Running Host Unit Tests

```bash
make test-host
```
