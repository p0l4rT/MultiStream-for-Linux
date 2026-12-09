# MultiStream for Linux

**🇬🇧 English · [🇪🇸 Español](README.es.md)**

A native **OBS Studio** plugin to **stream to multi platforms at once** with a
**single encode**, pick a **horizontal or vertical canvas** per channel, and —
best of all — **go live on TikTok just by logging in with your account**, with no
fiddling with stream keys or servers.

> Built for **Linux**. Works the same on **Wayland and X11** — it won't drag you
> out of your comfort zone.

![MultiStream for Linux — dock inside OBS](docs/screenshot.png)

<sub>Dock mockup: real logo for each network, an enable button per channel, a
canvas icon (horizontal/vertical) and a live-state dot — 🟢 live, 🔴 offline,
🟠 connecting.</sub>

---

## ⭐ Go live on TikTok, the easy way

Most plugins force you to copy and paste an RTMP key by hand. Not here:

- Click **🔗 Connect with my browser** and the plugin **reuses your TikTok
  session** from the browser you are **already logged into** (Firefox or Chrome/
  Chromium/Brave/Edge).
- If there's no session, it **opens `tiktok.com/login`**; you sign in normally and
  click the button again. Done.
- The plugin fetches the **RTMP server and key automatically** using the **TikTok
  LIVE Studio** flow, creates the room with your title, and sends the *heartbeat*.
  **It never sees your password.**
- In the dock, a **status dot** next to each channel shows whether it's **live**
  (🟢), **offline** (🔴) or **connecting** (🟠).

And of course you can also stream to **Twitch, Kick, YouTube, Facebook, X,
Instagram and Custom RTMP** — each with its own logo in the list.

---

## What it does

- **"MultiStream for Linux" dock** inside OBS with the channel list and the real
  logo of each network.
- **Add channels**: Twitch, Kick, YouTube, Facebook, **TikTok**, X, Instagram and
  **Custom RTMP**. The RTMP server is pre-filled where it's fixed.
- **Active/inactive button per channel** to include it in the broadcast or not.
- **Canvas per channel**: Horizontal (default) or **Vertical** (uses the **Aitum
  Vertical** canvas, auto-detected).
- **Single encode**: the horizontal video is encoded **once** (inheriting your OBS
  profile settings) and fanned out to every horizontal channel. The vertical one
  uses a second encoder with its own resolution so it **won't come out stretched**.
  Audio is encoded only once.
- **Set title & category per platform**: connect **Twitch** / **Kick** (OAuth —
  you just log in) and the plugin sets your stream **title and category** on
  go-live; pick a **TikTok LIVE topic** too.
- **Automatic go-live window**: when you start streaming in OBS, a window opens
  with one tab per channel to set its title and category/topic — plus a
  **★ Principal (OBS)** tab for the platform OBS itself streams to (its metadata
  is set without sending the video twice). Press **Done** and every enabled
  channel launches.
- **Start / Stop per channel** and **"Stop all"**.
- **Automatic reconnect** per channel, without affecting the others.

---

## Requirements

