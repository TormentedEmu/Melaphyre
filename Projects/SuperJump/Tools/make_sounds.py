"""Synthesize the game's sound effects and its music loop into Assets/Audio (WAV, 16-bit mono).

    python Tools/make_sounds.py

The art kit has no audio, so every sound is built here from sine, square and triangle waves plus noise:
the classic "chiptune" toolbox. Change a number, run the script, and the editor re-imports the file.
Requires Python 3.10+ with numpy.
"""
import wave
from pathlib import Path

import numpy as np

RATE = 22050                                   # samples per second; plenty for bleeps and a small file
AUDIO = Path(__file__).resolve().parent.parent / "Assets" / "Audio"
random = np.random.default_rng(7)              # a fixed seed: the noise (and so each file) never changes


# ------------------------------------------------------------------------------------------ building blocks
def times(seconds):
    return np.arange(int(RATE * seconds)) / RATE


def sweep_phase(start_hz, end_hz, seconds, curve=1.0):
    """Phase of a tone gliding from start_hz to end_hz (curve > 1 glides late, < 1 early)."""
    progress = np.linspace(0, 1, int(RATE * seconds)) ** curve
    return 2 * np.pi * np.cumsum(start_hz + (end_hz - start_hz) * progress) / RATE


def sine(phase):
    return np.sin(phase)


def square(phase, duty=0.5):
    """A pulse wave: duty 0.5 is hollow, 0.25 is thinner and brighter."""
    return np.where((phase / (2 * np.pi)) % 1.0 < duty, 1.0, -1.0)


def triangle(phase):
    return 2 * np.abs(2 * ((phase / (2 * np.pi)) % 1.0) - 1) - 1


def envelope(count, attack=0.005, release=0.05, decay=0.0):
    """Fade in, optional exponential decay, fade out: without it every note starts and ends with a click."""
    shape = np.ones(count)
    if decay > 0:
        shape *= np.exp(-np.arange(count) / (RATE * decay))
    a, r = min(count, int(RATE * attack)), min(count, int(RATE * release))
    shape[:a] *= np.linspace(0, 1, a)
    shape[count - r:] *= np.linspace(1, 0, r)
    return shape


def note(midi):
    """MIDI note number -> frequency (69 is the A above middle C, 440 Hz; +12 is one octave up)."""
    return 440.0 * 2 ** ((midi - 69) / 12)


def tone(midi, seconds, wave_function=square, volume=0.5, decay=0.0, **options):
    phase = 2 * np.pi * note(midi) * times(seconds)
    return wave_function(phase, **options) * envelope(len(phase), decay=decay) * volume


def sequence(*parts):
    return np.concatenate(parts)


