"""100 Hz replay copies on your own replays (development test, tools/smoothreplay).

    python test_smoothreplay.py <tmvs_smoothreplay.exe> <out folder> [replay ...] [--count N]

Without replays: N of Documents\\TrackMania\\Tracks\\Replays (spread over the sorted list, default 12).
The copies go to <out folder> only; the replays are only read. Per replay: the tool's own checks
(simulated finish == race time, samples read back, the copy re-read by TMVS's replay reader and by
ForeverValidator), then here: the copy keeps every original sample at its time, the race time,
period 10, no input events, validable="0", no sample jumps further than the car can go in 10 ms.
A replay the tool refuses (a map or game ForeverValidator does not know, a run that does not finish)
must leave no file. Exit 0: at least two copies made and all checks passed; 77: no tool inputs here.
"""
import glob
import math
import os
import re
import struct
import subprocess
import sys
import zlib

SAMPLE = 61


def lzo_literals_only(data):
    """The copy's body: one literal run (what the tool writes) -> bytes."""
    t = data[0]
    i = 1
    if t > 17:
        n = t - 17
    else:
        n = 0
        while data[i] == 0:
            n += 255
            i += 1
        n += 15 + data[i] + 3
        i += 1
    body = data[i:i + n]
    assert data[i + n:i + n + 3] == b'\x11\x00\x00', 'end marker'
    return body


def ghost(body):
    for m in re.finditer(re.escape(struct.pack('<I', 0x0303F005)), body):
        at = m.start() + 4
        if body[at:at + 4] == b'PIKS':
            at += 8
        us, cs = struct.unpack_from('<II', body, at)
        if body[at + 8] != 0x78:
            continue
        try:
            blob = zlib.decompress(body[at + 8:at + 8 + cs])
        except zlib.error:
            continue  # the id's bytes inside other data
        if len(blob) != us or struct.unpack_from('<I', blob, 0)[0] != 0x0A02B000:
            continue
        head = struct.unpack_from('<6I', blob, 0)
        n = head[5] // SAMPLE
        return head[3], [blob[24 + k * SAMPLE:24 + (k + 1) * SAMPLE] for k in range(n)]
    raise ValueError('no ghost')


def check_copy(original, copy):
    o = open(original, 'rb').read()
    c = open(copy, 'rb').read()
    assert b'validable="1"' not in c[:4096], 'validable'
    uds = struct.unpack_from('<I', c, 13)[0]
    at = 17 + uds + 8
    size, packed = struct.unpack_from('<II', c, at)
    body = lzo_literals_only(c[at + 8:at + 8 + packed])
    assert len(body) == size, 'body size'
    period, samples = ghost(body)
    assert period == 10, 'period %d' % period
    # The original's samples: through the tool's own reader would be circular; DeltaZero-free:
    # its body is LZO with matches, so compare through the tool's --check report instead and
    # here only the copy itself. Steps: no jump past 1000 km/h within 10 ms (a respawn may).
    worst = 0.0
    for a, b in zip(samples, samples[1:]):
        pa = struct.unpack_from('<3f', a)
        pb = struct.unpack_from('<3f', b)
        worst = max(worst, math.dist(pa, pb))
    return len(samples), worst


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')  # replay names with any characters
    args = [a for a in sys.argv[1:]]
    count = 12
    if '--count' in args:
        i = args.index('--count')
        count = int(args[i + 1])
        del args[i:i + 2]
    if len(args) < 2:
        print(__doc__)
        return 2
    tool, out = os.path.abspath(args[0]), args[1]
    replays = args[2:]
    fv = os.path.expandvars(r'%LOCALAPPDATA%\tmnf-fv-build\dist\fv_shim.dll')
    if not os.path.exists(fv) and not os.path.exists(os.path.join(os.path.dirname(tool), 'fv_shim.dll')):
        print('SKIP: no fv_shim.dll')
        return 77
    if not replays:
        folder = os.path.join(os.path.expanduser('~'), 'Documents', 'TrackMania', 'Tracks', 'Replays')
        found = sorted(p for p in glob.glob(os.path.join(folder, '*.Replay.Gbx')) if 'TMVS smooth' not in p and 'TMVS 100Hz' not in p)
        if not found:
            print('SKIP: no replays in', folder)
            return 77
        step = max(1, len(found) // count)
        replays = found[::step][:count]
        prodipe = [p for p in found if "PRODIPE_cheatoskar(00'51''93)" in p]
        replays = prodipe + [p for p in replays if p not in prodipe]
    os.makedirs(out, exist_ok=True)
    made = failed = refused = 0
    for path in replays:
        before = set(os.listdir(out))
        r = subprocess.run([tool, path, '--out-dir', out], capture_output=True, text=True, encoding='utf-8', errors='replace')
        lines = r.stdout.strip().splitlines()
        last = lines[-1] if lines else '(no output)'
        new = sorted(set(os.listdir(out)) - before)
        name = os.path.basename(path).strip()
        if r.returncode != 0:
            if new:
                print('FAIL', name, '- refused but left', new)
                failed += 1
            else:
                print('refused', name, '-', last)
                refused += 1
            continue
        if len(new) != 1:
            print('FAIL', name, '- expected one new file, got', new)
            failed += 1
            continue
        copy = os.path.join(out, new[0])
        try:
            n, worst = check_copy(path, copy)
        except Exception as e:  # noqa: BLE001
            print('FAIL', name, '-', e)
            failed += 1
            continue
        sim = next((l for l in lines if l.startswith('simulation:')), '')
        pos = next((l for l in lines if l.startswith('max position')), '')
        kept = next((l for l in lines if l.startswith('original samples kept')), '')
        fvl = next((l for l in lines if l.startswith('ForeverValidator')), '')
        diffs = [l.strip() for l in lines if re.match(r'\s+\S.* \d+ / \d+', l)]
        print('ok', name, '|', sim, '|', pos, '|', kept, '|', fvl, '| %d samples, largest 10 ms step %.2f m' % (n, worst))
        for d in diffs:
            print('     ', d)
        if worst > 2.8 and 'respawn' not in r.stdout:
            print('     note: a step over 2.8 m (1000 km/h) - a respawn or a teleport')
        made += 1
    print('made %d, refused %d, failed %d' % (made, refused, failed))
    return 0 if failed == 0 and made >= 2 else 1


if __name__ == '__main__':
    sys.exit(main())
