#!/usr/bin/env python3
"""
prepare_samples.py

Takes the folder that holds ALL your instrument folders (bassoon, flute, oboe, ...)
and builds the folder structure the NewProject plugin loads from:

    <dest>/bassoon/33.mp3
    <dest>/bass-clarinet/38.mp3
    <dest>/cor-anglais/52.mp3 ...

Files like  contrabassoon_A1_15_forte_normal.mp3  become  33.mp3  (the MIDI note number).
For every instrument it keeps ONE file per note, within the note range you ask for,
and creates the instrument's folder in <dest> if it doesn't exist yet.
Your original files are left alone unless you pass --move.

Note numbering: C4 = middle C = MIDI 60 (A4 = 69), the same as the plugin's UI.
The plugin's note sliders cover MIDI 24 (C1) to 96 (C7), so that is the default range.

Examples
--------
  # Every instrument folder inside the set, forte, default range
  python prepare_samples.py "C:\\Samples\\Philharmonia" "C:\\Users\\me\\SynthSamples"

  # Keep every 2nd note to cut memory use and load time
  python prepare_samples.py "C:\\Samples\\Philharmonia" "C:\\Users\\me\\SynthSamples" --step 2

  # Only some instruments, and a custom range for one of them
  python prepare_samples.py ./set ./out --only flute --only oboe --range flute=C5:C7

  # See what would happen without copying anything
  python prepare_samples.py ./set ./out --dry-run

(Windows tip: don't end a quoted path with a backslash, "C:\\folder\\" breaks the
quoting. Write "C:\\folder" instead.)
"""

import argparse
import re
import shutil
import sys
from collections import defaultdict
from pathlib import Path

AUDIO_EXTS = {".mp3", ".wav", ".aif", ".aiff", ".flac", ".ogg"}

SEMITONE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
NOTE_RE = re.compile(r"^([A-Ga-g])([sS#fFb]?)(-?\d+)$")   # A1, As1, C#4, Bb3, Bf3 ...
NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]

PLUGIN_LOW, PLUGIN_HIGH = 24, 96     # range of the plugin's note sliders

# With --duration auto, the longest available take for each note wins, in this order.
# (File names write 0.25 / 0.5 / 1 / 1.5 seconds as 025 / 05 / 1 / 15.)
DURATION_PREFERENCE = ["very-long", "long", "15", "1", "05", "025"]


# ------------------------------------------------------------------ notes
def note_to_midi(text):
    m = NOTE_RE.match(text.strip())
    if not m:
        raise ValueError(f"not a note name: {text!r}")
    letter, accidental, octave = m.groups()
    midi = 12 * (int(octave) + 1) + SEMITONE[letter.upper()]
    if accidental in ("s", "S", "#"):
        midi += 1
    elif accidental:                 # f, F or b = flat
        midi -= 1
    return midi


def midi_to_name(midi):
    return f"{NAMES[midi % 12]}{midi // 12 - 1}"


def parse_note_arg(text):
    text = text.strip()
    if re.fullmatch(r"-?\d+", text):
        return int(text)
    return note_to_midi(text)


# ------------------------------------------------------------------ files
def slugify(name):
    """'Bass Clarinet' -> 'bass-clarinet' (safe folder name, same on every OS)."""
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")


def audio_files(folder):
    return sorted(f for f in folder.iterdir() if f.is_file() and f.suffix.lower() in AUDIO_EXTS)


def parse_filename(path):
    """instrument_NOTE_duration_dynamic_articulation.ext -> dict, or None if it doesn't fit."""
    parts = path.stem.split("_")
    if len(parts) < 5:
        return None
    try:
        midi = note_to_midi(parts[1])
    except ValueError:
        return None                  # phrases, trills and the like
    return {
        "path": path,
        "midi": midi,
        "duration": parts[2],
        "dynamic": parts[3],
        "articulation": "_".join(parts[4:]),
    }


def find_instruments(source):
    """{slug: folder}. Every sub-folder that holds audio files is an instrument;
    if the source folder itself holds audio files, it counts as one instrument too."""
    found = {}
    if audio_files(source):
        found[slugify(source.resolve().name)] = source
    for sub in sorted(p for p in source.iterdir() if p.is_dir()):
        if audio_files(sub):
            found[slugify(sub.name)] = sub
    return found


