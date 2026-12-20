# Whisper Flux

> **Read this first.** Whisper Flux is a small, niche take on the idea behind Whisperflow. It is **not** as accurate or as polished. In practice it gets the job done about **90% of the time, sometimes 95%**, and you will occasionally need to fix a word or a line.
>
> It is built for people who know what they want and what they are doing: you are comfortable with a terminal, API keys, code signing and macOS permissions, and you accept an occasional miss in exchange for something tiny and hackable. **It is not for a general audience.** If you want a polished, set-and-forget dictation tool, use Whisperflow.
>
> **Real-world use:** I have used it daily for more than 20 days with no rate-limit problems or other issues, and I only edit the output about 1 time in 20. That is one person's experience on one setup, not a guarantee.
>
> **Deliberately bare:** no beeps, no floating icon or any other indicator while you record, and no settings window. Configuration is environment variables and a key file only. It is an ultra-trimmed-down niche app, and I wanted it as lightweight as possible.
>
> Whisper Flux is an independent hobby project and is not affiliated with or endorsed by Whisperflow. The code and binaries still use the internal name `flowlite`.

Hold **Fn** (🌐), talk, let go: your speech is transcribed with [Groq](https://groq.com) Whisper, cleaned up (punctuation, lists, line breaks) and pasted at the cursor in whatever app you're using. macOS only, no menu bar icon, no Dock icon, almost no memory.

## How it works

Two small binaries inside `FlowLite.app`:

| Binary | Language | Role |
|---|---|---|
| `flowlite` (listener) | C | Always running. Watches the Fn key through an event tap and starts the worker on a press. Deliberately avoids Foundation/AudioToolbox to stay tiny. |
| `flowlite-worker` | Swift | Started on demand. Records audio, calls Groq, pastes the result. Exits after 180 s of inactivity so its memory is returned to the system. |

The pipeline per dictation: record 16 kHz mono audio, then `whisper-large-v3-turbo` for the transcript, then an LLM cleanup pass, then paste with Cmd+V. The previous clipboard contents (all formats) are restored afterwards.

## Controls

| Action | Result |
|---|---|
| Hold Fn (0.3 s or longer), release | Record while held, then transcribe and paste |
| Double-tap Fn | Latch recording (hands-free); tap Fn again to stop and paste |
| Quick single tap | Ignored (cancelled after 0.4 s) |

Recordings shorter than 0.3 s are discarded. Spoken formatting works through the cleanup pass: "new line", "new paragraph", "comma", "question mark", and numbered or bulleted lists ("first ... second ...", "bullet ...").

## Memory use

Measured on macOS 27.3 (Apple Silicon) with `footprint <pid>`, which reports the memory the process actually owns. `ps` RSS and similar numbers are higher (listener about 4.7 MB, worker about 24 MB) because they also count shared system-library pages.

| State | What is running | Memory footprint |
|---|---|---|
| **Idle**: no use for more than 180 s | listener only | **about 2.6 MB** |
| **Warm**: within 180 s of the last dictation | listener + worker | **about 11 MB** (2.6 + 8.2 to 9.1) |

- The audio buffer starts at 1 MiB and grows at 32 KB per second of speech (16 kHz, 16-bit, mono). A 30 s dictation is about 1 MB.
- After a dictation the worker stays up for `FLOW_KEEP_WARM` seconds so the next press has no startup delay, then exits and the memory is released.
- Lower `FLOW_KEEP_WARM` (for example `30`) if you prefer memory over start-up latency.

## Requirements

- macOS with Xcode Command Line Tools (`xcode-select --install`), which provide `clang` and `swiftc`
- A code-signing identity (a free "Apple Development" or self-signed certificate is enough). macOS ties the Microphone, Input Monitoring and Accessibility permissions to the signature, so signing with the same identity every time keeps the permissions across rebuilds.
- A Groq API key: <https://console.groq.com/keys>

## Setup

1. **Add your API key.** Any one of these works, checked in this order:

   ```bash
   cp .env.example .env   # then edit .env and set GROQ_API_KEY=...
   ```

   or `export GROQ_API_KEY=...`, or put the key alone in `~/.config/flowlite/key`.

2. **Find your signing identity** and build:

   ```bash
   security find-identity -v -p codesigning
   SIGN_ID=<40-character-hash> ./build.sh
   ```

   `build.sh` has a default `SIGN_ID` that only exists on the original author's Mac, so you must pass your own. `SIGN_ID=-` skips signing, but then macOS forgets the permissions on every rebuild.

3. **Launch once** so macOS asks for permissions:

   ```bash
   open FlowLite.app
   ```

   Grant **Microphone**, **Input Monitoring** and **Accessibility** (System Settings, Privacy & Security). If it printed "Cannot create event tap", grant them, quit and launch again.

4. **Free up the Fn key.** In System Settings, Keyboard, set "Press 🌐 key to" to **Do Nothing**, or the emoji picker will open on every press.

5. **Start at login (optional).** Add `FlowLite.app` under System Settings, General, Login Items.

To stop it: `pkill -x flowlite`.

## Configuration

Environment variables, read by the worker:

| Variable | Default | Meaning |
|---|---|---|
| `GROQ_API_KEY` | none | API key (overrides `.env` and `~/.config/flowlite/key`) |
| `FLOW_MODEL` | `whisper-large-v3-turbo` | Transcription model |
| `FLOW_LANG` | auto-detect | Language hint, e.g. `en` |
| `FLOW_CLEANUP` | on | `0` skips the LLM cleanup and pastes the raw transcript |
| `FLOW_CLEANUP_MODEL` | `qwen/qwen3.8-27b` | Model used for the cleanup pass |
| `FLOW_KEEP_WARM` | `180` | Seconds the worker stays alive after the last use |

## Testing without the keyboard

```bash
FlowLite.app/Contents/MacOS/flowlite --transcribe test.wav      # transcribe a 16 kHz mono WAV
FlowLite.app/Contents/MacOS/flowlite --type "hello"             # paste text after 4 s
```

## Privacy

Audio is sent to Groq for transcription and the transcript is sent to Groq again for cleanup. Nothing is stored locally. The key is read from `.env`, which is git-ignored.

## Files

| File | Purpose |
|---|---|
| `listener.c` | Resident Fn listener and worker launcher |
| `flowlite.swift` | Worker: recorder, Groq client, cleanup, paste |
| `build.sh` | Builds, signs and packages `FlowLite.app` |
| `test.wav` | Sample audio for `--transcribe` |
