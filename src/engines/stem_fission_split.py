"""Splits one song with Stem Fission, for Stems.

    python stem_fission_split.py SONG OUTPUT_DIR MODEL

Stems runs this with the Python that Stem Fission is installed in. Stem
Fission's own command says nothing while it works; this prints a progress bar
in the form Demucs does, and writes the same 16-bit 44.1 kHz WAVs.
"""

import base64
import json
import math
import subprocess
import sys
import warnings
import wave
from pathlib import Path

# PyTorch mentions a missing NumPy, which nothing here needs.
warnings.filterwarnings("ignore", message=".*NumPy.*")

import torch
from stem_fission import StemSeparator
from stem_fission.pipeline import CHUNK_LENGTH
from stem_fission.separator import SAMPLE_RATE

# How finely Stems draws a waveform; see waveform.h.
SLICE = SAMPLE_RATE // 10
LOUDEST = 32766 / 32768


def decode(song):
    """The song as a stereo waveform [2, samples] at the model's sample rate."""
    probe = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=channels",
         "-of", "default=nw=1:nk=1", song],
        stdout=subprocess.PIPE, text=True)
    # Mono is copied to both sides here: ffmpeg would make it 3 dB quieter.
    channels = 1 if probe.stdout.split()[:1] == ["1"] else 2
    result = subprocess.run(
        ["ffmpeg", "-nostdin", "-v", "error", "-i", song, "-map", "0:a:0",
         "-f", "f32le", "-ac", str(channels), "-ar", str(SAMPLE_RATE), "-"],
        stdout=subprocess.PIPE)
    if result.returncode or not result.stdout:
        sys.exit("ffmpeg could not read the song.")
    return torch.frombuffer(bytearray(result.stdout), dtype=torch.float32).view(-1, channels).T.expand(2, -1)


def show(done, total):
    percent = min(100, 100 * done // total)
    print(f"{percent:3d}%|{'#' * (percent // 10):<10}| {done}/{total}", end="\r", flush=True)


def watch(separator, samples):
    """Shows progress as the separator works through the song's chunks."""
    hop = CHUNK_LENGTH // separator.overlap
    margin = CHUNK_LENGTH - hop
    padding = margin if samples > 2 * margin else 0
    total = max(1, math.ceil((padding + samples) / hop))
    done = 0

    # The encoder runs once per chunk, before anything else does.
    def started(*_):
        nonlocal done
        show(min(done, total), total)
        done += 1

    separator.encoder.register_forward_pre_hook(started)
    return total


def level(values):
    """0 to 1 as bytes, on the scale Stems draws waveforms with."""
    levels = (values.clamp(0, 1).sqrt() * 255).round().to(torch.uint8).cpu()
    return [base64.b64encode(bytes(row)).decode() for row in levels.tolist()]


def draw(separator, samples):
    """Shows what the stems look like as each chunk comes off the card."""
    hop = CHUNK_LENGTH // separator.overlap
    margin = CHUNK_LENGTH - hop
    padding = margin if samples > 2 * margin else 0
    names = [stem for stems in separator.separators for stem in stems]
    separate = separator._separate_chunk
    done = 0

    def separate_and_draw(chunk):
        nonlocal done
        estimates = separate(chunk)
        start = done * hop - padding
        done += 1
        try:
            # The middle of a chunk is what it's best at; the ends overlap
            # the chunks beside it.
            first = 0 if start <= 0 else start + margin // 2
            last = min(samples, start + margin // 2 + hop)
            if start + CHUNK_LENGTH >= samples + padding:
                last = min(samples, start + estimates.shape[-1])
            slices = max(0, last - first) // SLICE
            if slices > 0:
                part = estimates[..., first - start:first - start + slices * SLICE].float()
                part = part.unflatten(-1, (slices, SLICE))
                peaks = level(part.abs().amax((1, 3)))
                loudness = level(part.square().mean((1, 3)).sqrt())
                print("\nstems-waveform " + json.dumps(
                    {"from": first // SLICE, "stems": dict(zip(names, zip(peaks, loudness)))}), flush=True)
        except Exception:
            # Only a picture: the split goes on without it.
            separator._separate_chunk = separate
        return estimates

    separator._separate_chunk = separate_and_draw


def save(path, waveform):
    samples = (waveform.T.contiguous() * 32768).round().clamp(-32768, 32767).to(torch.int16)
    data = bytearray(2 * samples.numel())
    torch.frombuffer(data, dtype=torch.int16).copy_(samples.flatten())
    with wave.open(str(path), "wb") as file:
        file.setnchannels(2)
        file.setsampwidth(2)
        file.setframerate(SAMPLE_RATE)
        file.writeframes(data)


def main():
    song, output, model = sys.argv[1:]
    waveform = decode(song)
    # The first split downloads the weights here.
    separator = StemSeparator.from_pretrained(model, quality="medium")
    print(f"Separating track {song} on {separator.device.type}", flush=True)
    total = watch(separator, waveform.shape[1])
    draw(separator, waveform.shape[1])
    stems = separator.separate(waveform, SAMPLE_RATE)
    show(total, total)
    print(flush=True)

    # A stem can peak above full scale where the others cancel it. All of
    # them come down together, so they still add up to the song's balance.
    peak = max(float(stem.abs().max()) for stem in stems.values())
    gain = min(1.0, LOUDEST / peak) if peak > 0 else 1.0
    folder = Path(output)
    folder.mkdir(parents=True, exist_ok=True)
    for name, stem in stems.items():
        save(folder / f"{name}.wav", stem * gain)


if __name__ == "__main__":
    try:
        main()
    except torch.OutOfMemoryError:
        needs = "8 GB" if sys.argv[3] == "v1-Large" else "4 GB"
        hint = " Or choose v1-Small in Settings." if sys.argv[3] == "v1-Large" else ""
        sys.exit(f"The graphics card ran out of memory: Stem Fission {sys.argv[3]} needs about {needs} free. "
                 f"Close other programs that use the card and try again.{hint}")
