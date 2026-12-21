"""Maintainer tool for the original SDL disk capture. CIA builds use the bundled WAV."""
import argparse
import hashlib
from pathlib import Path
import struct
import wave


def write_wav(path, channels, rate, pcm):
    with wave.open(str(path), "wb") as sound:
        sound.setparams((channels, 2, rate, 0, "NONE", "NONE"))
        sound.writeframes(pcm)


def stereo_24000(mono):
    samples = [s for s, in struct.iter_unpack("<h", mono)]
    # Map output time to the native sample grid. Round duration to the
    # nearest frame and linear interpolation to the nearest PCM16 value.
    frames = (len(samples) * 24000 + 11025) // 22050
    pcm = bytearray()
    for frame in range(frames):
        index, fraction = divmod(frame * 22050, 24000)
        a = samples[index]
        b = samples[min(index + 1, len(samples) - 1)]
        value = a + ((b - a) * fraction + 12000) // 24000
        pcm.extend(struct.pack("<hh", value, value))
    return pcm


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()
    raw = args.capture.read_bytes()
    if hashlib.sha256(raw).hexdigest() != "c23e073e459aaaacd1ff971ce2148d9c2a7ccd44f1ac39b677c6a0fffa3d4fca":
        parser.error("Expected the original PICO-8 0.2.7 startup.raw capture")
    # Keep 64 silent frames before the first nonzero sample and 256 after the last.
    mono = raw[30681 * 2:42043 * 2]
    write_wav(args.output_dir / "pico8-startup-22050.wav", 1, 22050, mono)
    write_wav(args.output_dir / "pico8-startup.wav", 2, 24000, stereo_24000(mono))
