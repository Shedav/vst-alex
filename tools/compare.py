"""Compares a render with reference/Untitled2.mp3.

  python tools/compare.py render/out.wav [more.wav ...]
  python tools/compare.py --tune 300 [--midi part.mid]   # automatic knob search

Loudness is matched, so Output does not affect the score.
"""
import argparse, json, pathlib, random, subprocess, sys
import numpy as np, soundfile as sf
from scipy import signal

ROOT = pathlib.Path(__file__).resolve().parent.parent
BANDS = [47, 63, 94, 125, 180, 250, 355, 500, 710, 1000, 1400, 2000, 2800, 4000, 5600, 8000, 11300, 16000]
SIDE = [62, 125, 250, 500, 1000, 2000, 4000, 8000]


def features(path):
    x, sr = sf.read(path, always_2d=True)
    assert sr == 44100 and x.shape[1] == 2 and len(x) > 5.6 * sr, f"{path}: needs stereo 44.1 kHz, 5.6 s or longer"
    x = x[: int(5.7 * sr)]
    x = x / x[int(.22 * sr):int(5.5 * sr)].std()
    mid, side = x.mean(1), (x[:, 0] - x[:, 1]) / 2
    f, t, z = signal.spectrogram(mid, sr, nperseg=4096, noverlap=4096 - 441)
    z = z[:, (t > .25) & (t < 5.5)]
    bands = np.array([10 * np.log10(z[(f > c / 1.19) & (f < c * 1.19)].mean(0) + 1e-12) for c in BANDS])
    top = np.convolve(bands[10:15].mean(0), np.ones(3) / 3, "same")
    mean = lambda mask: 10 * np.log10((10 ** (bands[:, mask] / 10)).mean(1))

    f, m = signal.welch(mid, sr, nperseg=8192)
    _, s = signal.welch(side, sr, nperseg=8192)
    octave = lambda p, c: p[(f > c / 1.41) & (f < c * 1.41)].sum() + 1e-15
    g, p = signal.welch(mid, sr, nperseg=16384)
    p = p[(g > 2000) & (g < 8000)]
    p = p / np.convolve(p, np.ones(61) / 61, "same")
    body = mid[int(.22 * sr):int(5.5 * sr)]
    return dict(open=mean(top > np.percentile(top, 80)), closed=mean(top < np.percentile(top, 30)),
                side=np.array([10 * np.log10(octave(s, c) / octave(m, c)) for c in SIDE]),
                noise=np.exp(np.log(p).mean()) / p.mean(), crest=np.percentile(abs(body), 99.9) / body.std(),
                move=bands[:3].std(1))


def error(a, r):
    q = lambda k: np.mean(np.minimum(abs(a[k] - r[k]), 25) ** 1.5)
    return (q("open") + q("closed") + .5 * q("side") + 20 * abs(a["crest"] - r["crest"])
            + 60 * abs(a["noise"] - r["noise"]) + 2 * abs(a["move"] - r["move"]).sum())


def report(name, a, r):
    row = lambda v: " ".join(f"{x:6.0f}" for x in v)
    print(f"\n{name}   error {error(a, r):.1f} (lower = closer)")
    print("  Hz               ", row(BANDS))
    print("  filter open, dB  ", row(a["open"] - r["open"]))
    print("  filter closed, dB", row(a["closed"] - r["closed"]))
    print(f"  noisiness of the highs {a['noise']:.2f} (ref. {r['noise']:.2f}), peak/RMS {a['crest']:.2f} (ref. {r['crest']:.2f})")


def tune(ref, steps, midi):
    exe = next((p for p in (ROOT / "build/bin").glob("render*") if p.suffix in ("", ".exe")), None)
    if exe is None:
        sys.exit("Build the project first: build/bin/render is missing")
    ranges = dict(mix=(0, 1), unison=(4, 9), detune=(10, 40), drift=(0, 4), sub=(0, .5), cutoff=(60, 220), reso=(0, .9),
                  lfoAmt=(.5, 4), drive=(0, 1), air=(.2, 1), phaser=(0, 1), soft=(0, .4), width=(0, .6),
                  pitchAmt=(-12, 12), pitchTime=(50, 600))
    wav = ROOT / "render/tune.wav"

    def attempt(params):
        args = [f"{k}={v}" for k, v in params.items()] + ([f"midi={pathlib.Path(midi).resolve()}"] if midi else [])
        subprocess.run([exe, wav, *args], check=True)
        return error(features(wav), ref)

    best = dict(mix=.6, unison=7, detune=22, drift=1.2, sub=0, cutoff=118, reso=.34, lfoAmt=2.34, drive=.5, air=.67,
                phaser=.43, soft=.1, width=.15, pitchAmt=-3, pitchTime=300)
    score = attempt(best)
    print(f"start {score:.1f}")
    for i in range(steps):
        trial = dict(best)
        for k in random.sample(list(ranges), random.choice([1, 2, 3])):
            lo, hi = ranges[k]
            v = min(hi, max(lo, trial[k] + random.gauss(0, .35 * (1 - .9 * i / steps)) * (hi - lo)))
            trial[k] = round(v) if k == "unison" else round(v, 3)
        e = attempt(trial)
        if e < score:
            best, score = trial, e
            print(f"{i}: {score:.1f}", flush=True)
    attempt(best)
    print(json.dumps(best, indent=1))
    report("render/tune.wav", features(wav), ref)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("wav", nargs="*")
    ap.add_argument("--tune", type=int, metavar="N")
    ap.add_argument("--midi")
    a = ap.parse_args()
    if not a.wav and not a.tune:
        ap.error("give a WAV or --tune N")
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    ref = features(ROOT / "reference/Untitled2.mp3")
    for name in a.wav:
        report(name, features(name), ref)
    if a.tune:
        tune(ref, a.tune, a.midi)