| For... | You need |
|---|---|
| **The basics (multiple platforms, TikTok, horizontal)** | OBS Studio 30+ |
| **Vertical channel without stretching** | The **[Aitum Vertical](https://aitum.tv/vertical)** plugin installed (auto-detected) |
| **Not hammering the CPU while gaming** | A hardware encoder (**NVENC / AMF / QSV**) in your OBS profile — inherited automatically |
| **TikTok** | Being logged into TikTok in your browser (Firefox or Chromium) |

Important notes:

- **Same bitrate/resolution for all horizontal channels** (they share the
  encoder). Use values every platform accepts (e.g. 6000 kbps, 2 s keyframe, CBR).
- **Upload**: each channel sends its own copy. 5 channels at 6000 kbps ≈ 30 Mbps.
  The "Go Live" window shows the estimate before you start.
- **Vertical** only streams if **Aitum Vertical** is installed and active.

---

## Installation

### Flatpak OBS (recommended on Linux)

```bash
git clone https://github.com/p0l4rT/MultiStream-for-Linux.git
cd MultiStream-for-Linux
bash scripts/build-flatpak.sh
```

The script builds inside the SDK that matches the OBS runtime
(`org.freedesktop.Sdk`) and against OBS's own libs, and **installs** the plugin to:

```
~/.var/app/com.obsproject.Studio/config/obs-studio/plugins/obs-multistream/
```

Restart OBS and enable the **MultiStream for Linux** dock from the *Docks* menu.

### Native OBS (system package)

Requires the OBS headers/libs (libobs + obs-frontend-api), Qt6, libcurl and
SQLite3.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
cmake --install build --prefix ~/.config/obs-studio/plugins
```

---

## Setup & usage, step by step

> Hover the **ⓘ** icons in each window for a short hint on what a field does.

### 1. Add your channels
1. Open the **MultiStream for Linux** dock (OBS **Docks** menu).
2. **＋ Add channel** → pick the **platform** and the **canvas**:
   - **Horizontal** (16:9) or **Vertical** (9:16; needs the *Aitum Vertical*
     plugin).
3. Pick the **mode**:
   - **Manual** — the plugin encodes and streams on its own (paste *server* +
     *key*).
   - **Relay** — reuse OBS's main output **without a second encode** (OBS must be
     live).
   - **TikTok Studio** — go live on TikTok just by logging in.

### 2. Connect your accounts (to set title & category)
- **Twitch** — on the Twitch channel click **Connect Twitch**: a browser opens
  with a code, you approve it, done. *No need to register any app.*
- **Kick** — click **Connect Kick**. The first time it asks for your credentials:
  1. Create an app in **Kick's developer** section.
  2. Register the redirect URL **`http://localhost:3474/callback`** (exactly).
  3. Paste the **Client ID** and **Client Secret** into the form and **Save**.
  4. The browser opens to authorize → connected.
- **TikTok** — **🔗 Connect with my browser** (uses your session; never sees your
  password). LIVE **topics** load automatically.

### 3. Enable the channels
Toggle on the channels you want to launch.

### 4. Go live
1. **Start streaming in OBS** (your main output: *Settings → Stream*).
2. The **Go Live** window opens **automatically**, with one tab per channel:
   - **★ Principal (OBS)** — the platform OBS already streams to. Here you only
     set its **title/category** (the video is **not** sent twice). If that account
     isn't connected yet, click **Connect** right in this tab.
   - **Twitch / Kick** — Title + Category. **TikTok** — Title + Topic.
3. Fill each tab and press **Done — go live**.
4. Every enabled channel launches (*relay* ones reuse OBS's output).
5. To stop: per channel, or **Stop all**. If you end OBS's stream, the *relay*
   channels stop on their own.

> The window opens **every time you start streaming in OBS**. If you **cancel**,
> OBS keeps streaming on its own, without the multistream fan-out.

---

## TikTok: how it works under the hood

The TikTok channel gets its server and key automatically using **your own
session**, just like the official LIVE Studio app:

1. It reads your session from the browser (Firefox stores cookies in plaintext; on
   Chromium it decrypts the local store). **It never asks for or sees your
   password.**
2. It talks to the TikTok LIVE Studio API: creates the room with your title,
   receives the RTMP key, starts the output and sends the *heartbeat* every 5 s.
3. When you stop, it closes the room on TikTok.

> **Disclaimer**: using the LIVE Studio API from an unofficial client may be
> against TikTok's Terms of Service, and TikTok can change or block that API at
> any time. Your account is your responsibility. Always-available alternative:
> manual mode with the key TikTok gives you in LIVE Studio / LIVE Access.

---

## Project layout

```
src/
  plugin-main.cpp        Module load, dock registration
  config.{hpp,cpp}       Channel model and persistence (JSON)
  profile-encoder.*      Reads the OBS profile encoder (single encode)
  stream-engine.*        Shared encoders + one RTMP output per channel
  vertical.*             Aitum Vertical canvas detection
  tiktok/
    tiktok-api.*         Client for the LIVE Studio webcast API
    tiktok-session.*     Per-channel session/cookies
    tiktok-browser.*     Handshake: imports the user's browser session
    tiktok-login.*       Chromium cookie-store decryption
    tiktok-live.*        Orchestration: create room, key, heartbeat, finish
  ui/
    multistream-dock.*   Main panel (logos, active/inactive buttons)
    channel-dialog.*     Add/edit channel
    golive-dialog.*      "Go Live" window
data/icons/              Platform logos (PNG)
```

---

## License

**GPLv2** (OBS-compatible). The TikTok API logic is inspired by the MIT project
[`averagenative/tiktok-live-studio-linux`](https://github.com/averagenative/tiktok-live-studio-linux);
it bundles no TikTok/ByteDance code or assets. Brand icons come from
[Simple Icons](https://simpleicons.org) and belong to their respective owners;
they are used only to identify each platform.
