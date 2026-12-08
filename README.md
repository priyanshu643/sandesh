# Sandesh

Chat, call and send files to people on the same Wi‑Fi, over Tailscale, or
through a relay you run yourself. There's no account, and nothing depends on
anyone else's server. Sandesh opens instantly
because your chats are files on your own disk. It runs on Linux (made for
Omarchy), on Android and on iPhone, and they all talk to each other.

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
- **Groups.** Make a group, chat with everyone in it, and share files with
  all of them at once. Each person gets them straight from you.
- **Voice and video calls.** Call anyone on the network, straight between
  the two devices, with no internet involved. Minimize a call to a small
  card and keep chatting.
- **Go live.** Share your screen with its sound (a game, a video), or play
  a movie or a song from Sandesh for everyone to watch or hear together.
  Everyone on the network, or just one chat, gets a notification and can
  watch on Linux or iPhone.
- **Help a friend.** From a chat's menu, ask to see someone's screen,
  control it, or open their terminal, without walking over. Nothing happens
  until they press **Allow**, a red bar shows them who has access, and
  either of you can stop it anytime.
- **Block and delete.** Block someone and nothing from them reaches you.
  Delete a message for everyone, or a whole chat for both of you. Copy
  messages. Each chat shows a safety code you can compare to be sure
  nobody is in between.
- **Reach people your way.** Under **⋮ → Connections**, turn on any mix of:
  the local network, Tailscale (everyone on your tailnet, wherever they are),
  a relay server for people on other networks, and addresses typed in by
  hand. They all work at once; the most direct path wins.
- **An API for your scripts.** Turn it on in Connections and your own
  scripts and bots can send and read messages over HTTP on this computer.
- **Yours on disk.** Everything lives in `~/.local/share/sandesh`, and
  received files go to `~/Downloads/Sandesh`.
- **Omarchy-native.** Follows the current theme live (colors, light or dark,
  window rounding) and posts Omarchy notifications. Clicking one opens that
  chat. The look is flat and quiet, in the style of Khata.
- **Always reachable.** Closing the window doesn't quit Sandesh: it keeps
  running in the background and starts by itself when you log in, so
  messages, calls and files reach you anytime. Turn that off under **⋮ → Start
  when I log in**; quit with Ctrl+Q, **⋮ → Quit Sandesh**, or `sandesh --quit`.
- **Tells you about updates.** Twice a day Sandesh asks GitHub whether a newer
  version is out, and says so once. Apart from a relay you set up yourself,
  that's the only thing it ever sends to the internet; set
  `SANDESH_NO_UPDATE_CHECK=1` to turn it off.

## Screenshots

![Chatting in a group](docs/screenshot.png)

## Install

### Omarchy / Arch Linux: ready-made package (easiest)

