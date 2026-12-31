---
name: stems
description: Split a song (an audio file or a YouTube link) into instrument stems (vocals, drums, bass, other; or 6 stems with guitar and piano) with the `stems` command, and render mixes with stems muted or soloed — e.g. a karaoke (no vocals) or drums-only track. Use when asked to separate, isolate, remove or extract vocals or instruments from an audio file.
---

# stems

`stems` splits audio with Demucs, or with a better model when it's installed
(Stem Fission for 4 stems, BS-RoFormer SW through audio-separator for 6, the
two in turn for 6 when both are there), and writes one folder per song under
`~/Music/Stems/<artist>/<song>/` (no artist folder when the tags and the
name don't say who it's by) holding `vocals.wav`, `drums.wav`, `bass.wav`,
`other.wav` (plus `guitar.wav` and `piano.wav` with `--six`). The original
file is never changed. Every command takes `--json`, prints one JSON object
on stdout, exits 0 or 1, and writes progress and errors to stderr.

```sh
stems check --json                      # can it split? with what? where do stems go?
stems split song.mp3 --json             # -> {"ok":true,"folder":...,"stems":[{"name","path"}]}
stems split song.mp3 --model v1-large --json  # 4 stems with Stem Fission v1-Large (best, slower);
                                        # v1-small is the default when installed, or demucs
stems split song.mp3 --six --json       # 6 stems, into "<song> (6 stems)"
stems split song.mp3 --six --model demucs --json  # 6 stems with Demucs (rougher guitar), or
                                        # roformer for BS-RoFormer SW without Stem Fission
stems split 'https://www.youtube.com/watch?v=…' --json  # downloads the audio with yt-dlp
                                        # into ~/Music/Stems/Downloads, then splits it;
                                        # the result also has "download": <audio file>
stems split song.mp3 --on legion --json # split on another computer over ssh; stems come back here
                                        # (--on local overrides the app's setting)
stems update --check --json            # is there a newer release? (stems update installs it, and
                                        # asks for the sudo password: leave that to the person)
stems check --on legion --json          # what splitting there needs, step by step
stems guitars "<folder>" --json         # divide guitar.wav into guitar-left, -center, -right
                                        # by stereo position; --join undoes it
stems mix "<folder>" --mute vocals -o karaoke.wav --json
stems mix "<folder>" --solo drums,bass -o rhythm.wav --json
stems mix "<folder>" --cents -100 -o lower.wav --json  # pitch, -100..100 cents, tempo unchanged
stems mix "<folder>" --saved -o mine.wav --json        # start from the mix saved in the app (mix.json)
stems open song.mp3                     # the GUI, to listen and solo/mute by hand
```

- Demucs runs on the CPU and takes up to the song's own length, BS-RoFormer SW
  about three times that (and downloads a 700 MB model the first time); tell
  the user it will take a few minutes. A song already split returns at once,
  whatever `--model` says. `split` results say which `"model"` made the stems,
  and `check` says which ones 4-stem and 6-stem splits use now
  (`"fourStemModel"`, `"sixStemModel"`).
- Stem Fission wants an NVIDIA card: v1-Small takes about 20 seconds a song and
  4 GB of its memory, v1-Large about three minutes and 8 GB. The first split
  downloads 1.8 or 4.1 GB. If v1-Large runs out of memory, try v1-small.
- 6 stems with both installed take about a minute on an NVIDIA card; v1-Small
  is always the one used, so `--six` doesn't take `--model v1-…`.
- `check` fails when no model is installed, or ffmpeg is missing. The
  error shows the `uv` command that installs Demucs; ask before running it
  (about 1 GB download).
  `check` shows the commands for Stem Fission and audio-separator the same way.
- Splits run on another computer when the app is set to, which `check` shows as
  `"splitOn"` and `split` results as `"on"`. When it can't be reached, the
  error says so: ask before splitting with `--on local` instead, which can be
  very slow. Setup problems come with the command that fixes them; let the
  user run it.
- Links are downloaded with yt-dlp (`stems check` shows whether it's there).
  Playlists are not expanded: only the linked video is downloaded.
- `guitars` fails when all the guitars share one place in the mix. In `mix`,
  `guitar` still names all of them once divided.
- `--solo` wins over `--mute`, like on a mixing desk.
- The app saves each song's mix to `<folder>/mix.json`; the CLI only reads it,
  with `--saved`, and never writes it.
