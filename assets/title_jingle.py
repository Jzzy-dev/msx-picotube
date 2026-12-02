# PicoTube's title jingle (2 s): a bright C major pluck up, a "ting" at the blink, a
# sparkle with the smile, a short chord; out with the picture
import numpy as np, wave, sys
sr = 44100; T = 2.08; t = np.arange(int(sr * T)) / sr
hz = lambda n: 440 * 2 ** ((n - 69) / 12)
def note(f, t0, dur, amp, decay=4.0, harm=(1, .45, .2)):
    y = np.zeros_like(t); m = (t >= t0) & (t < t0 + dur); tt = t[m] - t0
    env = np.minimum(tt / 0.004, 1) * np.exp(-decay * tt)
    for k, h in enumerate(harm): y[m] += h * np.sin(2 * np.pi * f * (k + 1) * tt) * env
    return amp * y
out = np.zeros_like(t)
for i, n in enumerate((60, 64, 67, 72)):                 # the pluck up
    out += note(hz(n), 0.02 + i * 0.07, 0.9, 0.16, 5)
out += note(hz(48), 0.02, 1.2, 0.22, 2.5, (1, .3))       # (its bass)
out += note(hz(91), 0.60, 0.8, 0.14, 5, (1, .25))        # the blink: ting
out += note(hz(96), 0.64, 0.6, 0.08, 6, (1,))
for i, n in enumerate((76, 79, 84, 88)):                 # the smile: a sparkle up
    out += note(hz(n), 0.90 + i * 0.05, 0.8, 0.10, 5, (1, .3))
for n in (60, 64, 67, 72, 76):                           # the chord
    out += note(hz(n), 1.15, 0.95, 0.07, 2.2, (1, .5, .25))
out += note(hz(36), 1.15, 0.95, 0.20, 2.0, (1, .4))
out *= np.clip((T - t) / 0.3, 0, 1)
out = np.tanh(out * 1.5) * 0.85
st = np.stack([out, np.roll(out, 220)], 1)
w = wave.open(sys.argv[1] if len(sys.argv) > 1 else 'jingle.wav', 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
w.writeframes((st * 32767).astype(np.int16).tobytes()); w.close()