1. Download `sandesh-0.4.0-1-x86_64.pkg.tar.zst` from the
   [latest release](https://github.com/priyanshu643/sandesh/releases/latest).
2. Install it from the folder you downloaded it to:

   ```sh
   sudo pacman -U sandesh-0.4.0-1-x86_64.pkg.tar.zst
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

You need Qt 6 (base, declarative, wayland, imageformats, multimedia),
OpenSSL, Wayland and PulseAudio (libpulse) development files, pkg-config,
and a C++17 compiler. Controlling someone's keyboard uses `wtype`.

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
2. Download `sandesh-0.4.0-x86_64.flatpak` from the
   [latest release](https://github.com/priyanshu643/sandesh/releases/latest).
3. Install and open it:

   ```sh
   flatpak install --user sandesh-0.4.0-x86_64.flatpak
   flatpak run io.github.priyanshu643.Sandesh
   ```

If you already installed the Arch package, remove it first
(`sudo pacman -R sandesh`) so the launcher doesn't show Sandesh twice.

The Flatpak can't open terminals (there's no shell of yours inside it to
offer, and no terminal app to show one in), and typing on someone else's
screen needs `wtype` on the host. For those, use the Arch package.

### iPhone

The iPhone app is in [`ios/`](ios). It isn't on the App Store, so you put it on
your own iPhone from Linux with [xtool](https://github.com/xtool-org/xtool) and
a free Apple ID:

1. Install xtool 1.24 or newer, download Xcode's `.xip` from
   [developer.apple.com](https://developer.apple.com/download/all/?q=xcode),
   and run `xtool setup` (log in with mode **1**, Password).
2. Plug in the iPhone and, from the `ios` folder, run:

   ```sh
   PATH="$PWD/bin:$PATH" xtool dev run
   ```

3. On the iPhone, trust yourself in **Settings → General → VPN & Device
   Management**, and turn on **Developer Mode** (Settings → Privacy &
   Security) when it asks.

With a free Apple ID the app stops opening after 7 days. Run the same command
again to reinstall it; your chats stay. Received files are in **Files → On My
iPhone → Sandesh**. To get messages and calls while Sandesh is in the
background, leave **Keep running in the background** on in Account.

On iPhone you can watch anyone who goes live, see or control a Linux
friend's screen after they allow it, use Tailscale or a relay under Account →
Connections, and block, delete and copy like on Linux. Apple doesn't let
apps share or control an iPhone's own screen, so going live and remote help
start from Linux.

### Android

The Android app is in [`android/`](android) (Kotlin and Jetpack Compose,
Android 11 or newer). It isn't on the Play Store yet. Download
`sandesh-0.4.0.apk` from the
[latest release](https://github.com/priyanshu643/sandesh/releases/latest) on
the phone and open it to install (allow installing from your browser when
Android asks). Sandesh tells you when a newer one is out.

To build it yourself, open the `android` folder in Android Studio and press
Run with your phone plugged in (USB debugging on), or from a terminal:

```sh
cd android
./gradlew assembleRelease   # app/build/outputs/apk/release/app-release.apk
```

Then copy the `.apk` to your phone and open it to install.

On first launch it asks to find nearby devices and to show notifications;
allow both. Received files go to **Download/Sandesh**. **Keep running in the
background** (in Account) keeps a quiet notification up so messages, calls
and files arrive while the phone is locked; if Android still pauses it, tap
**Allow** on the battery card there.

On Android you can chat, make groups, send files and folders, make voice and
video calls, watch anyone who goes live, and see or control a Linux
friend's screen after they press Allow. Account → Connections has the same
local network, Tailscale, relay and address options as Linux. Going live and
sharing the phone's own screen or terminal aren't there yet.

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
| Ctrl+G | Make a group |
| Ctrl+Shift+C | Voice call |
| Ctrl+Shift+V | Video call |
| Esc | Close the help, or stop typing |
| ? or F1 | Show the shortcuts |
| Ctrl+Q | Quit (asks first while files are moving). Closing the window keeps Sandesh running |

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

## Connections: local network, Tailscale, relay, addresses

Open **⋮ → Connections** on Linux, or **Account → Connections** on a phone.
Each way can be on or off, and any mix works at the same time. When someone
is reachable two ways (say Wi‑Fi and the relay), Sandesh uses the most
direct one and switches over by itself when it goes away. Whichever way it
goes, messages, calls and files are encrypted end to end between your two
devices.

- **Local network** (on by default): people on the same Wi‑Fi, cable or
  hotspot appear on their own.
- **Tailscale** (on by default): on Linux, Sandesh asks `tailscale status`
  who is on your tailnet and looks for Sandesh on each of them, wherever they
  are. Phones can't list the tailnet, but once a Linux computer finds a phone
  it remembers it; to reach another phone, add its 100.x address under
  Addresses. Turn on Tailscale on every device first.
- **Relay server**: for people on different networks without Tailscale. Run
  the relay on any machine everyone can reach (a small VPS is plenty; it only
  passes encrypted bytes along):

  ```sh
  sandesh-relay --host relay.example.com      # port 53400 by default
  ```

  It prints a `sandesh://relay?…` link; paste that link on each device. The
  link holds the relay's key, so share it only with people you want there.
  The relay comes with the Linux package (`/usr/bin/sandesh-relay`), and it's
  one Python file with no dependencies besides `openssl`, so you can copy
  [`relay/sandesh-relay`](relay/sandesh-relay) to any server. To keep it
  running, a systemd service like this works:

  ```ini
  # /etc/systemd/system/sandesh-relay.service
  [Service]
  ExecStart=/usr/bin/sandesh-relay --host relay.example.com
  User=sandesh-relay
  Restart=always
  [Install]
  WantedBy=multi-user.target
  ```

  Open TCP port 53400 on that server. The relay sees who is online (ids and
  names) and when people connect, but never what they send.
- **Addresses**: computers and phones to look for directly, by address or
  name: another subnet, a VPN, or a Tailscale device such as `laptop` or
  `100.101.102.103`.

## API for scripts (Linux)

Turn on **API for scripts** in Connections. Sandesh then answers on
`http://127.0.0.1:53380`, only to programs on this computer, and only with
the token shown there (also in `~/.local/share/sandesh/api-token`).

```sh
T=$(cat ~/.local/share/sandesh/api-token)
curl -H "Authorization: Bearer $T" http://127.0.0.1:53380/v1/peers
curl -H "Authorization: Bearer $T" -d '{"to":"Lavi","text":"build finished ✅"}' http://127.0.0.1:53380/v1/send
curl -H "Authorization: Bearer $T" -d '{"to":"Lavi","paths":["/home/me/report.pdf"]}' http://127.0.0.1:53380/v1/files
curl -H "Authorization: Bearer $T" "http://127.0.0.1:53380/v1/messages?chat=Lavi&limit=20"
curl -N -H "Authorization: Bearer $T" http://127.0.0.1:53380/v1/events   # new messages as they arrive
```

`to` and `chat` take a person's or group's name or id. `/v1/events` is a
Server-Sent Events stream: one `data: {…}` line per incoming message.

## If you can't see each other

Some college and office networks turn on *client isolation*, which stops
devices on the Wi‑Fi from talking to each other at all. No local app can get
around that. If Sandesh shows nobody while you're both on the same network,
try a phone hotspot or a home router to confirm. If it works there, the
network is isolating clients. Tailscale or a relay gets around it.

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
- **Groups:** a group is a random ID with a name and a member list. A message
  or file goes from the sender to each member separately, is tracked per
  member until it arrives, and carries the group's name and members, so
  someone who missed an earlier message still catches up.
- **Calls:** ringing and answering travel like messages. Then each side opens
  its own encrypted connection to the other and streams raw 48 kHz audio and
  JPEG video frames. On a LAN that's only a few Mbps, and there's no codec to
  get wrong between Linux and iPhone.
- **Going live:** the screen is copied straight from the compositor
  (wlr-screencopy, the way Omarchy's screenshot tool does it, so there's no
  extra picker), the sound from the speakers' monitor, and a video or song
  is played by Sandesh itself. Each viewer gets its own encrypted connection
  with JPEG pictures (about 15 a second, 1280 wide) and 48 kHz stereo sound;
  pictures are skipped for a viewer whose Wi‑Fi can't keep up.
- **Remote help:** a request shows an Allow/Deny prompt on the other
  computer. Allowed, their screen comes over like a stream; control sends
  mouse moves and clicks to a virtual pointer and keys through `wtype`; a
  terminal is their login shell on a pty, shown in a terminal window on
  your side.
- **Blocking and deleting:** a blocked person's messages, files, calls and
  streams are dropped on arrival. Deleting for everyone sends a small
  "unsend" that the other side turns into "This message was deleted";
  deleting a chat for both asks theirs to clear it too.
- **Safety code:** sixty digits from a SHA-256 of both people's key
  fingerprints. If both screens show the same code, the keys are the ones
  each side expects.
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

The Android app's protocol code is a plain Kotlin module with its own tests,
which run on the computer:

```sh
cd android && ./gradlew :core:test
```

## Built with Claude Code

Sandesh was built with help from [Claude Code](https://claude.com/claude-code),
Anthropic's AI coding assistant.

## License

MIT. Theme and language following are adapted from Omacut and Monologue by
David Heinemeier Hansson (MIT).
