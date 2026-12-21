"""Render the menu cues in the supplied decrypted CTR-N-TCUE sound bank.

This is a small subset of CSEQ for this bank, not a general sequence player.
Output is mono signed 16-bit PCM at 32 kHz. Envelopes are approximated.
"""
import math
from pathlib import Path
import struct
import sys

RATE = 32000
CUES = {"open": "menu_start", "move": "cursor_move", "accept": "ctrDecide",
        "back": "ctrBack", "dialog": "ctrDialog"}


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def wave(data):
    if data[72] not in (1, 2) or u32(data, 92) != 1:
        raise ValueError("Expected mono PCM16 or DSP ADPCM")
    count = u32(data, 84)
    pos = u32(data, 36) + 8 + u32(data, 108)
    if count > 32000:
        raise ValueError("Unexpected sample length")
    if data[72] == 1:
        samples = struct.unpack_from(f"<{count}h", data, pos)
    else:
        coefficients = struct.unpack_from("<16h", data, 104 + u32(data, 116))
        samples = []
        prev = older = 0
        for i in range(count):
            if i % 14 == 0:
                header = data[pos]
                pos += 1
                k = (header >> 4) * 2
                scale = 1 << (header & 15)
            nibble = data[pos] & 15 if i % 2 else data[pos] >> 4
            pos += i % 2
            predictor = coefficients[k]*prev + coefficients[k+1]*older
            value = ((nibble ^ 8)-8)*scale + ((predictor+1024) >> 11)
            older, prev = prev, max(-32768, min(32767, value))
            samples.append(prev)
    return samples, u32(data, 76), u32(data, 80) if data[73] else count


def notes(seq, label):
    # Follow the track starts and shared tails used by these five cues.
    labels = seq.index(b"LABL")
    start = u32(seq, seq.index(label.encode()+b'\0', labels)-8)
    code = seq[72:labels]
    tracks = [start]
    budget = 512
    for pc in tracks:
        tick, program, volume, wait = 0, 0, 127, True
        while True:
            budget -= 1
            if budget < 0:
                raise ValueError("Unexpected sequence loop")
            op = code[pc]
            pc += 1
            if op == 255:
                break
            if op < 128:
                velocity, length = code[pc:pc+2]
                pc += 2
                yield tick, program, op, length, velocity*volume/127**2
                if wait:
                    tick += length
            elif op == 0xfe:
                pc += 2
            elif op == 0x88:
                tracks.append(int.from_bytes(code[pc+1:pc+4], 'big'))
                pc += 4
            elif op == 0x89:
                pc = int.from_bytes(code[pc:pc+3], 'big')
            else:
                arg = code[pc]
                pc += 1
                if op == 0x80:
                    tick += arg
                elif op == 0x81:
                    program = arg
                elif op == 0xc7:
                    wait = bool(arg)
                elif op == 0xc1:
                    volume = arg
                elif op not in (0xc3, 0xc4, 0xca, 0xcb, 0xcc, 0xd0, 0xd1, 0xd2, 0xd3, 0xdc):
                    raise ValueError(f"Unsupported command {op:#x}")


def resample(samples, pos, step):
    """Windowed sinc interpolation with a lower cutoff when pitching up."""
    radius = 12
    cutoff = min(1., 1./step)
    value = 0.
    for j in range(max(0, int(pos)-radius+1), min(len(samples), int(pos)+radius+1)):
        distance = pos-j
        phase = math.pi*distance*cutoff
        sinc = math.sin(phase)/phase if phase else 1.
        window = .5 + .5*math.cos(math.pi*distance/radius)
        value += samples[j]*cutoff*sinc*window
    return value


def render(events, bank):
    out = [0.] * (2*RATE)
    for tick, program, key, length, gain in events:
        samples, rate, loop, root = bank[program]
        step = rate / RATE * 2**((key-root)/12)
        start = round(tick*RATE/96)
        duration = length*RATE/96
        if loop == len(samples):
            # Both cursor instruments have maximum release speed. Limit each
            # one-shot to its note and taper the last millisecond to avoid a pop.
            count = math.ceil(len(samples)/step)
            if length:
                count = min(count, round(duration))
            for i in range(min(len(out)-start, count)):
                fade = min(1., (count-1-i)/(RATE//1000))
                out[start+i] += gain * fade * resample(samples, i*step, step)
            continue
        for i in range(min(len(out)-start, int(duration)+960)):
            pos = int(i*step)
            if pos >= len(samples):
                pos = loop + (pos-loop) % (len(samples)-loop)
            envelope = min(1, i/64)*math.exp(-i/(duration+1)-max(0,i-duration)/160)
            out[start+i] += gain * envelope * samples[pos]
    peak = max(map(abs, out))
    if peak == 0:
        raise ValueError("Empty cue")
    pcm = [round(x*min(.6, 14500/peak)) for x in out]
    while pcm[-1] == 0:
        pcm.pop()
    return struct.pack(f'<{len(pcm)}h', *pcm)


def extract(source, destination):
    data = source.read_bytes()
    start = data.index(b'CSAR')
    archive = data[start:start+u32(data, start+12)]
    common = archive.index(b'CSEQ')
    menu = archive.index(b'CSEQ', common+4)
    seqs = [archive[i:i+u32(archive,i+12)] for i in (common, menu)]
    # Program mapping from BANK_CTR_COMMON, also used by the menu sequence.
    pos = archive.index(b'CWAR', archive.index(b'CWAR')+4)
    bank = {}
    for program, root in [(0,69),(2,69),(4,81),(3,96),(9,72),(1,84),(5,60),(6,60),(7,60),(8,60)]:
        pos = archive.index(b'CWAV', pos)
        size = u32(archive, pos+12)
        bank[program] = (*wave(archive[pos:pos+size]), root)
        pos += size
    destination.mkdir(parents=True, exist_ok=True)
    for name, label in CUES.items():
        seq = seqs[0 if label.startswith("ctr") else 1]
        pcm = render(notes(seq, label), bank)
        (destination / f'menu_{name}.pcm').write_bytes(pcm)
        print(label, len(pcm)//2, "samples")


if __name__ == '__main__':
    extract(Path(sys.argv[1]), Path(sys.argv[2]))
