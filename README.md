# Desktop Buddy

A small animated fish that lives on an ESP32 touch display under your monitor. It shows
GPU temperature and load, Claude usage limits and tokens, tells you when a Claude Code
session finishes or needs you, and chats through a local Ollama model.

```
Claude Code hooks ──────────┐
Claude Code status line ────┤
~/.claude transcripts ──────┼─> bridge (Python on the PC) ══ USB serial ══> buddy (ESP32)
nvidia-smi ─────────────────┤                              <══ touches ════
Ollama (localhost) ─────────┘
```

The board is only a display, animation engine and touch surface. One bridge process on
the PC gathers everything and sends it down the USB cable as JSON lines. No WiFi.

## Hardware

LCDWIKI / ELEGOO **E32R28T**: ESP32-WROOM-32E, 2.8" ILI9341 240x320, XPT2046 resistive
touch, RGB LED, USB-C (CH340). Pin assignments are in `src/config.h` and `platformio.ini`.
Used in portrait. The speaker amplifier, SD card and battery sense are left unused.

## What it does

| You see | Meaning |
| --- | --- |
| Reading eyes, blue lure | A Claude session is working, or the GPU is busy |
| Hop, confetti, green lure + LED | A session finished ("*project* is ready for you") |
| "!" badge, amber lure + LED | A session needs you (permission prompt, question) |
| Orange and sweating, red lure + LED | GPU at or above 80 °C |
| Asleep on the seabed, dim screen | You have been away from the keyboard for 10 minutes |
| "?" badge, grey | The bridge is not running or the cable is unplugged |

Dots at the top right are one per open Claude session (blue working, amber needs you,
green ready, ring idle). The lower half shows GPU temperature, load and VRAM, the Claude
5-hour and weekly limits with time to reset, and tokens processed today.

Touch:

- **Tap the buddy**: acknowledge alerts (clears the LED), or just tickle it. Too many pokes annoy it.
- **Tap the stats**: menu with Joke, Fact, Status, Roast, Sessions, Settings.
- **Swipe the stats**: session list.
- **Tap a speech bubble**: next page, or dismiss.
- **Hold the buddy**: menu.
- **Hold BOOT for 1.5 s**: touch calibration (also runs on first boot).

## Setup

Requires Python 3.11+, an NVIDIA GPU with `nvidia-smi`, and optionally [Ollama](https://ollama.com).

```powershell
python -m venv .venv
.venv\Scripts\python -m pip install platformio pyserial pytest
```

### Firmware

```powershell
.venv\Scripts\python -m platformio run -t upload
```

The first build downloads the ESP32 toolchain (about 2 GB under `~/.platformio`). Run
PlatformIO as `python -m platformio`: on Windows with Smart App Control the generated
`pio.exe` launcher is blocked. If the bridge is running it holds the COM port, so release
it around a flash:

```powershell
curl.exe -X POST http://127.0.0.1:8765/pause
.venv\Scripts\python -m platformio run -t upload
curl.exe -X POST http://127.0.0.1:8765/resume
```

### Bridge

```powershell
.venv\Scripts\python -m bridge                      # run in a console
.venv\Scripts\python -m bridge.autostart --install  # start hidden at every login
.venv\Scripts\python -m bridge.autostart --remove
```

The log is `%LOCALAPPDATA%\desktop-buddy\bridge.log`.

### Claude Code

```powershell
.venv\Scripts\python -m bridge.install_hooks              # show what would change
.venv\Scripts\python -m bridge.install_hooks --apply      # edit ~/.claude/settings.json (backup written)
.venv\Scripts\python -m bridge.install_hooks --uninstall
```

This adds five background hooks (SessionStart, UserPromptSubmit, Stop, Notification,
SessionEnd) that post the event to the bridge and stay silent if it is not running, and
a status line command. The status line is where Claude Code exposes the 5-hour and weekly
limit percentages, so without it those two bars stay empty. Existing hooks are kept; an
existing status line is never replaced.

One-shot runs (`claude -p ...`) that exit as soon as they answer do not raise an alert.

### The brain

```powershell
ollama pull gemma3:4b
```

Any Ollama chat model works; set `ollama_model` (or `""` to switch the brain off). The
model is loaded only while replying and released after `ollama_keep_alive`.

## Settings

Defaults are in `bridge/config.py`. Override them in `bridge/config.local.toml` (not committed):

```toml
gpu_hot_c = 80             # buddy starts sweating
limit_warn_pct = 80        # speak up when a Claude limit passes this
idle_dim_s = 600           # nap after this long without keyboard/mouse
ollama_model = "gemma3:4b"
chatter_interval_s = 2700  # unprompted remark while you are at the PC (0 = never)
```

Screen brightness, 180° flip and touch calibration are under Settings on the buddy itself.

## Local HTTP API

Bound to `127.0.0.1:8765`; requests from browsers (anything with an `Origin` header) are refused.

| | |
| --- | --- |
| `GET /state` | Everything the bridge knows |
| `GET /shot?scale=2` | PNG of what the buddy is drawing right now |
| `POST /say` | `{"text": "...", "mood": "happy"}` |
| `POST /ask` | `{"kind": "joke"}` or `{"prompt": "..."}` |
| `POST /debug/stats` | `{"gpu": {"temp": 90}, "seconds": 20}` to fake readings |
| `POST /pause`, `/resume` | Release / reopen the COM port |

## Development

```powershell
.venv\Scripts\python -m pytest                       # bridge tests
.venv\Scripts\python tools\buddyctl.py shot out.png  # screenshot without the bridge
.venv\Scripts\python tools\gallery.py sheet.png      # contact sheet of every mood and panel
```

- `src/gfx.*` renders the screen in eight 240x40 strips (19 KB) and redraws only dirty
  strips, which keeps it flicker-free without PSRAM. The same path can send a strip over
  serial instead of to the panel: that is the screenshot.
- `src/face.*` is the buddy: a pose (eyes, lids, mouth, colour) eased toward the current
  mood, with blinking, glancing and swimming on top. The glowing ball on its head (the
  lure) is the status light. Colours are in `src/theme.h`.
- `src/ui.*` is everything else on screen; `src/main.cpp` decides the mood.
- TFT_eSPI's `drawWideLine` / `drawWedgeLine` do not honour the strip's viewport offset;
  use the other smooth primitives.

## Credits

Fonts: Noto Sans Bold (SIL Open Font License 1.1), in the pre-rendered form shipped with
[TFT_eSPI](https://github.com/Bodmer/TFT_eSPI).
