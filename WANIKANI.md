# WaniKani fork notes

This is a personal fork of CrossPoint Reader (based on the 2.0.0 tag) that adds a
**WaniKani** entry to the home screen. It shows reviews drawn by the self-hosted
WaniKani server (`sticky/wanikani` stack) and sends answers back.

## What changed from upstream

New files:
- `src/activities/wanikani/WaniKaniActivity.{h,cpp}`: the WaniKani screen
- `src/activities/wanikani/WaniKaniClient.{h,cpp}`: HTTPS client + config loader
- `src/components/icons/languages.h`: home tab icon (lucide "languages")

Small edits to upstream files (expect merge conflicts here when updating):
- `src/activities/ActivityManager.{h,cpp}`: `HomeMenuItem::WANIKANI`, `goToWaniKani()`
- `src/activities/home/HomeActivity.{h,cpp}`: the home menu entry
- `src/components/CoverGridHomeUi.{h,cpp}`: a sixth tab for the cover-grid home
- `src/network/OtaUpdater.cpp`: updates come from at-nl/crosspoint-reader
- `platformio.ini`: `sticky-gh_release` version gets a `-wk` suffix

## Setup on the SD card

Create `/.crosspoint/wanikani.json`:

```json
{
  "server": "https://sticky.truehomelab.com/wanikani",
  "key": "same value as STICKY_KEY in the server's .env",
  "landscape": "cw"
}
```

If the WaniKani screen shows upside down, change `"landscape"` to `"ccw"`.

## Build and flash (Sticky)

```
pio run -e sticky
pio run -e sticky -t upload --upload-port COM16
```

## Using it

- Home -> WaniKani. It asks for Wi-Fi if not connected.
- While a question shows: tap the keys; letters appear in the answer box.
  OK (short press of the AI button) = Enter, Up = backspace, Down = clear.
- Back gesture returns to the home screen.

## Not done yet

- Voice answers (hold to talk). On the Sticky the AI button is also the power
  button, and holding it means "sleep" in CrossPoint, so this needs its own
  button handling.
- Sounds for right and wrong answers.
- A generic "My apps" list so more server-drawn apps need no firmware change.

## Updating from upstream

```
git fetch upstream --tags
git merge 2.1.0   # or the next stable tag
pio run -e sticky
```

Fix conflicts in the files listed above, then test WaniKani and one book.
