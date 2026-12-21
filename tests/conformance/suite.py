"""Compare synthetic PICO-8 music with the production mixer, without game assets."""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import wave

ROOT = Path(__file__).resolve().parents[2]
RATE = 22050
TICK = 183
WAVES = 'triangle tilted saw square pulse organ noise phaser'.split()
EFFECTS = 'plain slide vibrato drop fade-in fade-out fast-arp slow-arp'.split()


def probes():
    sounds, patterns, cases = [], [], []
    position = 0

    def pattern(speed, *voices, flags=0):
        nonlocal position
        ids = []
        for notes in voices:
            assert len(notes) == 32
            ids.append(len(sounds))
            sounds.append(f'{flags:02x}{speed:02x}0000' + ''.join(
                f'{pitch:02x}{inst}{volume}{effect}' for pitch, inst, volume, effect in notes))
        patterns.append('00 ' + ''.join(f'{i:02x}' for i in ids).ljust(8, '4'))
        position += 32 * speed * TICK

    def marker():
        pattern(2, [(33, 0, 7 if i in (0, 1, 4, 5, 10, 11, 12, 13) else 0, 0)
                    for i in range(32)])

    # Reserve instruments 0 and 1. A custom waveform packs pairs of signed
    # PCM bytes into the usual five hex digits per tracker row.
    sounds.append('00020004' + '18070241501833024010' + '00000'*28)
    def pair(byte):
        return f'{byte%64:02x}{byte//64+(byte&1)*4+(byte>>7)*8:x}{byte//2%8}{byte//16%8}'
    sounds.append('00008000'+''.join(pair(int(64*math.sin(i*math.pi/16))%256) for i in range(32)))

    marker()
    for inst, label in enumerate(WAVES):
        # Noise needs many windows for a stable estimate of band energy.
        speed = 64 if label=='noise' else 8
        for base in (0, 32):
            for i in range(32):
                cases.append((label, base+i, position+i*speed*TICK, speed*TICK))
            pattern(speed, [(base+i, inst, 7, 0) for i in range(32)])
    for volume in range(8):
        cases.append(('volume', volume, position+volume*4*8*TICK, 4*8*TICK))
    pattern(8, [(33, 0, i//4, 0) for i in range(32)])
    for speed in (6, 16):
        notes = []
        for effect, label in enumerate(EFFECTS):
            cases.append((label, speed, position+effect*4*speed*TICK, 4*speed*TICK))
            notes.extend((p, 0, 6, effect) for p in (21, 33, 28, 37))
        pattern(speed, notes)
    # Separate steep bends from the vibrato in the general effects sweep.
    for speed in (1, 9):
        notes = [(45, 0, 5, 1), (21, 0, 7, 1), (45, 0, 2, 1), (33, 0, 0, 1),
                 (21, 0, 0, 0), (45, 0, 7, 1), (21, 0, 7, 1), (0, 0, 0, 0)]
        cases.append(('slide-wide', speed, position, 8*speed*TICK))
        cases.append(('drop-wide', speed, position+8*speed*TICK, 8*speed*TICK))
        for pitch in (45, 60, 33, 12):
            notes.extend([(pitch, 0, 7, 3), (0, 0, 0, 0)])
        pattern(speed, notes+[(0, 0, 0, 0)]*16)
    # Repeated notes expose unwanted phase resets. Five-tick rows also
    # straddle the two-tick vibrato steps, while long rows span two cycles.
    for speed in (1, 5, 32):
        notes = []
        for pitch in (12, 33, 45, 63):
            cases.append(('vibrato-'+str(speed), pitch, position+len(notes)*speed*TICK,
                          8*speed*TICK))
            notes.extend([(pitch, 0, 6, 2)]*8)
        pattern(speed, notes)
    # Cross the speed cutoff with independent changes in volume and instrument.
    for speed in (8, 9):
        notes = []
        for effect in (6, 7):
            cases.append((EFFECTS[effect]+'-mixed', speed, position+len(notes)*speed*TICK,
                          16*speed*TICK))
            for i in range(16):
                notes.append(((21, 33, 28, 37)[i%4], i%4 if i>=8 else 0,
                              (7, 2, 5, 0)[i%4] if i<8 else 6, effect))
        pattern(speed, notes)
    cases.append(('chord', 4, position, 30*8*TICK))
    pattern(8, *[[(p, i, 3, 0)]*30+[(0, 0, 0, 0)]*2 for i, p in enumerate((21, 25, 28, 33))])
    # Begin after a rest and hold through the transition to the next pattern.
    # Measure short windows separately so a shifted beat cannot average out.
    pattern(8, [(33, 0, 7, 0)]*5 + [(33, 0, 0, 0)]*3 + [(33, 7, 7, 0)]*24)
    for i in range(48):
        cases.append(('phaser-beat', i, position+(i-24)*8*TICK, 8*TICK))
    pattern(8, [(33, 7, 7, 0)]*24 + [(0, 0, 0, 0)]*8)
    rest = (0, 0, 0, 0)
    for label, flags, wave in [('noiz', 2, 6), ('buzz', 4, 0), ('detune', 8, 0),
                               ('detune', 16, 0), ('echo', 24, 0), ('echo', 48, 0),
                               ('dampen', 72, 3), ('dampen', 144, 3)]:
        cases.append((label, flags, position, 24*4*TICK))
        pattern(4, [(33, wave, 5, 0)]*12+[rest]*20, flags=flags)
    for inst in (8, 9):
        cases.append(('custom', inst, position, 24*6*TICK))
        pattern(6, [(pitch, inst, 5, effect) for pitch, effect in
                    [(24,0),(24,0),(36,0),(36,3),(24,3),(24,0)]*4]+[rest]*8)
    marker()
    patterns[-1] = '04' + patterns[-1][2:]
    cart = ['pico-8 cartridge // http://www.pico-8.com', 'version 42', '__lua__',
            'music(0)', 'function _update() end', '__sfx__', *sounds, '__music__', *patterns]
    return '\n'.join(cart)+'\n', cases, position


def render(args, path):
    text, cases, size = probes()
    cart = path/'probes.p8'
    cart.write_text(text)
    ram, pcm = path/'audio.bin', path/'mixer.raw'
    subprocess.run([args.lua, 'tests/conformance/pack.lua', cart, ram], cwd=ROOT, check=True)
    subprocess.run([args.renderer.resolve(), ram, pcm], check=True)
    data = pcm.read_bytes()
    if not (size <= len(data)//2 < size+384 and any(data[:1024])):
        raise SystemExit('Mixer did not render the expected pattern sequence')
    return cases, size, data[:size*2]


def capture(executable, path, size):
    # SDL's disk backend writes mono signed 16-bit PCM, including the startup jingle.
    raw = path/'capture.raw'
    raw.unlink(missing_ok=True)
    home = path/'home'
    home.mkdir(exist_ok=True)
    env = dict(os.environ, HOME=str(home), SDL_AUDIODRIVER='disk',
               SDL_DISKAUDIOFILE=str(raw), SDL_DISKAUDIODELAY='1')
    with subprocess.Popen([executable, '-run', path/'probes.p8', '-volume', '256'],
                          cwd=path, env=env) as proc:
        try:
            for _ in range(300):
                time.sleep(.1)
                if proc.poll() is not None:
                    raise SystemExit(f'PICO-8 exited before capture finished ({proc.returncode})')
                if raw.exists() and raw.stat().st_size > 2*size:
                    data = np.fromfile(raw, '<i2')
                    start = marker(data)
                    if start is not None and len(data) >= start+size:
                        return data[start:start+size]
            raise SystemExit('Timed out waiting for PICO-8 audio sync tones')
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()


def marker(data):
    # Look for the two short bursts and one long burst, with silence between.
    indices = np.flatnonzero(np.abs(data.astype(np.int32)) > 400)
    starts = indices[np.r_[True, np.diff(indices)>200]] if indices.size else []
    for a, b, c in zip(starts, starts[1:], starts[2:]):
        if abs(b-a-8*TICK)<64 and abs(c-a-20*TICK)<64:
            return int(a)
    return None


def validate(data, size):
    if len(data) != size or marker(data[:64*TICK]) != 0 or marker(data[-64*TICK:]) != 0:
        raise SystemExit('Missing or misaligned sync tones. Check capture format and music timing.')


def write_wave(file, data):
    with wave.open(str(file), 'wb') as out:
        out.setparams((1, 2, RATE, 0, 'NONE', 'not compressed'))
        out.writeframes(data.tobytes())


def spectrum(x):
    windows = np.lib.stride_tricks.sliding_window_view(x, 1024)[::256]
    return np.abs(np.fft.rfft(windows*np.hanning(1024)))


def noise_bands(spectrogram):
    # Compare energy, not the random phases or individual FFT peaks.
    power = np.mean(spectrogram**2, axis=0)
    return np.sqrt(np.add.reduceat(power, [0, 8, 16, 32, 64, 128, 256]))


def rms(x):
    return np.sqrt(np.mean(x*x))


def compare(cases, reference, mixer):
    ref, actual = reference.astype(float), mixer.astype(float)
    # Calibrate once with the first sync tone. Preserve relative levels across cases.
    actual *= rms(ref[128:640])/rms(actual[128:640])
    results = []
    for group, key, start, length in cases:
        # Skip the short transition smoothing at note boundaries.
        region = slice(start+96, start+length-96)
        x, y = ref[region], actual[region]
        if group=='volume' and key==0:
            if max(rms(x), rms(y))>1:
                raise SystemExit('Expected silence at volume zero')
            continue
        a, b = spectrum(x), spectrum(y)
        if group in ('noise', 'noiz'):
            a, b = noise_bands(a), noise_bands(b)
        score = (a*b).sum()/max(1, np.linalg.norm(a)*np.linalg.norm(b))
        delta = 20*np.log10(max(1, rms(y))/max(1, rms(x)))
        results.append(dict(group=group, case=key, start=start, samples=length,
                            similarity=float(score), level_db=float(delta)))
    return results


# Floors for mean and worst-case spectral similarity, then max absolute dB.
# These guard the current 0.2.7 comparison, including known inaccuracies.
LIMITS = {
    'noise': (.99, .96, 1.5),
    'phaser': (.995, .99, .3),
    'phaser-beat': (.995, .99, .3),
    **{group: (.999, .998, .1) for group in ('vibrato', 'vibrato-1', 'vibrato-5', 'vibrato-32')},
    'slide': (.995, .99, .2),
    'slide-wide': (.995, .99, .2),
    'drop-wide': (.995, .99, .2),
    'drop': (.985, .98, .4),
    'fade-in': (.98, .97, .5),
    'fade-out': (.98, .97, .5),
    'fast-arp-mixed': (.96, .95, .8),
    'slow-arp-mixed': (.96, .95, .8),
}


def report(path, results):
    (path/'report.json').write_text(json.dumps(results, indent=2)+'\n')
    failed = []
    print('Group          Mean    Worst   Max |dB|')
    for group in dict.fromkeys(row['group'] for row in results):
        rows = [r for r in results if r['group']==group]
        scores = [r['similarity'] for r in rows]
        error = max(abs(r['level_db']) for r in rows)
        print(f'{group:12} {np.mean(scores):7.3f}  {min(scores):7.3f}  {error:8.2f}')
        mean, worst, db = LIMITS.get(group, (.98, .97, .8))
        if np.mean(scores)<mean or min(scores)<worst or error>db:
            failed.append(group)
    if failed:
        raise SystemExit('Audio regression in '+', '.join(failed))


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--renderer', type=Path, default=ROOT/'build/meson/audio-render')
    cli.add_argument('--lua', default=shutil.which('luajit') or 'lua5.1')
    cli.add_argument('--out', type=Path, default=ROOT/'build/conformance')
    mode = cli.add_mutually_exclusive_group(required=True)
    mode.add_argument('--smoke', action='store_true')
    mode.add_argument('--pico8', type=Path)
    mode.add_argument('--reuse', action='store_true')
    args = cli.parse_args()
    if args.smoke:
        with tempfile.TemporaryDirectory() as tmp:
            render(args, Path(tmp))
        return
    global np
    import numpy as np
    path = args.out.resolve()
    path.mkdir(parents=True, exist_ok=True)
    cases, size, data = render(args, path)
    mixer = np.frombuffer(data, '<i2')
    validate(mixer, size)
    reference = path/'reference.wav'
    stamp = path/'reference.p8'
    if args.pico8:
        ref = capture(args.pico8.resolve(), path, size)
        validate(ref, size)
        write_wave(reference, ref)
        shutil.copyfile(path/'probes.p8', stamp)
        (path/'capture.raw').unlink()
    else:
        if not stamp.exists() or stamp.read_bytes() != (path/'probes.p8').read_bytes():
            cli.error('No matching reference. Capture with --pico8 first.')
        with wave.open(str(reference)) as wav:
            ref = np.frombuffer(wav.readframes(wav.getnframes()), '<i2')
        validate(ref, size)
    write_wave(path/'mixer.wav', mixer)
    report(path, compare(cases, ref, mixer))


if __name__ == '__main__':
    main()