# ------------------------------------------------------------------ selection
def pick_duration(candidates, wanted):
    if wanted != "auto":
        return [c for c in candidates if c["duration"] == wanted][:1]
    for token in DURATION_PREFERENCE:
        found = [c for c in candidates if c["duration"] == token]
        if found:
            return found[:1]
    return sorted(candidates, key=lambda c: c["duration"])[:1]


def select_notes(parsed, low, high, dynamic, articulation, duration, step):
    """Returns (kept, in_range). kept is empty if nothing matched."""
    in_range = [p for p in parsed if low <= p["midi"] <= high]
    matching = [p for p in in_range
                if p["dynamic"] == dynamic and p["articulation"] == articulation]

    by_note = defaultdict(list)
    for p in matching:
        by_note[p["midi"]].append(p)

    chosen = []
    for midi in sorted(by_note):
        chosen += pick_duration(by_note[midi], duration)

    if not chosen:
        return [], in_range

    # thin the list, always keeping the top note so the upper range is covered
    kept = chosen[::step]
    if kept[-1] is not chosen[-1]:
        kept.append(chosen[-1])
    return kept, in_range


def describe_options(files):
    print("      available:")
    print("        dynamics:     ", ", ".join(sorted({f["dynamic"] for f in files})))
    print("        articulations:", ", ".join(sorted({f["articulation"] for f in files})))
    print("        durations:    ", ", ".join(sorted({f["duration"] for f in files})))
    lo, hi = min(f["midi"] for f in files), max(f["midi"] for f in files)
    print(f"        note range:    {midi_to_name(lo)} ({lo}) to {midi_to_name(hi)} ({hi})")


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser(
        description="Turn a Philharmonia sample set into per-instrument MIDI-number folders for the plugin.")
    ap.add_argument("source", type=Path,
                    help="folder containing the instrument folders (bassoon, flute, ...)")
    ap.add_argument("dest", type=Path,
                    help="the folder JUCE loads from (the path in getSampleRoot()); "
                         "one sub-folder per instrument is created inside it")
    ap.add_argument("--low", default=str(PLUGIN_LOW),
                    help=f"lowest note for every instrument, e.g. C2 or 36 (default: {PLUGIN_LOW} = C1)")
    ap.add_argument("--high", default=str(PLUGIN_HIGH),
                    help=f"highest note for every instrument, e.g. C6 or 84 (default: {PLUGIN_HIGH} = C7)")
    ap.add_argument("--range", action="append", default=[], metavar="INSTRUMENT=LOW:HIGH",
                    help="override the range for one instrument, e.g. --range flute=C5:C7 "
                         "(repeat for more instruments)")
    ap.add_argument("--only", action="append", default=[], metavar="INSTRUMENT",
                    help="process only this instrument (repeat, or comma-separate, for several)")
    ap.add_argument("--dynamic", default="forte",
                    help="forte, fortissimo, mezzo-forte, piano ... (default: forte)")
    ap.add_argument("--articulation", default="normal",
                    help="the part after the dynamic, e.g. normal, arco-normal (default: normal)")
    ap.add_argument("--duration", default="auto",
                    help="auto (longest available), or a token like 1, 15, 05, 025, long (default: auto)")
    ap.add_argument("--step", type=int, default=1,
                    help="keep every Nth available note, e.g. 2 (default: 1 = keep all)")
    ap.add_argument("--move", action="store_true", help="move files instead of copying them")
    ap.add_argument("--clean", action="store_true",
                    help="first delete digit-named audio files in each instrument's destination folder")
    ap.add_argument("--dry-run", action="store_true", help="show what would happen, change nothing")
    ap.add_argument("-v", "--verbose", action="store_true", help="list every file, not just a summary per instrument")
    args = ap.parse_args()

    if not args.source.is_dir():
        sys.exit(f"Source folder not found: {args.source}")
    if args.step < 1:
        sys.exit("--step must be 1 or more")
    if args.dest.resolve() == args.source.resolve():
        sys.exit("The destination must be a different folder from the source.")

    try:
        low, high = parse_note_arg(args.low), parse_note_arg(args.high)
    except ValueError as e:
        sys.exit(str(e))
    if low > high:
        sys.exit("--low is higher than --high")

    overrides = {}
    for item in args.range:
        name, eq, rng = item.partition("=")
        lo_text, colon, hi_text = rng.partition(":")
        if not eq or not colon:
            sys.exit(f"--range needs the form INSTRUMENT=LOW:HIGH, got {item!r}")
        try:
            overrides[slugify(name)] = (parse_note_arg(lo_text), parse_note_arg(hi_text))
        except ValueError as e:
            sys.exit(str(e))

    # ---- find the instruments ----
    instruments = find_instruments(args.source)
    if not instruments:
        sys.exit("No instrument folders containing audio files were found in the source folder.")

    if args.only:
        wanted = {slugify(n) for item in args.only for n in item.split(",") if n.strip()}
        unknown = sorted(wanted - set(instruments))
        if unknown:
            sys.exit("Not found in the source folder: " + ", ".join(unknown)
                     + "\nAvailable: " + ", ".join(instruments))
        instruments = {k: v for k, v in instruments.items() if k in wanted}

    bad_overrides = sorted(set(overrides) - set(instruments))
    if bad_overrides:
        sys.exit("--range names an instrument that isn't being processed: " + ", ".join(bad_overrides)
                 + "\nAvailable: " + ", ".join(instruments))

    # ---- plan every instrument ----
    prefix = "DRY RUN - " if args.dry_run else ""
    print(f"{prefix}{len(instruments)} instrument(s), {args.dynamic}/{args.articulation}, "
          f"duration {args.duration}, step {args.step}\n")

    plans = {}        # slug -> kept files
    skipped = []      # slugs with nothing usable
    for slug, folder in instruments.items():
        parsed = [p for f in audio_files(folder) for p in [parse_filename(f)] if p]
        lo, hi = overrides.get(slug, (low, high))

        if not parsed:
            print(f"  {slug}: no files matching instrument_NOTE_duration_dynamic_articulation - skipped")
            skipped.append(slug)
            continue

        kept, in_range = select_notes(parsed, lo, hi, args.dynamic, args.articulation,
                                      args.duration, args.step)
        if not kept:
            print(f"  {slug}: nothing matched {midi_to_name(lo)}-{midi_to_name(hi)} "
                  f"with those settings - skipped")
            describe_options(in_range or parsed)
            skipped.append(slug)
            continue

        plans[slug] = kept
        durations = ",".join(sorted({c["duration"] for c in kept}))
        print(f"  {slug:16s} {len(kept):3d} files   {midi_to_name(kept[0]['midi'])} to "
              f"{midi_to_name(kept[-1]['midi'])}   (durations used: {durations})")

        if args.verbose:
            for c in kept:
                print(f"      {c['path'].name:58s} -> {slug}/{c['midi']}{c['path'].suffix.lower()}")

    if not plans:
        print("\nNothing to do.")
        sys.exit(1)

    # ---- do it ----
    if not args.dry_run:
        for slug, kept in plans.items():
            out_dir = args.dest / slug
            out_dir.mkdir(parents=True, exist_ok=True)

            targets = {out_dir / f"{c['midi']}{c['path'].suffix.lower()}" for c in kept}
            existing = [f for f in out_dir.iterdir()
                        if f.is_file() and f.stem.isdigit() and f.suffix.lower() in AUDIO_EXTS]
            stale = [f for f in existing if f not in targets]

            if args.clean:
                for f in stale:
                    f.unlink()
            elif stale:
                print(f"\nNote: {slug}/ already had {len(stale)} other numbered file(s) that the plugin "
                      "will also load. Use --clean to remove them first.")

            for c in kept:
                target = out_dir / f"{c['midi']}{c['path'].suffix.lower()}"
                (shutil.move if args.move else shutil.copy2)(c["path"], target)

    total = sum(len(k) for k in plans.values())
    print(f"\n{prefix}{'Would write' if args.dry_run else 'Wrote'} {total} file(s) into {args.dest}")
    if skipped:
        print("Skipped: " + ", ".join(skipped) + "  (see the messages above)")

    # ---- what to add to the plugin ----
    print("\nAdd these rows to voicingTable in PluginProcessor.cpp, and raise numVoicings in "
          "PluginProcessor.h by " + str(len(plans)) + ":\n")
    for slug in plans:
        display = slug.replace("-", " ").title()
        print(f'        {{ "{display}", "{slug}" }},')
    print("\nThe folder name (second column) must match the folder created in the destination exactly.")


if __name__ == "__main__":
    main()
