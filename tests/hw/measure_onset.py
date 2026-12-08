#!/usr/bin/env python3
"""Onset delay of the arranger's first step on a recorded OP-1 tape (P6 hardware run; results in docs/release.md).

Reads a WAV or AIFF/AIFC file (stdlib only: the aifc module is gone since Python 3.13, so both formats are parsed here),
finds where sounds start and reports their timing in samples. Formats: 16-bit AIFF is what the OP-1 tape export
writes; 16 / 24 / 32-bit integer and 32-bit float WAV or AIFF-C (NONE, sowt, fl32) are what a computer recording of
the OP-1's output usually gives (block A, B and E use one). Anything else is refused. The reference is EXPLICIT and
depends on the scenario:

  S23, S24  the reference is the tape record start, given as a sample position in the exported file with --ref-sample
            (0 when the recording was made from the start of the tape and the whole track was exported). The delay is
            the first onset in the signal minus that position. Pass: 0 <= delay <= 64 samples.
  S13       the reference is a click from the MIDI clock source, recorded on ANOTHER tape track and exported as its own
            file (--ref-file). Every onset in the signal is paired with the nearest click onset; the delays are printed
            with their median. A calibration pass with a stock sequencer in the same setup gives that setup's own
            offset (its median); the arranger pass is then judged with --offset <that median>.
            Pass: every |delay - offset| <= 64 samples (without --offset the offset is 0).
  intervals the signal alone: a pattern with a note on every step, recorded across an event (mode switch, tape start,
            pattern change). Every interval between two onsets is compared with the step length (--step-samples, or
            --bpm with --steps-per-beat, default 4 = 1/16). Pass: every |interval - step| <= 64 samples (no gap, no
            doubled or shifted step at the event); with --allow-one N, one interval may be off by up to N samples.
            The min, max and spread of the errors (and of the S13 delays) are printed.

    python3 -I tests/hw/measure_onset.py --scenario S23 --ref-sample 0 track_1.aif
    python3 -I tests/hw/measure_onset.py --scenario S13 --ref-file track_2.aif track_1.aif            (calibration)
    python3 -I tests/hw/measure_onset.py --scenario S13 --ref-file track_2.aif --offset 210 track_1.aif
    python3 -I tests/hw/measure_onset.py --scenario intervals --bpm 120 recording.wav
    python3 -I tests/hw/measure_onset.py --selftest

An onset is the first sample whose absolute value reaches the threshold (default -45 dBFS) after at least --gap-ms of
samples below it. Use a sound with an instant attack (a drum hit, or a synth with attack 0) so the first sample above
the threshold is the start of the note. Exit status: 0 pass, 1 fail, 2 usage or file error.
Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import argparse
import array
import math
import os
import struct
import sys
import tempfile

MAX_DELAY = 64          # P6-A4: one audio block


class AudioError(Exception):
    pass


def _ext80(b):
    """IEEE 754 80-bit extended (AIFF COMM sample rate) -> float"""
    exp = ((b[0] & 0x7F) << 8) | b[1]
    mant = int.from_bytes(b[2:10], 'big')
    if exp == 0 and mant == 0:
        return 0.0
    v = mant * 2.0 ** (exp - 16383 - 63)
    return -v if b[0] & 0x80 else v


def _decode(raw, width, big, fmt_float, channels, channel):
    """interleaved PCM bytes -> array of ints (or floats) of one channel"""
    frame = width * channels
    n = len(raw) // frame
    if fmt_float:
        if width != 4:
            raise AudioError('only 32-bit float is supported')
        a = array.array('f')
        a.frombytes(raw[:n * frame])
        if (sys.byteorder == 'big') != big:
            a.byteswap()
        return a[channel::channels], 1.0
    if width in (2, 4):
        a = array.array('h' if width == 2 else 'i')
        if a.itemsize != width:
            raise AudioError('no native %d-byte integer array' % width)
        a.frombytes(raw[:n * frame])
        if (sys.byteorder == 'big') != big:
            a.byteswap()
        return a[channel::channels], float(1 << (8 * width - 1))
    if width == 3:
        out = array.array('i', bytes(4 * n))
        order = 'big' if big else 'little'
        off = channel * 3
        for i in range(n):
            p = i * frame + off
            out[i] = int.from_bytes(raw[p:p + 3], order, signed=True)
        return out, float(1 << 23)
    raise AudioError('unsupported sample width %d bits (16, 24, 32 or 32-bit float)' % (8 * width))


def read_audio(path, channel=0):
    """-> (samples of one channel, full scale, sample rate, channel count)"""
    with open(path, 'rb') as f:
        data = f.read()
    if len(data) < 12:
        raise AudioError('%s: too short' % path)
    if data[:4] == b'RIFF' and data[8:12] == b'WAVE':
        pos, fmt, raw = 12, None, None
        while pos + 8 <= len(data):
            cid, size = data[pos:pos + 4], struct.unpack('<I', data[pos + 4:pos + 8])[0]
            body = data[pos + 8:pos + 8 + size]
            if cid == b'fmt ':
                tag, ch, rate, _, _, bits = struct.unpack('<HHIIHH', body[:16])
                if tag == 0xFFFE and len(body) >= 26:
                    tag = struct.unpack('<H', body[24:26])[0]
                fmt = (tag, ch, rate, bits)
            elif cid == b'data':
                raw = body
            pos += 8 + size + (size & 1)
        if not fmt or raw is None:
            raise AudioError('%s: WAV without fmt or data chunk' % path)
        tag, ch, rate, bits = fmt
        if tag not in (1, 3):
            raise AudioError('%s: WAV format %d is not PCM or float' % (path, tag))
        big, fl = False, tag == 3
    elif data[:4] == b'FORM' and data[8:12] in (b'AIFF', b'AIFC'):
        pos, comm, raw, aifc = 12, None, None, data[8:12] == b'AIFC'
        while pos + 8 <= len(data):
            cid, size = data[pos:pos + 4], struct.unpack('>I', data[pos + 4:pos + 8])[0]
            body = data[pos + 8:pos + 8 + size]
            if cid == b'COMM':
                ch, frames, bits = struct.unpack('>hIh', body[:8])
                rate = _ext80(body[8:18])
                comp = body[18:22] if aifc and len(body) >= 22 else b'NONE'
                comm = (ch, frames, bits, rate, comp)
            elif cid == b'SSND':
                off = struct.unpack('>I', body[:4])[0]
                raw = body[8 + off:]
            pos += 8 + size + (size & 1)
        if not comm or raw is None:
            raise AudioError('%s: AIFF without COMM or SSND chunk' % path)
        ch, frames, bits, rate, comp = comm
        if comp not in (b'NONE', b'twos', b'sowt', b'fl32', b'FL32'):
            raise AudioError('%s: AIFF-C compression %r is not supported' % (path, comp))
        big, fl = comp != b'sowt', comp in (b'fl32', b'FL32')
        raw = raw[:frames * ch * ((bits + 7) // 8)]
    else:
        raise AudioError('%s: not a WAV or AIFF file' % path)
    if not 0 <= channel < ch:
        raise AudioError('%s: channel %d out of range (the file has %d)' % (path, channel, ch))
    samples, full = _decode(raw, (bits + 7) // 8, big, fl, ch, channel)
    return samples, full, int(round(rate)), ch


def onsets(samples, full, threshold_db, gap, start=0):
    """sample positions where the signal reaches the threshold after at least `gap` samples below it"""
    level = full * 10.0 ** (threshold_db / 20.0)
    out, quiet = [], gap          # the file start counts as silence
    for i in range(start, len(samples)):
        if abs(samples[i]) >= level:
            if quiet >= gap:
                out.append(i)
            quiet = 0
        else:
            quiet += 1
    return out


def spread_line(values, what):
    """min, max and spread of a list of sample counts"""
    lo, hi = min(values), max(values)
    return '%s: min %s, max %s, spread %s samples' % (what, round(lo, 1), round(hi, 1), round(hi - lo, 1))


def measure_tape(args, sig, full, rate, gap):
    """S23, S24: the first onset after the tape record start (--ref-sample)"""
    if args.ref_sample is None or args.ref_file:
        raise AudioError('%s needs --ref-sample (the tape record start in the exported file), not --ref-file'
                         % args.scenario)
    ref = args.ref_sample
    if ref < 0 or ref >= len(sig):
        raise AudioError('--ref-sample %d is outside the file' % ref)
    ok = True
    if abs(sig[ref]) >= full * 10.0 ** (args.threshold / 20.0):
        print('WARNING: the signal is already above the threshold at the reference: the step started before the '
              'recording (delay < 0, not measurable)')
        ok = False
    found = onsets(sig, full, args.threshold, gap, ref)
    if not found:
        raise AudioError('no onset after the reference')
    d = found[0] - ref
    ok = ok and 0 <= d <= MAX_DELAY
    print('reference (tape record start): sample %d' % ref)
    print('first onset: sample %d' % found[0])
    print('onset delay: %d samples (%.2f ms) -> %s (rule: 0 <= delay <= %d)'
          % (d, d * 1000.0 / rate, 'PASS' if ok else 'FAIL', MAX_DELAY))
    return 0 if ok else 1


def measure_clock(args, sig, full, rate, gap):
    """S13: every onset against the nearest click of the MIDI clock source (--ref-file), less the calibration offset"""
    if not args.ref_file or args.ref_sample is not None:
        raise AudioError('S13 needs --ref-file (the MIDI clock source click, recorded on another track), not '
                         '--ref-sample')
    ref, rfull, rrate, _ = read_audio(args.ref_file, args.ref_channel)
    if rrate != rate:
        raise AudioError('the files have different sample rates (%d, %d)' % (rate, rrate))
    clicks = onsets(ref, rfull, args.threshold, gap)
    notes = onsets(sig, full, args.threshold, gap)
    if not clicks or not notes:
        raise AudioError('no onset in %s' % ('the reference' if not clicks else 'the signal'))
    if args.count:
        notes = notes[:args.count]
    print('reference: %s, %d click onsets; signal: %d onsets; offset %d' % (args.ref_file, len(clicks), len(notes),
                                                                          args.offset))
    worst, j, delays = 0, 0, []
    for k, n in enumerate(notes):
        while j + 1 < len(clicks) and abs(clicks[j + 1] - n) <= abs(clicks[j] - n):
            j += 1
        d = n - clicks[j]
        delays.append(d)
        worst = max(worst, abs(d - args.offset))
        if k < 8 or abs(d - args.offset) > MAX_DELAY:
            print('onset %d: sample %d, click %d, delay %d samples (%.2f ms)%s'
                  % (k + 1, n, clicks[j], d, d * 1000.0 / rate, '' if abs(d - args.offset) <= MAX_DELAY else '  <-- over'))
    srt = sorted(delays)
    med = srt[len(srt) // 2] if len(srt) % 2 else (srt[len(srt) // 2 - 1] + srt[len(srt) // 2]) // 2
    print(spread_line(delays, 'delays'))
    print('median delay: %d samples (use it as --offset when this is the calibration pass)' % med)
    ok = worst <= MAX_DELAY
    print('largest |delay - offset|: %d samples over %d onsets -> %s (rule: every |delay - offset| <= %d)'
          % (worst, len(notes), 'PASS' if ok else 'FAIL', MAX_DELAY))
    return 0 if ok else 1


def measure_intervals(args, sig, full, rate, gap):
    """intervals: every interval between two onsets against the step length; --allow-one N lets one interval be off by
    up to N samples (the mode switch of A1: the last onset before it and the first after it come from different
    instruments)"""
    if args.ref_file or args.ref_sample is not None:
        raise AudioError('intervals takes no reference: the signal alone')
    step = args.step_samples or (rate * 60.0 / args.bpm / args.steps_per_beat if args.bpm else 0)
    if step <= 0:
        raise AudioError('intervals needs --step-samples or --bpm')
    notes = onsets(sig, full, args.threshold, gap)
    if args.count:
        notes = notes[:args.count]
    if len(notes) < 2:
        raise AudioError('fewer than 2 onsets')
    print('step: %.1f samples; %d onsets' % (step, len(notes)))
    errors, over = [], []
    for k in range(1, len(notes)):
        iv = notes[k] - notes[k - 1]
        e = iv - step
        errors.append(e)
        if abs(e) > MAX_DELAY:
            over.append(abs(e))
            print('interval %d (onset at %d): %d samples, error %+.1f  <-- over' % (k, notes[k], iv, e))
    print(spread_line(errors, 'interval - step'))
    ok = not over or (args.allow_one > 0 and len(over) == 1 and over[0] <= args.allow_one)
    rule = 'every |interval - step| <= %d' % MAX_DELAY
    if args.allow_one > 0:
        rule += ', except one interval <= %d' % args.allow_one
    print('largest |interval - step|: %.1f samples over %d intervals -> %s (rule: %s)'
          % (max(abs(e) for e in errors), len(errors), 'PASS' if ok else 'FAIL', rule))
    return 0 if ok else 1


def measure(args):
    sig, full, rate, _ = read_audio(args.signal, args.channel)
    gap = max(1, int(args.gap_ms * rate / 1000.0))
    print('signal: %s, %d Hz, %d samples, channel %d' % (args.signal, rate, len(sig), args.channel))
    if args.scenario in ('S23', 'S24'):
        return measure_tape(args, sig, full, rate, gap)
    if args.scenario == 'intervals':
        return measure_intervals(args, sig, full, rate, gap)
    return measure_clock(args, sig, full, rate, gap)


# ---- self test: synthetic files in a temporary directory ----
def _write_wav(path, chans, rate=44100):
    n = len(chans[0])
    frames = b''.join(struct.pack('<' + 'h' * len(chans), *(c[i] for c in chans)) for i in range(n))
    hdr = struct.pack('<4sI4s4sIHHIIHH4sI', b'RIFF', 36 + len(frames), b'WAVE', b'fmt ', 16, 1, len(chans), rate,
                      rate * 2 * len(chans), 2 * len(chans), 16, b'data', len(frames))
    with open(path, 'wb') as f:
        f.write(hdr + frames)


def _write_wav24(path, mono, rate=44100):
    frames = b''.join((v * 256).to_bytes(3, 'little', signed=True) for v in mono)
    hdr = struct.pack('<4sI4s4sIHHIIHH4sI', b'RIFF', 36 + len(frames), b'WAVE', b'fmt ', 16, 1, 1, rate, rate * 3, 3, 24,
                      b'data', len(frames))
    with open(path, 'wb') as f:
        f.write(hdr + frames)


def _ext80_44100():
    return bytes([0x40, 0x0E, 0xAC, 0x44, 0, 0, 0, 0, 0, 0])


def _write_aiff(path, chans):
    n = len(chans[0])
    frames = b''.join(struct.pack('>' + 'h' * len(chans), *(c[i] for c in chans)) for i in range(n))
    comm = struct.pack('>hIh', len(chans), n, 16) + _ext80_44100()
    ssnd = struct.pack('>II', 0, 0) + frames
    body = b'AIFF' + b'COMM' + struct.pack('>I', len(comm)) + comm + b'SSND' + struct.pack('>I', len(ssnd)) + ssnd
    with open(path, 'wb') as f:
        f.write(b'FORM' + struct.pack('>I', len(body)) + body)


def selftest():
    fails = 0
    rate, n = 44100, 44100

    def tone(starts, length=2000, amp=12000):
        s = [0] * n
        for t in starts:
            for i in range(t, min(n, t + length)):
                s[i] = int(amp * math.sin(2 * math.pi * 440 * (i - t) / rate + 0.5))
        return s

    def run(argv):
        ap = parser()
        try:
            return measure(ap.parse_args(argv))
        except AudioError as e:
            print('error:', e)
            return 2

    assert abs(_ext80(_ext80_44100()) - 44100.0) < 1e-6
    with tempfile.TemporaryDirectory() as d:
        sig = tone([1000 + 40])
        _write_wav(os.path.join(d, 's.wav'), [sig, [0] * n])
        _write_aiff(os.path.join(d, 's.aif'), [[0] * n, sig])
        s, full, r, ch = read_audio(os.path.join(d, 's.aif'), 1)
        fails += not (r == 44100 and ch == 2 and full == 32768.0 and list(s[1040:1042]) == sig[1040:1042])
        fails += run(['--scenario', 'S23', '--ref-sample', '1000', os.path.join(d, 's.wav')]) != 0
        fails += run(['--scenario', 'S24', '--ref-sample', '1000', '--channel', '1', os.path.join(d, 's.aif')]) != 0
        fails += run(['--scenario', 'S23', '--ref-sample', '900', os.path.join(d, 's.wav')]) != 1   # 140 late
        fails += run(['--scenario', 'S23', '--ref-sample', '1100', os.path.join(d, 's.wav')]) != 1  # note before
        fails += run(['--scenario', 'S23', '--ref-file', os.path.join(d, 's.wav'), os.path.join(d, 's.wav')]) != 2
        clicks = tone([5000 + k * 5512 for k in range(7)], 200)
        notes = tone([5000 + k * 5512 + (k * 9) % 50 for k in range(7)], 1500)
        _write_wav(os.path.join(d, 'c.wav'), [clicks])
        _write_wav(os.path.join(d, 'n.wav'), [notes])
        fails += run(['--scenario', 'S13', '--ref-file', os.path.join(d, 'c.wav'), os.path.join(d, 'n.wav')]) != 0
        late = tone([5000 + k * 5512 + (90 if k == 3 else 0) for k in range(7)], 1500)
        _write_wav(os.path.join(d, 'l.wav'), [late])
        fails += run(['--scenario', 'S13', '--ref-file', os.path.join(d, 'c.wav'), os.path.join(d, 'l.wav')]) != 1
        fails += run(['--scenario', 'S13', '--ref-sample', '0', os.path.join(d, 'n.wav')]) != 2
        # S23 boundaries: delays 63 and 64 pass, 65 fails (the onset is at 1040)
        for ref, want in ((977, 0), (976, 0), (975, 1)):
            fails += run(['--scenario', 'S23', '--ref-sample', str(ref), os.path.join(d, 's.wav')]) != want
        # S13 boundaries: every note 64 samples before its click passes, 65 fails; an offset from a calibration pass
        for early, want in ((64, 0), (65, 1)):
            _write_wav(os.path.join(d, 'e.wav'), [tone([5000 + k * 5512 - early for k in range(7)], 1500)])
            fails += run(['--scenario', 'S13', '--ref-file', os.path.join(d, 'c.wav'), os.path.join(d, 'e.wav')]) != want
        _write_wav(os.path.join(d, 'o.wav'), [tone([5000 + k * 5512 + 210 for k in range(7)], 1500)])
        fails += run(['--scenario', 'S13', '--ref-file', os.path.join(d, 'c.wav'), os.path.join(d, 'o.wav')]) != 1
        fails += run(['--scenario', 'S13', '--ref-file', os.path.join(d, 'c.wav'), '--offset', '210',
                      os.path.join(d, 'o.wav')]) != 0
        # intervals: 1/16 at 120 BPM is 5512.5 samples; a step shifted by 70 or a missing step fails
        _write_wav(os.path.join(d, 'i.wav'), [tone([1000 + k * 5512 for k in range(7)], 1500)])
        fails += run(['--scenario', 'intervals', '--bpm', '120', os.path.join(d, 'i.wav')]) != 0
        _write_wav(os.path.join(d, 'j.wav'), [tone([1000 + k * 5512 + (70 if k == 3 else 0) for k in range(7)], 1500)])
        fails += run(['--scenario', 'intervals', '--bpm', '120', os.path.join(d, 'j.wav')]) != 1
        _write_wav(os.path.join(d, 'm.wav'), [tone([1000 + k * 5512 for k in range(7) if k != 4], 1500)])
        fails += run(['--scenario', 'intervals', '--step-samples', '5512.5', os.path.join(d, 'm.wav')]) != 1
        # intervals boundaries: one onset late by 64 passes (intervals +64 / -64), by 65 fails; early by 70 fails;
        # a doubled step (an extra onset half a step later) fails
        for shift, want in ((64, 0), (65, 1), (-70, 1)):
            _write_wav(os.path.join(d, 'b.wav'), [tone([1000 + k * 5512 + (shift if k == 3 else 0) for k in range(7)], 1500)])
            fails += run(['--scenario', 'intervals', '--step-samples', '5512', os.path.join(d, 'b.wav')]) != want
        _write_wav(os.path.join(d, 'x.wav'), [tone(sorted([1000 + k * 5512 for k in range(7)] + [1000 + 2 * 5512 + 2756]), 1500)])
        fails += run(['--scenario', 'intervals', '--step-samples', '5512', os.path.join(d, 'x.wav')]) != 1
        # --allow-one: one interval up to N may be off (the mode switch), two may not
        _write_wav(os.path.join(d, 'y.wav'), [tone([1000 + k * 5512 + (200 if k >= 3 else 0) for k in range(7)], 1500)])
        fails += run(['--scenario', 'intervals', '--step-samples', '5512', os.path.join(d, 'y.wav')]) != 1
        fails += run(['--scenario', 'intervals', '--step-samples', '5512', '--allow-one', '441', os.path.join(d, 'y.wav')]) != 0
        fails += run(['--scenario', 'intervals', '--step-samples', '5512', '--allow-one', '441', os.path.join(d, 'j.wav')]) != 1
        # --allow-one upper bound: the one interval off by exactly N passes, by N + 1 fails
        for late, want in ((441, 0), (442, 1)):
            _write_wav(os.path.join(d, 'z.wav'), [tone([1000 + k * 5512 + (late if k >= 3 else 0) for k in range(7)], 1500)])
            fails += run(['--scenario', 'intervals', '--step-samples', '5512', '--allow-one', '441',
                          os.path.join(d, 'z.wav')]) != want
        # 24-bit WAV (a computer recording)
        _write_wav24(os.path.join(d, 'w24.wav'), sig)
        s24, full24, _, _ = read_audio(os.path.join(d, 'w24.wav'))
        fails += not (full24 == float(1 << 23) and s24[1040] == sig[1040] * 256)
        fails += run(['--scenario', 'S23', '--ref-sample', '1000', os.path.join(d, 'w24.wav')]) != 0
    print('selftest: %s' % ('ok' if not fails else '%d FAILED' % fails))
    return 0 if not fails else 1


def parser():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('signal', nargs='?', help='exported tape track with the arranger notes (WAV or AIFF)')
    ap.add_argument('--scenario', choices=('S13', 'S23', 'S24', 'intervals'), help='selects the kind of reference')
    ap.add_argument('--ref-sample', type=int, help='S23 / S24: the tape record start, sample position in the file')
    ap.add_argument('--ref-file', help='S13: exported track with the MIDI clock source click')
    ap.add_argument('--channel', type=int, default=0, help='channel of the signal file (default 0)')
    ap.add_argument('--ref-channel', type=int, default=0, help='channel of the reference file (default 0)')
    ap.add_argument('--threshold', type=float, default=-45.0, help='onset level in dBFS (default -45)')
    ap.add_argument('--gap-ms', type=float, default=20.0, help='silence before an onset, ms (default 20)')
    ap.add_argument('--count', type=int, default=0, help='S13, intervals: only the first N onsets of the signal')
    ap.add_argument('--offset', type=int, default=0, help='S13: the calibration pass median delay (samples)')
    ap.add_argument('--step-samples', type=float, default=0.0, help='intervals: the step length in samples')
    ap.add_argument('--bpm', type=float, default=0.0, help='intervals: the tempo (instead of --step-samples)')
    ap.add_argument('--steps-per-beat', type=float, default=4.0, help='intervals: 4 = 1/16 (default), 2 = 1/8, ...')
    ap.add_argument('--allow-one', type=float, default=0.0,
                    help='intervals: one interval may be off by up to this many samples (A1: 441 = 10 ms)')
    ap.add_argument('--selftest', action='store_true', help='check the reader and the measurement on synthetic files')
    return ap


def main():
    ap = parser()
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if not a.signal or not a.scenario:
        ap.print_usage(sys.stderr)
        print('error: a signal file and --scenario are required', file=sys.stderr)
        return 2
    try:
        return measure(a)
    except (AudioError, OSError, struct.error) as e:
        print('error: %s' % e, file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
