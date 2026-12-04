# Sandesh

Chat and send files to people on the same Wi‑Fi. Nothing goes through the
internet and there's no server or account. Sandesh opens instantly because
your chats are files on your own disk.

- **Just a name.** The first launch asks what friends should call you. Anyone
  on the same network who opens Sandesh shows up by name. Addresses are never
  shown.
- **Private.** Messages and files go straight from one computer to the other
  over TLS 1.3. Each install makes its own key on first run, and a person is
  their key, so nobody else on the network can pose as them or download what
  you offered to someone else.
- **Any size, at Wi‑Fi speed.** Send files or whole folders, even a 100 GB
  game. They stream disk to disk as fast as the network allows, and a dropped
  connection picks up from the exact byte where it stopped. The **Files** tab
  shows live speed in MB/s and Mbps, plus time left.
- **Yours on disk.** Everything lives in `~/.local/share/sandesh`, and
  received files go to `~/Downloads/Sandesh`.
- **Omarchy-native.** Follows the current theme live (colors, light or dark,
  wallpaper, window rounding) and posts Omarchy notifications. Clicking one
  opens that chat.

## Screenshots

![Chatting and offering a folder](docs/screenshot.png)

## Install

### Omarchy / Arch Linux: ready-made package (easiest)

1. Download `sandesh-0.1.0-2-x86_64.pkg.tar.zst` from the
   [latest release](https://github.com/priyanshu643/sandesh/releases/latest).
2. Install it from the folder you downloaded it to:

   ```sh
   sudo pacman -U sandesh-0.1.0-2-x86_64.pkg.tar.zst
   ```

3. Open **Sandesh** from the app launcher (`Super + Space` on Omarchy) and
   type your name. Anyone on the same network who does the same shows up in
   the sidebar.

### Omarchy / Arch Linux: build from source

```sh
git clone https://github.com/priyanshu643/sandesh
cd sandesh
bin/install
```

`bin/install` builds the package and installs it with `makepkg -fsi`, which
asks for your password.

### Any other Linux distro, from source

You need Qt 6 (base, declarative, wayland, imageformats), OpenSSL
development files, and a C++17 compiler.

```sh
git clone https://github.com/priyanshu643/sandesh
cd sandesh && mkdir build && cd build
qmake6 PREFIX=/usr/local ../sandesh.pro
make -j"$(nproc)"
sudo make install
```

### Any Linux distro: Flatpak file

1. Install Flatpak if you don't have it (`sudo pacman -S flatpak` on Arch,
   or see [flatpak.org/setup](https://flatpak.org/setup/)).
2. Download `sandesh-0.1.0-x86_64.flatpak` from the
   [latest release](https://github.com/priyanshu643/sandesh/releases/latest).
3. Install and open it:

   ```sh
   flatpak install --user sandesh-0.1.0-x86_64.flatpak
   flatpak run io.github.priyanshu643.Sandesh
   ```

If you already installed the Arch package, remove it first
(`sudo pacman -R sandesh`) so the launcher doesn't show Sandesh twice.

### Flathub

Coming soon as `io.github.priyanshu643.Sandesh`.

### Firewall

Sandesh uses port **53317** (UDP to find people, TCP to talk to them).
Omarchy's firewall already allows it, because it opens that port for
LocalSend, so there's nothing to do there. If LocalSend is running, Sandesh
moves to port 47100 and tells you the one command needed. On other distros
with a firewall:

```sh
sudo ufw allow 53317
```

### Two laptops with a cable, no router

Run this on both laptops, with your cable's name from `nmcli device`
(for example `enp0s31f6` or `eno1`):

```sh
nmcli con add type ethernet ifname <cable> con-name sandesh-direct ipv4.method link-local ipv6.method link-local
nmcli con up sandesh-direct
```

## Keyboard

| Key | Does |
| --- | --- |
| Enter | Send the message |
| Shift+Enter | New line |
| Space | Start typing |
| Alt+↑ / Alt+↓ | Previous or next chat |
| Ctrl+1 … 9 | Jump to a chat |
| Ctrl+O | Send files |
| Ctrl+Shift+O | Send a folder |
| Ctrl+Tab | Switch between Chat and Files |
| Esc | Close the help, or stop typing |
| ? or F1 | Show the shortcuts |
| Ctrl+Q | Quit (asks first while files are moving) |

You can also drop files or folders onto a chat to send them.

## How fast is it?

Transfers run at whatever your network carries, not your internet speed. On
loopback, where the network isn't the limit, Sandesh moves about 330 MB/s
(2.7 Gbps) with encryption on, so the connection sets the pace:

| Connection | Roughly |
| --- | --- |
| Phone hotspot, 2.4 GHz | 3–6 MB/s (25–50 Mbps) |
| Router or hotspot, 5 GHz | 20–50 MB/s |
| Ethernet cable at 100 Mbps | 11 MB/s |
| Ethernet cable at 1 Gbps | 110 MB/s |

`iw dev <wifi> link` shows the real link rate (`tx bitrate`), and
`cat /sys/class/net/<cable>/speed` shows a cable's. With both a cable and
Wi‑Fi connected, Sandesh uses the cable.

## If you can't see each other

Some college and office networks turn on *client isolation*, which stops
devices on the Wi‑Fi from talking to each other at all. No local app can get
around that. If Sandesh shows nobody while you're both on the same network,
try a phone hotspot or a home router to confirm. If it works there, the
network is isolating clients.

## How it works

- **Discovery:** every two seconds each install broadcasts a small UDP beacon
  (its key fingerprint, name, and port) on port 53317. Someone who stops
  broadcasting for seven seconds goes offline.
- **Chat:** one TLS connection per person. Every message is acknowledged.
  Unacknowledged messages stay pending and are resent when the person is
  back, and the receiver ignores duplicates.
- **Files:** an offer lists the files and sizes. Accepting opens a separate
  connection that streams the bytes on a background thread, written as
  `.part` files and renamed when complete. Paths from the sender are checked,
  so nothing can land outside `~/Downloads/Sandesh`. Existing files are never
  overwritten: a second "Game" arrives as "Game (2)".
- **Storage:** `profile.json`, `peers.json`, `chats/<id>.jsonl` (append-only),
  `transfers/<id>.json`, and `identity/` (the key, readable only by you).

## Development

```sh
bin/build      # build/sandesh
bin/test       # the test suite, offscreen
```

To run two copies on one machine, give the second its own data folder and a
free port:

```sh
SANDESH_HOME=/tmp/sandesh-b SANDESH_PORT=0 build/sandesh
```

C++17 and Qt Quick, built with qmake. The logic is in `src/*.cpp` and the
window is in `src/*.qml`.

## Built with Claude Code

Sandesh was built with help from [Claude Code](https://claude.com/claude-code),
Anthropic's AI coding assistant.

## License

MIT. Theme and language following are adapted from Omacut and Monologue by
David Heinemeier Hansson (MIT).
