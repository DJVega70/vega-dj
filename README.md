# Vega Productions DJ

DJ software built around the **Pioneer DDJ-1000**. It uses the VEGA FL49 skin (matte black knobs, pointer line, dotted scale ring) with a djay Pro 6 style colour palette: near-black canvas, blue / orange / green / purple decks and frequency-coloured waveforms.

Stage 1: the core DJ engine with full DDJ-1000 control.

![Vega Productions DJ](docs/screenshot.png)

## What's in it

**Decks (2 or 4)**
- Scrolling 3-band colour waveforms, beat-aligned by tempo. Each one has a beat grid, bar and phrase lines, hot cue flags, loop shading, a slip "ghost" playhead and a phrase counter.
- Full-track overview with click-to-seek and a red end-of-track warning.
- Automatic BPM, beat grid and key detection (shown as Camelot and colour-coded), cached per file.
- KEY LOCK (Rubber Band time-stretch), KEY SHIFT ±12 and KEY SYNC (matches the master deck's key).
- SYNC with tempo and beat-phase lock. The sync master is chosen automatically, or set it with SHIFT+SYNC (right-click SYNC on screen).
- Tempo ranges ±6 / ±10 / ±16 % / WIDE, plus a slider.
- CDJ-style CUE: set or preview while paused, back-cue while playing.
- 16 hot cues per track (A–P, quantized). They're saved with the track.
- Memory cues: MEMORY stores a cue, SHIFT+SEARCH calls it, SHIFT+MEMORY deletes it.
- Loops: IN·1/2X, OUT·2X, 4 BEAT/EXIT, RELOOP, and loop in/out adjustment with the jog.
- Beat jump, SLIP, SLIP REVERSE (cancels after 8 beats), reverse latch, and VINYL mode for scratching, bending and search.
- Beat grid editing: cue to the first downbeat and press SET 1.1 (on screen) or SHIFT+QUANTIZE (on the DDJ-1000), and the grid moves so that spot becomes bar 1, beat 1. On the jog, SHIFT+top changes the interval and SHIFT+outer ring slides the grid. Grid edits are saved with the track.

**Stems**
- VOCAL / INST / DRUMS buttons on every mixer channel: click to mute or unmute, Shift+click to solo. They work with key lock, sync and every effect.
- Stems come from Demucs v4 (the same engine as VEGA FL49), run in a separate low-priority helper so it can't interrupt the audio. Each track is prepared once in the background (a few minutes on a laptop CPU) and cached; the deck shows STEMS 34% while it works and STEMS when ready.
- Tracks are prepared automatically when loaded (turn off in Settings), or right-click tracks > Prepare stems to do a whole crate before a gig.
- The model (84 MB) downloads once, the first time; it's shared with VEGA FL49.

- **XF FUSION** (top bar): the crossfader mixes stems instead of volume. Moving across, the outgoing vocal leaves first, the drums and bass swap around the centre and the instrumental blends over the whole throw, so two vocals never clash. Decks without stems ready crossfade normally.
- **FX: WHOLE / VOCAL / INST / DRUMS** (top bar): when BEAT FX is on a channel, it can hit just one stem of that deck, e.g. an echo on the vocal only. Beat-synced effects stay on the beat through key lock.

**Phrases**
- Every track is split into 8-bar phrases on its beat grid and labelled INTRO / UP / DOWN / CHORUS / OUTRO. They show as a coloured bar under the overview and a band along each waveform, and the counter says how many bars until the next one ("6 BARS TO DOWN").
- PHRASE SYNC (top bar): when you start a synced deck, it jumps to the same place in its 8-bar phrase as the master, so phrases change together.
- Phrases follow the grid: after SET 1.1 or a grid nudge they're recalculated.

**Mixer (4 channels, in DDJ-1000 order CH3 CH1 CH2 CH4)**
- TRIM, 3-band isolator EQ with full kill, PFL CUE, channel fader, crossfader assign (A/THRU/B) and meters.
- SOUND COLOR FX: D-ECHO, PITCH, NOISE and FILTER on every channel.
- Crossfader curves: sharp, smooth or slow.
- Headphones CUE/MASTER mix, MASTER CUE, SAMPLER CUE, and a master limiter.

**BEAT FX** (all 14 from the DDJ-1000): LOW CUT ECHO, ECHO, MT DELAY, SPIRAL, REVERB, TRANS, ENIGMA JET, FLANGER, PHASER, PITCH, SLIP ROLL, ROLL, MOBIUS SAW and MOBIUS TRI.
- Beat values run from 1/16 to 16 and are tempo-synced.
- They can go on CH1–4 or the SAMPLER. When the DDJ-1000 is plugged in, its own hardware Beat FX handle MASTER (this is how the unit works with MIDI software).

**Performance pads (all 8 modes, both pages)**
- HOT CUE (A–H / I–P)
- BEAT LOOP (SHIFT = momentary roll)
- BEAT JUMP (±1 to ±128 beats)
- SAMPLER (16 slots)
- KEYBOARD
- KEY SHIFT
- PAD FX 1 / PAD FX 2 (momentary rolls, echoes, trans, reverb, flanger and more)

**Looper, Fluid Beatgrid, Pre-Trigger**
- **LOOPER** (click "LOOPER >" on the sampler strip): four layers. Pick 1/2/4/8 bars and a source (master or one channel), press a layer: it waits for the next bar, records, then loops in time with the playing deck. Press again to mute, right-click to clear, mouse wheel for volume. The loops follow the master's tempo (like a record, so a big tempo change also changes their pitch).
- **Fluid Beatgrid**: tracks with a live drummer get a grid that follows the drift instead of a straight line. The deck shows the BPM with a "~" and the current tempo, and SYNC follows it beat by beat. Nudging the grid tempo (SHIFT + jog) turns it back into a constant grid. On by default (Settings > BEAT GRIDS); it applies to tracks analysed from then on.
- **Pre-Trigger** (Settings > HOT CUES WHILE PLAYING): hot cues pressed during playback can wait for the next beat or bar, then jump with the beat kept. The pad blinks while it waits.

**Ableton Link and VST effects**
- **LINK** (top bar): tempo and bar sync with Ableton Live, FL Studio, Traktor, rekordbox, phone apps and anything else with Link on the same network. The key shows how many apps are connected. By default your master deck leads the session while it plays; when nothing is playing, SYNC decks follow the session. Settings > ABLETON LINK can make the session always lead.
- **VST FX** (top bar): two VST3 effect units. Pick a plug-in, put it on CH1-CH4 (after the fader) or on the master, switch it ON and press EDIT for its window. Plug-ins get the master tempo and beat, so synced delays stay in time. The first open scans the standard VST3 folder; "Add folder..." scans other places. Each plug-in is checked in a separate process, so one that crashes or hangs is skipped (and listed as skipped) instead of closing the app; Scan > "retry the skipped" tries them again. The units and their settings come back next time.

**File type and quality**
- The track list has a **TYPE** column: MP3 320, MP3 ~245 (VBR average), M4A 256, FLAC, WAV, AIFF. Lossless shows green, under 256 kbps yellow, under 192 kbps red. MP3 bitrates are read from the file itself, so cover art doesn't skew them. Click the header to sort by quality; type "flac", "320" or "lossless" in the search box to filter.

**rekordbox import and track prep**
- **TOOLS > + Import rekordbox library**: in rekordbox choose File > Export Collection in xml format, then pick that file here. It brings in beat grids (including variable-tempo grids, which become fluid grids), hot cues A-H, memory cues, key, star rating, colour and every playlist (folders become "Folder / Playlist"). Imported tracks skip analysis.
- **TOOLS > Duplicates** lists the same track found more than once; **TOOLS > Missing files** lists tracks your playlists use that have moved or been deleted. Right-click > "Find moved files in a folder..." relinks them, keeping cues and grids.
- **Deleting cues**: right-click (or Shift+click) a hot cue pad on screen, SHIFT + pad on the DDJ-1000, or Shift + 1-4 / 7-0 on the keyboard. Memory cues: SHIFT + MEMORY on the DDJ-1000 deletes the one you're on.
- **Deck prep menu** (click the left part of a deck's title bar, or right-click it): auto hot cues on phrase starts, clear hot cues, clear memory cues, halve / double BPM, BPM +/- 0.01, move the grid 10 ms, SET 1.1, fluid grid on / off.

**USB export for CDJs**
- **TOOLS > + Export to USB for CDJs** (or right-click a playlist > Export to USB for CDJs...): tick playlists, choose the USB drive, Export. Tracks are copied to /Contents, and each gets the analysis players read: beat grid (fluid grids beat by beat), hot cues A-H, memory cues, and the blue, colour and overview waveforms. Playlists appear in a VEGA DJ folder. The export is read back afterwards the way a player reads it, and any problem is listed.
- Exporting again adds playlists (and replaces ones with the same name). A stick that rekordbox exported to is added to; nothing on it is removed.
- The database is written in the rekordbox format used by CDJ-2000NXS2, CDJ-3000, XDJ and similar players. It hasn't been tried on a player yet, so test a stick at home before a gig.

**Sound quality**
- Key lock and key shift use Rubber Band's high-quality engine by default (Settings > "High-quality key lock"); switch it off on a slow laptop if you hear crackles. Applies to the next track you load.
- KEY SYNC moves a track at most 3 semitones, to the nearest key that mixes harmonically (same key, next door on the Camelot wheel, or relative major / minor). If none is that close, it leaves the key alone.

**Library**
- Playlists and crates: drag tracks (several at once) onto them, or right-click > Add to playlist. Delete removes tracks from a playlist.
- Album art (embedded in MP3 / FLAC, or cover.jpg / folder.jpg) in the browser and the deck headers.
- Track colours, 0-5 star ratings (click the stars), and an energy meter (1-10) worked out during analysis.
- **Suggested next**: tracks that mix well with what's playing, based on BPM (incl. half / double time), harmonic key (same, +/-1, relative, diagonal), energy, rating and whether you've already played them. The MATCH column says why.
- Keyboard shortcuts for both decks, the browser and the app (full list in Settings).
- Music folders, search (title, artist, BPM, key), sortable columns and History.
- Analyse all, ID3 tags, drag and drop onto decks and sampler slots.
- DETACH pops the browser out into its own window, for a second monitor; close that window to dock it back. Browse with the rotary selector and press LOAD. The software refuses to load onto a playing deck from the controller, for gig safety.

**Automix and MIDI Learn**
- **AUTOMIX** (top bar) plays the browser list from the selected track on decks 1 and 2. Each mix starts at the outro (or 16 bars before the end) and runs over the next track's intro, 8-32 bars long, with a fader crossover and a bass swap halfway. The top bar shows what's next and when.
- **MIDI LEARN** (in Settings) maps any other MIDI controller, or reassigns DDJ-1000 controls: click an action, move a control. Right-click clears a mapping.

**Recording**
- The master output is recorded to a 24-bit WAV in `Documents\Vega Productions DJ Recordings`.
- **Track markers:** while you record, the app follows the deck you can hear the most. When a new song has been the loudest for 4 seconds it gets a marker named "Artist - Title". When you stop:
  - the markers are written into the WAV itself (FL Studio / Edison, Audition, Reaper show them, with names),
  - `<recording>.cue` - a CD cue sheet: burn it (ImgBurn, CDBurnerXP...) for one continuous CD with track numbers and CD-Text song names,
  - `<recording> Tracklist.txt` - timestamps for SoundCloud / Mixcloud / YouTube.
- **TOOLS > + Make CD cue sheet from a WAV:** after editing in FL Studio (time markers in the Playlist at each song, exported as WAV), this reads the markers from the exported WAV and writes a fresh .cue + tracklist for it.

**Controller feedback**
- Every button LED, pad colours, pad-mode LEDs and channel level meters.
- Jog display: position ring, BPM, remaining time, cue marker, sync and master state.

**Headphones on a second sound device** (Settings > Output routing, second box)
- For 2-output interfaces like the Arturia MiniFuse 2: master on the interface (speakers), cue on another device - e.g. the laptop's own headphone jack. Choose "Headphones on: <device>".
- The two devices run on separate clocks; Vega resamples the cue with a drift-tracking ratio, so it stays click-free (about 10-20 ms extra delay on the headphones only, the master is untouched).
- Works with Windows Audio devices (an ASIO master driver can be combined with a Windows Audio headphone device). Remembered between sessions; if that device isn't plugged in, the cue goes back to the master device.

**DDJ-1000 without Pioneer's driver (direct USB, experimental - step 1: test)**
For computers where Pioneer's driver can't install (Windows on ARM / Snapdragon, e.g. Galaxy Book4 Edge). Based on the Linux driver work for the DDJ-1000 (6 channels out, 12 in, 44.1 kHz).
1. Download `VegaDdjUsbProbe-ARM64.exe` (Snapdragon) or `VegaDdjUsbProbe.exe` (Intel/AMD) from the release.
2. Install WinUSB on the DDJ's *sound card only*: get Zadig from https://zadig.akeo.ie, plug in + switch on the DDJ, run Zadig. Leave "List All Devices" OFF - Zadig then only shows devices without a driver, which is the DDJ's sound card (its controls already work). Pick **DDJ-1000** in the list, check the USB ID reads **2B73 0020**, choose **WinUSB** on the right, click **Install Driver**.
3. Close Vega. Turn the DDJ's MASTER LEVEL down. Run the probe: it shows the DDJ's USB layout, sends the wake-up message (the jog screens should stop saying NO AUDIO DRIVER) and plays a quiet beep for 6 seconds.
4. Send the log (`ddj-usb-probe-log.txt`, next to the probe) and say whether the jog screens changed and how the beep sounded.
Undo: Device Manager > DDJ-1000 > Uninstall device (tick "delete the driver") and re-plug.

**Vega DJ Controller (stand-alone edition for laptops)**
- `VegaDJ-Controller-Setup.exe` installs "Vega DJ Controller" next to (not over) Vega Productions DJ: the same engine, always the CONTROLLER skin, opens maximised, its own settings.
- Laptop defaults: lighter key lock (High-quality key lock off), stems only when you ask (no automatic separation while you play), the skin capped at 60 fps on 90/120 Hz screens.
- Both editions now run steadier on Intel 12th-gen+ laptops (P-cores + E-cores): the app opts out of Windows power throttling, the audio thread is registered as "Pro Audio" (MMCSS), track analysis runs at low priority, and stem separation runs below normal priority on at most 4 threads, so it can't starve the audio.

**Snapdragon / ARM Windows laptops** (Galaxy Book4 Edge, Surface Pro 11, ...)
- Install `VegaProductions-DJ-Setup-ARM64.exe`: the app runs natively there (full speed).
- Pioneer has no DDJ-1000 audio driver for ARM Windows: the DDJ's controls work (MIDI), but its sound card doesn't - the music plays through the laptop's own output. For headphone cueing on a 2-output device choose **Split mono** in Settings > Output routing.
- If the chosen audio device can't be opened (DDJ unplugged, driver busy because rekordbox / FL Studio has it, or no driver), the app now falls back to the computer's speakers by itself and says so.

**Output level**
- **AUTO GAIN** (Settings, on by default): each track is measured when it loads (integrated loudness, like a broadcast meter) and played at the same reference loudness (-12 LUFS): loud masters come down (up to 12 dB), quiet ones come up (6 dB at most, never past -1 dBFS peak). This leaves headroom, so two decks together don't overload the master.
- The master and the headphones run through a 2 ms look-ahead limiter with its ceiling at -1 dBFS: below it the sound is untouched, above it the level is turned down smoothly instead of being clipped.

**CONTROLLER skin (top bar: CONTROLLER)**
- The DDJ-1000 drawn on screen with its own layout (same place for every button, knob and fader as on the unit), every control usable with the mouse: click buttons and pads, drag knobs up/down (hold Shift for fine moves, double-click to reset), drag faders, scroll the mouse wheel over any knob or fader.
- **Jog wheels:** drag around the platter to scratch (VINYL) or move the cue point when paused; drag the outer ring to nudge; SHIFT + jog searches. JOG ADJUST sets the speed.
- **SHIFT:** click it (or hold the keyboard Shift, or right-click a control) for each button's second function: PAD MODE row 2 (KEYBOARD / PAD FX2 / BEAT LOOP / KEY SHIFT), MASTER, TEMPO RANGE, MASTER TEMPO, SET 1.1, VINYL, REVERSE latch, ACTIVE LOOP, IN / OUT ADJUST, CUE/LOOP MEMORY delete, CUE/LOOP CALL (SHIFT + SEARCH), SAMPLER BANK, RELEASE FX.
- **Mixer:** TRIM, 3-band EQ, COLOR, CUE, SHIFT + CUE = PART ISO (HI / MID / LOW become vocal / inst / drums), channel faders, crossfader assign, input select (USB A / LINE / USB B), SOUND COLOR FX (D.ECHO, PITCH, NOISE, FILTER; SHIFT + D.ECHO = SPACE, SHIFT + NOISE = CRUSH), BEAT FX (type, beat, channel, level, ON), sampler, headphones MIX + LEVEL, MASTER and BOOTH level (booth = outputs 5/6 on interfaces that have them).
- **MIC 1 / MIC 2:** switch to ON or TALKOVER to open the audio interface's inputs 1 + 2 (TALKOVER dips the music while you speak).
- **Jog screens:** each platter shows everything - artwork, BPM, key and key shift, tempo % and range, MASTER TEMPO, a scrolling coloured waveform with the beat grid, hot cue flags, loop and cue point, time left (flashes red in the last 30 s), title / artist, SYNC / MASTER, and a progress ring. The waveform strip at the top of the screen is hidden in this skin.
- BROWSE knob: turn (drag / wheel) to move through the library, click to load to that side. DECK SELECT switches a side between decks 1/3 or 2/4. Drop a file on either side to load it.

**Library clean-up (TOOLS in the browser)**
- **+ Import music (high quality only)** — pick a folder; only MP3 320, AAC 256+, FLAC, WAV, AIFF and ALAC (hi-res included) are copied in, and anything you already have is skipped. You see the full list (IMPORT / BETTER / HAVE IT / NOT HI-Q) before anything is copied. Optionally swaps a better version in for a worse copy you already have, keeping its cues and playlists.
- **+ Remove duplicate files** — finds identical files (and optionally the same song in a worse format), keeps the copy with cues/playlists/best quality, and shows what goes before you confirm. Removed files go to the Recycle Bin, or to a `_Duplicates removed` folder on drives without one.
- **+ Fix artist, album + cover** (or right-click tracks > Fix artist, album + cover) — looks each track up on **MusicBrainz** from its tags or file name ("Artist - Title", track numbers, "(Original Mix)" and "[Free Download]" are ignored; remixes are kept apart), using the track length to pick the right version. Picks the artist's own album over compilations, and gets the front cover from the Cover Art Archive. You review every match first (MATCH = sure, CHECK = have a look) and tick what to apply. Names, album and year are changed in Vega's library (ALBUM column) - your music files are not touched. Covers are added only to tracks without artwork unless you tick "replace". MusicBrainz allows about one search a second, so a big library takes a while; you can stop and still apply what was found. The TOOLS run only looks up tracks it hasn't checked before.
- The **TYPE** column shows format and bitrate (MP3 320, FLAC, WAV, ALAC...).

## Setting up the DDJ-1000

1. Install Pioneer's **DDJ-1000 driver** (from pioneerdj.com).
2. Plug in the DDJ-1000 and start Vega Productions DJ. It picks the **DDJ-1000 ASIO** driver by itself. Master plays on outputs 1/2 and headphones on 3/4.
3. If the audio looks wrong, open **SETTINGS** and choose the DDJ-1000 device there.
4. The top bar shows a green dot when the controller is connected.

SETTINGS also has:
- **Jog resolution**: if scratching feels too fast or too slow, try 720 or 2048 instead of the default 1024.
- **Crossfader curve**
- **Output routing**: split-mono headphones for a 2-output interface.

## Building

The GitHub Actions workflow builds the Windows app and the installer on every push to `main` and publishes them as a release. It runs a headless engine self-test first, covering BPM/grid/key detection, key lock, tempo, loops, cues, sync and every effect.

To build locally with Visual Studio 2022:

```
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target VegaDJ
```

Add `-DJUCE_DIR=C:/path/to/JUCE` to use your own JUCE 8 checkout. For ASIO, add `-DVEGA_ASIO=ON -DASIO_SDK_DIR=C:/path/to/asiosdk`.

## Not in this stage (planned)

- **USB export** isn't yet checked on real CDJs, and doesn't write the CDJ-3000's 3-band waveform file (.2EX) or rekordbox 7's newer database (OneLibrary).
- **Streaming services:** Apple Music and Spotify license their catalogues only to partner DJ apps. TIDAL, SoundCloud and Beatport need partner API keys.

## Notes

- The UI font is Inter (by Rasmus Andersson, SIL Open Font License), embedded in the app so it looks the same on every PC.

- The pad colour numbers sent to the DDJ-1000 follow Pioneer's colour order but haven't been checked on a unit. You can adjust them in `Source/Ddj1000.cpp` (`pioneerColour`).
- Licence: GPL v3 (it uses JUCE and the Rubber Band Library). See THIRD_PARTY.md.