def save(name, samples, peak=0.85):
    """Normalize to a peak level and write a 16-bit mono WAV."""
    samples = samples / max(1e-9, np.max(np.abs(samples))) * peak
    AUDIO.mkdir(parents=True, exist_ok=True)
    with wave.open(str(AUDIO / f"{name}.wav"), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(RATE)
        file.writeframes((samples * 32767).astype("<i2").tobytes())
    print(f"{name}.wav  {len(samples) / RATE:.2f} s")


# ------------------------------------------------------------------------------------------ sound effects
def make_effects():
    # Jump: a quick upward glide.
    phase = sweep_phase(300, 760, 0.16, curve=0.7)
    save("jump", square(phase, 0.25) * envelope(len(phase), release=0.08), peak=0.5)

    # Land: a low thump plus a puff of noise.
    phase = sweep_phase(160, 55, 0.12)
    thump = sine(phase) * envelope(len(phase), decay=0.04)
    save("land", thump + 0.25 * random.uniform(-1, 1, len(phase)) * envelope(len(phase), decay=0.015), peak=0.5)

    # Coin: two bright notes, the second one ringing out.
    save("coin", sequence(tone(83, 0.07, volume=0.5), tone(88, 0.28, decay=0.09)), peak=0.55)

    # Gem: a rising sparkle of four notes.
    save("gem", sequence(*[tone(m, 0.07, triangle) for m in (79, 83, 86)], tone(91, 0.4, triangle, decay=0.12)), peak=0.7)

    # Hurt: a falling buzz.
    phase = sweep_phase(420, 90, 0.32, curve=0.6)
    save("hurt", square(phase, 0.5) * envelope(len(phase), release=0.1), peak=0.55)

    # Bounce pad: a spring, i.e. a rising tone whose pitch wobbles.
    seconds = 0.38
    wobble = 1 + 0.12 * np.sin(2 * np.pi * 22 * times(seconds)) * np.exp(-times(seconds) * 9)
    frequency = np.linspace(180, 620, int(RATE * seconds)) * wobble
    phase = 2 * np.pi * np.cumsum(frequency) / RATE
    save("bounce", triangle(phase) * envelope(len(phase), release=0.15), peak=0.75)

    # Checkpoint: three steps up a chord.
    save("checkpoint", sequence(tone(72, 0.09), tone(76, 0.09), tone(79, 0.3, decay=0.12)), peak=0.5)

    # Level complete: a small fanfare. Each chord is three tones added together.
    def chord(notes, seconds, decay=0.0):
        return sum(tone(m, seconds, square, 0.3, decay, duty=0.25) for m in notes)
    save("win", sequence(chord((72, 76, 79), 0.14), chord((72, 76, 79), 0.14), chord((74, 77, 81), 0.14),
                         chord((76, 79, 84), 0.9, decay=0.35)), peak=0.6)

    # Game over: three sad steps down.
    save("lose", sequence(tone(67, 0.22, triangle), tone(63, 0.22, triangle), tone(60, 0.7, triangle, decay=0.3)), peak=0.7)

    # Menu click: a very short blip.
    save("click", tone(84, 0.05, square, decay=0.02, duty=0.25), peak=0.4)


# ------------------------------------------------------------------------------------------ music loop
def make_music():
    """Sixteen bars of a cheerful four-chord tune that loops without a seam.

    Notes are added into a ring (index modulo the loop length), so the tail of the last note wraps around
    onto the start: the end of the file flows into its beginning.
    """
    beat = 60 / 132                                # seconds per beat at 132 beats per minute
    step = beat / 4                                # a sixteenth note
    bars = 16
    loop = np.zeros(int(RATE * beat * 4 * bars))

    def add(samples, at_seconds):
        index = (int(at_seconds * RATE) + np.arange(len(samples))) % len(loop)
        np.add.at(loop, index, samples)

    # C - G - A minor - F: (bass note, chord notes) per bar.
    chords = [(36, (60, 64, 67)), (43, (59, 62, 67)), (45, (60, 64, 69)), (41, (60, 65, 69))]
    # The tune, one list per bar: (step in the bar, MIDI note, length in steps). Bars 1-4 have no tune.
    melody = [
        [], [], [], [],
        [(0, 76, 2), (2, 79, 2), (4, 84, 4), (10, 81, 2), (12, 79, 4)],
        [(0, 74, 2), (2, 79, 2), (4, 83, 4), (10, 79, 2), (12, 74, 4)],
        [(0, 76, 2), (2, 81, 2), (4, 84, 6), (12, 81, 2), (14, 79, 2)],
        [(0, 77, 4), (4, 81, 4), (8, 79, 6)],
        [(0, 84, 2), (3, 84, 1), (4, 88, 4), (10, 86, 2), (12, 84, 4)],
        [(0, 83, 2), (3, 83, 1), (4, 86, 4), (10, 83, 2), (12, 79, 4)],
        [(0, 81, 2), (2, 84, 2), (4, 88, 6), (12, 86, 2), (14, 84, 2)],
        [(0, 81, 3), (4, 84, 3), (8, 86, 3), (12, 88, 3)],
        [(0, 76, 2), (2, 79, 2), (4, 84, 4), (10, 81, 2), (12, 79, 4)],
        [(0, 74, 2), (2, 79, 2), (4, 83, 4), (10, 79, 2), (12, 74, 4)],
        [(0, 76, 2), (2, 81, 2), (4, 84, 6), (12, 81, 2), (14, 79, 2)],
        [(0, 77, 4), (4, 79, 4), (8, 84, 8)],
    ]

    for bar in range(bars):
        start = bar * beat * 4
        bass, chord = chords[bar % 4]
        for eighth in range(8):
            # Bass: the root on every eighth note, jumping an octave on the off-beats.
            add(tone(bass + (12 if eighth % 2 else 0), step * 1.8, triangle, 0.42), start + eighth * step * 2)
        for sixteenth in range(16):
            # Arpeggio: the chord's notes one after another, quietly.
            add(tone(chord[sixteenth % 3] + 12, step * 0.9, square, 0.08, decay=0.05, duty=0.25), start + sixteenth * step)
            if sixteenth % 4 == 2:
                # Hi-hat: a tick of noise between the beats.
                tick = int(RATE * 0.03)
                add(random.uniform(-1, 1, tick) * envelope(tick, decay=0.008) * 0.10, start + sixteenth * step)
        for beat_index in range(4):
            if beat_index % 2 == 0:
                # Kick drum: a sine that drops in pitch very fast.
                phase = sweep_phase(150, 45, 0.12, curve=0.5)
                add(sine(phase) * envelope(len(phase), decay=0.05) * 0.5, start + beat_index * beat)
            else:
                # Snare: a burst of noise.
                burst = int(RATE * 0.11)
                add(random.uniform(-1, 1, burst) * envelope(burst, decay=0.03) * 0.2, start + beat_index * beat)
        for at_step, midi, length in melody[bar]:
            add(tone(midi, step * length * 0.95, square, 0.2, decay=0.35), start + at_step * step)

    save("music", loop, peak=0.6)


if __name__ == "__main__":
    make_effects()
    make_music()
