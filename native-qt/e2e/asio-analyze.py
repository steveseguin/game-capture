"""Check both decoded Chrome streams against the independent ASIO reference."""
import json
import re
import sys
from pathlib import Path

import numpy as np
from scipy.io.wavfile import write
from scipy.signal import butter, hilbert, sosfilt

root = Path(sys.argv[1])
route = [int(s) for s in sys.argv[2].split(',')]
seconds = int(sys.argv[3])
tones = np.array([300, 500, 700, 90, 1100, 1300, 1700, 1900])
direct = np.zeros((6, len(tones)))
for slot, source in enumerate(route):
    if source:
        direct[slot, source - 1] = 1
stereo = np.array([[1, 0, .7071, .5, .7071, 0], [0, 1, .7071, .5, 0, .7071]]) @ direct
errors = []
report = {'route': route, 'seconds': seconds, 'errors': errors}


def check(ok, reason):
    if not ok:
        errors.append(reason)


def analyze(label, expected):
    meta = json.loads((root / (label + '.json')).read_text())
    channels = len(expected)
    pcm = np.fromfile(root / (label + '.f32'), dtype='<f4').reshape(-1, channels)
    assert np.isfinite(pcm).all()
    assert len(pcm) * channels == meta['length']
    check(abs(len(pcm) / 48000 - seconds) < .2, label + ' duration')
    before, after = [next(r for r in meta[key] if r['kind'] == 'audio') for key in ('before', 'after')]
    counters = {k: after[k] - before[k] for k in (
        'packetsReceived', 'packetsLost', 'concealedSamples', 'removedSamplesForAcceleration',
        'insertedSamplesForDeceleration') if k in before and k in after}
    check(counters['packetsLost'] == 0, label + ' packet loss')
    check(counters.get('concealedSamples') == 0, label + ' concealed samples')
    check(counters['packetsReceived'] > seconds * 45, label + ' insufficient packets')
    result = report[label] = {'stats': counters, 'channels': []}
    # A 100 ms FFT places every reference tone on a distinct bin.
    # Each reference dip spans 20 ten-millisecond energy windows.
    markers = []
    times = np.asarray(meta['frames'])
    for ch, gains in enumerate(expected):
        name = '%s-%d' % (label, ch + 1)
        x = pcm[:, ch].copy()
        write(root / (name + '.wav'), 48000, (np.clip(x, -1, 1) * 32767).astype('<i2'))
        peak = float(np.max(abs(x)))
        row = {'peak': peak}
        result['channels'].append(row)
        if not gains.any():
            check(peak < .0005, name + ' mute leakage')
            continue
        check(.001 < peak < .99, name + ' silence or clipping')
        if peak < .001:
            continue
        spectrum = abs(np.fft.rfft(x[:len(x)//4800*4800].reshape(-1, 4800), axis=1))
        amplitudes = np.median(spectrum[:, tones // 10], axis=0) / 2400
        scale = np.max(amplitudes) / np.max(gains)
        check(scale > .001 and np.max(abs(amplitudes / scale - gains)) < .08, name + ' routing/gain')
        rms = np.mean(x[:len(x)//480*480].reshape(-1, 480)**2, axis=1)**.5
        median = np.median(rms)
        check(median > .0005 and np.min(rms) > .1 * median, name + ' dropout')
        # Reference tones end at 1.9 kHz. Look for broadband transients above
        # 6 kHz, discarding only the high-pass filter startup transient.
        residual = sosfilt(butter(6, 6000, 'highpass', fs=48000, output='sos'), x)[96:]
        impulse = float(np.max(abs(residual)))
        check(impulse < .10 * median, name + ' possible click')
        dips = np.flatnonzero(np.diff((rms < .6 * median).astype(int)) == 1) + 1
        dips = dips[(dips > 2) & (dips < len(rms) - 3)]
        check(len(dips) >= seconds // 2 - 1, name + ' missing markers')
        if len(dips) > 1:
            check(np.max(abs(np.diff(dips) - 200)) <= 2, name + ' marker interval')
            markers.append(dips)
        row.update(amplitudes=amplitudes.round(6).tolist(), rms=float(median),
                   min10ms=float(np.min(rms)), maxHighPass=impulse, maxHighPassSample=int(np.argmax(abs(residual))) + 96,
                   markers=len(dips))
    check(bool(markers), label + ' no reference signal')
    if not markers:
        return
    ref = markers[0]
    skew = max(min(abs(m - i)) for m in markers for i in ref)
    check(skew <= 1, label + ' channel skew')
    if label == 'six':
        # Resolve the falling edge inside each coarse RMS window. Each active
        # direct slot has just one carrier, unlike the stereo downmix.
        spread = []
        active = expected.any(axis=1)
        for i in ref[(ref > 6) & (ref < len(pcm)//480 - 6)]:
            envelope = abs(hilbert(pcm[(i-6)*480:(i+6)*480, active], axis=0))
            edges = []
            for amplitude in envelope.T:
                smooth = np.convolve(amplitude, np.ones(240)/240, mode='valid')
                crossings = np.flatnonzero(smooth[2000:] < .625 * np.median(amplitude[650:1800]))
                if len(crossings):
                    edges.append(crossings[0])
            if len(edges) == active.sum():
                spread.append(float(np.ptp(edges) / 48))
            else:
                check(False, 'undetected channel edge')
        check(bool(spread) and max(spread) <= 2, 'channel envelope skew')
        result['maxEnvelopeSkewMs'] = round(max(spread), 3) if spread else None
    # Pair each flash with a unique dip on the same receiver clock. Ignore
    # partial markers at the beginning and end of the observation only.
    audio = np.interp(ref * 480, times[:, 0], times[:, 1])
    video = np.array(meta['flashes'])
    offsets = []
    for t in audio:
        if times[0, 1] + 250 < t < times[-1, 1] - 250:
            pairs = video[abs(video - t) < 250]
            check(len(pairs) == 1, label + ' missing or duplicate flash')
            if len(pairs) == 1:
                offsets.append(pairs[0] - t)
    check(len(offsets) >= seconds // 2 - 2, label + ' insufficient A/V pairs')
    check(len(video) <= len(audio) + 1, label + ' unexpected flashes')
    if offsets:
        drift = float(np.median(offsets[-3:]) - np.median(offsets[:3]))
        result.update(pairs=len(offsets), maxRmsWindowSkewMs=int(skew * 10),
                      quarterMediansMs=[round(float(np.median(part)), 2)
                                        for part in np.array_split(offsets, min(4, len(offsets)))],
                      videoMinusAudioMs=np.percentile(offsets, [0, 50, 100]).round(2).tolist(),
                      changeMs=round(drift, 2))
        check(max(abs(np.array(offsets))) < 150 and abs(drift) < 80, label + ' A/V offset or drift')
    print(label, {k: v for k, v in result.items() if k != 'channels'})


source = (root / 'source.log').read_text()
check(not re.search(r'source xruns [1-9]', source), 'source reported underrun')
analyze('six', direct)
analyze('stereo', stereo)
(root / 'quality.json').write_text(json.dumps(report, indent=2))
if errors:
    sys.exit(', '.join(errors))
