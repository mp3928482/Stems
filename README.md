# Stems

![Stems playing the first chorus of a 120 BPM song split into six stems, each in its own colour, with the intro, verses, choruses, instrumental break and outro marked above the waveforms and a line on every beat](docs/screenshot.png)

Stems splits a song into its instruments and plays them back together, so you
can solo the bass line, mute the vocals for karaoke, or hear what the drummer
is doing. Open an MP3 (or FLAC, WAV, OGG, M4A…), or paste a YouTube link, and
[Demucs](https://github.com/adefossez/demucs) separates it into vocals, drums,
bass and everything else. Choose **6 stems** to also get guitar and piano.

For 4 stems, Stems uses Meta's
[Stem Fission](https://github.com/facebookresearch/stem-fission) when it's
installed: a newer model with much cleaner stems than Demucs. It wants an
NVIDIA graphics card, and comes in two sizes: **v1-Small** (the default) needs
about 4 GB of the card's memory, **v1-Large** about 8 GB. Without it, 4 stems
come from Demucs.

For 6 stems, Stems uses [BS-RoFormer SW](https://mvsep.com/news/64) when it's
installed: a newer model, run through
[audio-separator](https://github.com/nomadkaraoke/python-audio-separator),
that pulls guitar and piano out far more cleanly than Demucs's 6-stem model,
which is the part that matters when you're learning a guitar part. It is
slower: on a CPU a split takes three to eight times as long as the song, but
with an NVIDIA graphics card it takes under a minute (see
[Splitting on a GPU](#splitting-on-a-gpu)). Install
it from Settings (`,`), under Dependencies, and pick the 6-stem model there.

With both installed, 6 stems come from the two in turn: Stem Fission v1-Small
splits the song, then BS-RoFormer SW finds the guitar and piano in its "other"
stem. The stems are cleaner than BS-RoFormer SW makes from the whole song.
Stem Fission alone doesn't separate guitar or piano, and v1-Large is only used
for 4 stems.

Each stems folder records the model that made it in `split.json`, and opening
a song whose stems came from Demucs offers to split it again with the better
model.

A link is downloaded with [yt-dlp](https://github.com/yt-dlp/yt-dlp), just the
audio and without re-encoding, into `~/Music/Stems/Downloads/`, then split like
any other song. Press `Ctrl+V` with a link on the clipboard, press `L` to type
one, or drag a link from the browser onto the window. Anything yt-dlp can
read works, not only YouTube. Only download what you have the right to.

Every stem plays from one audio stream, so they stay sample-locked, and mute,
solo and volume take effect immediately. The pitch moves up or down by as much
as a half step (100 cents) without changing the tempo, using
[Rubber Band](https://breakfastquay.com/rubberband/), to match a detuned
recording or an instrument you're playing along on. What you hear, pitch
included, can be exported as a WAV file.

Stems finds each song's tempo in its drum stem (or in the whole song when
there's no drum stem) and shows it in BPM. Turn on **Count-in** (`C`) and
pressing play counts you in: clicks at the song's tempo, then the song comes
in on the beat. From the top, the count leads straight into the song's first
note, whichever stem plays it. Playing from the middle of a song backs up to the nearest beat
first, and the count follows the tempo where you start, so it keeps up with a
drummer who speeds up. Choose 2, 4 or 8 clicks in Settings. If the tempo is
wrong (half or double is the usual mistake) or there are no drums, tap along
with **Tap** (`B`): taps made while the song plays also set where the beats
fall. `Shift+B`, or double-clicking the tempo, goes back to the one found in
the drums.

Above the waveforms, Stems marks the song's sections: intro, verses,
choruses, bridge, instrumental breaks and outro. Click one to play from
there, or press `Ctrl+←` and `Ctrl+→` to go to the previous or next section;
with Count-in on, it counts you in. The sections come from the stems
themselves: where the chords, the vocal melody and each stem's loudness
change, and which passages come back. Whether the vocals are singing tells
the verses and choruses from the intro, solos and outro. It takes about a
second, in the background, after a song opens. The names are a best guess:
a verse and chorus over the same chords can read as one section.

Each stem has its own colour (guitar orange, bass blue, vocals pink and so
on), and its waveform shows two layers: the peaks, faint, and the loudness,
solid, so a strum or a picked note stands out. Behind the waveforms run the
song's sections in their colours and a line on every beat, stronger on every
bar, from the tempo Stems found (or the one you tapped). The play bar shows
the sections too.

Zoom in to work out a riff: `Ctrl+=` and `Ctrl+-`, or `Ctrl` and the mouse
wheel over a waveform, zoom around the playhead or the pointer;
`Shift`+wheel scrolls. Double-click a section, or press `Z`, to fill the
window with it; `Z` again or `Ctrl+0` shows the whole song. Zoomed in, the
view follows the playhead, and the play bar frames the part on screen.

Splitting runs in the background. While one song splits, open another (or
pick one from Recent) and play it: the split carries on behind it, at a lower
priority so playback doesn't stutter, and a small progress pill in the header
shows how far along it is; click it to watch. When it's done, Stems says so and offers to open
it; the new stems are on the Recent list too. Songs and links you ask to
split meanwhile wait their turn and split one after another. `Esc` (or the ✕
on the pill) stops the split and everything waiting behind it.

You can watch the song come apart. A line moves across its waveform as the
split goes on, and the stems fill in below it, drawn from their real sound as
soon as there is any. Stem Fission's stems appear while it works. The other
models only hand theirs over at the end, so until then their lanes show a plain
line. Settings has a **Motion** switch for less movement.

Each song remembers its mix. The pitch, a tapped tempo, and every stem's
mute, solo and volume are saved to `mix.json` in the song's stems folder as
you change them, and come back the next time you open the song.

Records often have several guitars, and the split puts them all in one guitar
stem. **Divide** on that stem (or `G`) gives each its own track by where it
sits in the mix: guitar left, guitar right and, when there's something there,
guitar center. That suits most rock records, which put a different take on
each side and often a lead or a third layer in the middle. It takes a few
seconds and needs nothing installed. Played together, the parts are exactly
the guitar stem again, which stays in the folder; **Join** goes back to it.
Guitars that share a place in the mix can't be told apart: they stay together,
and when the whole song is like that, Stems says so. One panned only part of
the way to a side ends up partly in the center track.

Stems are saved in `~/Music/Stems/<artist>/<song>/`, one WAV per instrument, so
each song is split only once. The artist comes from the file's tags, or from a
name like `Artist - Title`, and a track number is left off. A song that says
neither goes straight in `~/Music/Stems/`. Songs split before Stems filed them
by artist keep working where they are; move them into an artist's folder
yourself if you like. Opening a song asks for 4 or 6 stems; if it's split
that way already, open those stems or split it again. **Split again** in the
header does the same for the open song. Splitting again replaces the stems and
keeps the saved mix and exports. Opening any stem in a stems folder goes
straight to the mixer. Your original file is never changed.

Switching between 4 and 6 stems with a song open loads its other split, or
asks to make one.

Settings (`,`) sets where stems go, picks the 4-stem and 6-stem models, and
lists the programs Stems uses (Demucs, Stem Fission, RoFormer, ffmpeg, uv,
yt-dlp), with their versions and how to install any that are missing. The
command line uses the same folder and models.

## Install

```sh
bin/install
```

This builds the package and installs it with `makepkg -fsi`. Stems then shows
up in the Omarchy app launcher (`Super + Space`).

To upgrade a checkout you already installed:

```sh
bin/update
```

This fast-forwards the checkout, then runs `bin/install` again so the launcher
gets the new package. It stops when tracked files have local changes.
Arguments are passed through to `makepkg`, so `bin/update --noconfirm` works.
Pacman still asks for your password when it replaces the package.

### Updates

When its window opens, Stems checks for a newer release: a tag like `v0.7.0` in
this repository. If there is one it says what's new, with **Update**, **Later**
and **Skip this version**. Settings has a **Check now** button and can turn the
check at the start off. Offline, it says nothing.

**Update** opens a terminal that builds and installs the release with `makepkg`,
which is where pacman asks for your password. It works in a clone of its own in
`~/.local/share/stems/update`, never in your checkout, and keeps its log there
in `update.log`. If the build fails, the version you have stays as it was. When
it's done, Stems offers to restart with the same song open.

```sh
stems update --check   # is there a newer release?
stems update           # install it
```

To split on another computer, both need versions of Stems that work together.
When the other one's is too old, Stems offers to open a terminal that updates it
over ssh.

Splitting needs Demucs, or one of the better models below for the stems it
makes. If nothing can do the split, Stems says so and offers to install Demucs
(press **I**), which runs:

```sh
uv tool install demucs --python 3.12 --with 'torch==2.8.*' --with 'torchaudio==2.8.*' \
  --with numpy --with soundfile \
  --index https://download.pytorch.org/whl/cpu --index-strategy unsafe-best-match
```

That is a CPU-only PyTorch, about 1 GB, installed in your home folder. The
first split also downloads the model, about 80 MB. On a laptop-class CPU,
splitting takes roughly as long as the song.

Stem Fission is optional. **Install** next to it in Settings runs:

```sh
uv tool install --force --python 3.12 \
  git+https://github.com/facebookresearch/stem-fission@68b464ecb92f6d6b60747e52a46279b77e401db5
```

It takes about 5.5 GB of disk with its CUDA PyTorch, so nothing more is needed
to run it on an NVIDIA card. The first split with each model downloads it, 1.8 GB
for v1-Small and 4.1 GB for v1-Large, into `~/.cache/torch/hub/checkpoints/`.
On an RTX 5070 a four-minute song takes about 20 seconds with v1-Small and
three minutes with v1-Large, which can run out of memory on a 12 GB card when
other programs are using it.
Stem Fission's stems can peak above full scale; when one would clip, all four
are turned down by the same amount, so the balance stays the same.

BS-RoFormer SW is optional. **Install** next to RoFormer in Settings runs:

```sh
uv tool install --force 'audio-separator[cpu]==0.49.*' --python 3.12 --with audioread \
  --index https://download.pytorch.org/whl/cpu --index-strategy unsafe-best-match
```

Its first split downloads the model, about 700 MB, into
`~/.local/share/stems/models/`.

### Splitting on a GPU

With an NVIDIA graphics card, install audio-separator with CUDA PyTorch in
place of the CPU build, and BS-RoFormer SW runs on the card:

```sh
uv tool install --force 'audio-separator[gpu]==0.49.*' --python 3.12 --with audioread \
  --index https://download.pytorch.org/whl/cu128 --index-strategy unsafe-best-match
```

On an RTX 5070 a four-minute song splits into 6 stems in about 40 seconds, or
a minute with Stem Fission first, where a desktop CPU takes 20 minutes or more. Stems uses whichever build is
installed, so nothing else changes. The download is a few GB. **Install** in
Settings puts the CPU build back, so run the command above again after using
it.

### Splitting on another computer

A computer without a good graphics card can have its songs split by one that
has: a mini PC in the music room, say, and the desktop in the study. Both need
Stems. The models only have to be on the one that splits, and nobody has to be
using Stems there.

1. Make sure you can log in to the other computer with ssh and a key, from the
   one you play on: `ssh legion` should work without a password. If not,
   `ssh-copy-id legion` sets that up.
2. In Settings (`,`), under **Split on**, enter its ssh name and press
   **Test**. It goes through everything a split needs, and says what's in the
   way and how to fix it.
3. Pick it instead of **This computer**.

The song is sent over, split with the models you picked, and the stems come
back into your own stems folder. Nothing is kept there, and nothing runs there
in between. It stays awake during a split, and does one split at a time on its
graphics card, whichever computer asked. The stems travel as FLAC, a third of
the size with exactly the same sound, and are WAV files here as usual.

When it can't be reached, Stems asks whether to try again, split here instead,
or wake it up. Waking needs Wake-on-LAN turned on in its BIOS, a network cable,
and its network address in Settings, which Test fills in. A computer that wakes
up in Windows can't split songs.

It uses your own ssh settings, never asks for or keeps a password, and opens no
new port. The other computer never gets to see the song's name.

Links need yt-dlp, which the package installs. YouTube changes often enough
that an old yt-dlp stops working; if downloads start failing, update it with
your system (`omarchy-update`).

## Keys

| Key | Action |
| --- | --- |
| `Space` | Play or pause (open a song when none is loaded) |
| `O` | Open a song or a stems folder (or drop one on the window) |
| `L` | Split a song from a YouTube link |
| `R` | Open a recent song |
| `1`–`9` | Open a recent song (on the start screen) |
| `Ctrl+V` | Split the YouTube link on the clipboard |
| `1`–`8` | Mute a stem |
| `Ctrl+1`–`8` | Solo a stem |
| `↑` `↓` / `K` `J` | Select a stem |
| `M` / `S` | Mute or solo the selected stem |
| `+` / `-` | Selected stem louder or quieter |
| `[` / `]` | Pitch down or up 10 cents |
| `{` / `}` | Pitch down or up 1 cent |
| `\` | Reset the pitch (or double-click it) |
| `0` | Reset the mix and the pitch |
| `←` `→` | Back or forward 5 seconds |
| `Shift+←` `→` | Back or forward 30 seconds |
| `Home` | Back to the start |
| `Ctrl+=` / `Ctrl+-` | Zoom the waveforms in or out (or `Ctrl`+wheel) |
| `Shift`+wheel | Scroll the waveforms when zoomed in |
| `Z` | Zoom in on the section playing, or back out |
| `Ctrl+0` | Show the whole song |
| `E` | Export what's audible as a WAV |
| `T` | Switch between 4 and 6 stems |
| `,` | Settings |
| `G` | Divide the guitar stem into its guitars, or join them |
| `F` | Show the stems folder |
| `I` | Install Demucs, when nothing else can split |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo or redo a mix change |
| `Esc` | Cancel the download or the split |
| `?` | Show every shortcut |
| `Q` | Quit |

Click or drag on a waveform to seek.

## Command line

Every command works without a display, takes `--json`, and exits 0 or 1:

```sh
stems check                                   # What splits songs here, and what's missing
stems split song.mp3 [--six]                  # Split into ~/Music/Stems/Artist/Song/
stems split song.mp3 --model v1-large         # 4 stems with Stem Fission v1-Large (or v1-small, demucs)
stems split song.mp3 --six --model roformer   # 6 stems with BS-RoFormer SW alone (or demucs)
stems split song.mp3 --on legion              # Split on another computer (local: on this one)
stems check --on legion                       # Test everything that needs
stems split 'https://youtu.be/…'              # Download the audio, then split it
stems guitars ~/Music/Stems/song [--join]     # Divide the guitar stem into its guitars
stems mix ~/Music/Stems/song --mute vocals -o karaoke.wav
stems mix ~/Music/Stems/song --solo drums,bass -o rhythm.wav
stems mix ~/Music/Stems/song --saved -o as-i-left-it.wav    # The mix saved in the app
stems mix ~/Music/Stems/song --cents -100 -o down-a-half-step.wav
stems skill install                           # Teach coding agents to use stems
stems open song.mp3                           # The app, with that song (or a link)
```

Stems keeps to one window. With Stems already open, `stems open song.mp3` (or
opening a song from a file manager) hands the song to that window. A split or
download running there carries on, and the song waits its turn.

## Development

```sh
bin/build    # build/stems
bin/test     # Qt Test, offscreen
```

C++ and Qt Quick, built with qmake6. The window follows the Omarchy theme's
accent color and window rounding, and the language picked under Setup >
Language (English, Danish, German, Spanish, French, and Portuguese so far).

To work on how a split looks, `STEMS_FAKE_SPLIT=1 build/stems` only pretends to
split, in half a minute, with no model. `STEMS_FAKE_SPLIT=legion` also pretends
that a computer of that name does it. Its stems are the song through a few
filters, and they're thrown away with its settings when you close it.

## License

MIT. The theme follower, the language follower and the portal file picker are
adapted from [Omacut](https://github.com/omacom-io/omacut) by David Heinemeier
Hansson, also MIT.
