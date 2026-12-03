#!/usr/bin/env python3
"""Pack Adventure Kid Waveforms (CC0) into akwf.pcm and akwf_names.c.

Each cycle is 600 mono samples. Stereo files keep the left channel.
Choir (human voice) and the string cycles are ordered first.
"""

import os
import struct
import sys
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = sys.argv[1] if len(sys.argv) > 1 else "/tmp/AKWF-FREE/AKWF--Teensy"

LABELS = {
    "hvoice": "choir",
    "stringbox": "string",
    "violin": "violin",
    "cello": "cello",
    "aguitar": "guitar",
    "altosax": "alto sax",
    "birds": "birds",
    "bitreduced": "crushed",
    "bw_blended": "blend",
    "bw_perfectwaves": "pure",
    "bw_saw": "saw",
    "bw_sawbright": "bright saw",
    "bw_sawgap": "gap saw",
    "bw_sawrounded": "soft saw",
    "bw_sin": "sine wave",
    "bw_squ": "square wave",
    "bw_squrounded": "soft square",
    "bw_tri": "triangle",
    "c604": "c64",
    "clarinett": "clarinet",
    "clavinet": "clav",
    "dbass": "upright",
    "distorted": "distort",
    "ebass": "bass",
    "eguitar": "e guitar",
    "eorgan": "organ",
    "epiano": "e piano",
    "flute": "flute",
    "fmsynth": "fm",
    "granular": "grain",
    "hdrawn": "drawn",
    "linear": "linear",
    "oboe": "oboe",
    "oscchip": "chip",
    "overtone": "overtone",
    "piano": "piano",
    "pluckalgo": "pluck",
    "raw": "raw",
    "sinharm": "harmonic",
    "snippets": "snippet",
    "stereo": "stereo",
    "symetric": "symmetric",
    "theremin": "theremin",
    "vgame": "game",
    "vgamebasic": "game basic",
}


def rank(base):
    if base == "hvoice":
        return 0
    if base == "stringbox":
        return 1
    if base == "violin":
        return 2
    if base == "cello":
        return 3
    if base.isdigit():
        return 5
    return 4


def label_of(base, n):
    if base.isdigit():
        return "bank %d %d" % (int(base), n)
    word = LABELS.get(base, base.replace("_", " "))
    return "%s %d" % (word, n)


def read_cycle(path):
    w = wave.open(path, "rb")
    try:
        ch = w.getnchannels()
        sw = w.getsampwidth()
        n = w.getnframes()
        if sw != 2 or n != 600 or ch < 1 or ch > 2:
            return None
        raw = w.readframes(n)
    finally:
        w.close()
    vals = struct.unpack("<%dh" % (n * ch), raw)
    if ch == 1:
        return vals
    return vals[0::ch]


def main():
    groups = {}
    for folder in os.listdir(SRC):
        path = os.path.join(SRC, folder)
        if not os.path.isdir(path) or not folder.startswith("AKWF_"):
            continue
        base = folder[5:]
        files = sorted(f for f in os.listdir(path) if f.endswith(".wav"))
        cycles = []
        for name in files:
            pcm = read_cycle(os.path.join(path, name))
            if pcm is not None:
                cycles.append(pcm)
        if cycles:
            groups[base] = cycles

    order = sorted(groups, key=lambda b: (rank(b), b))
    names = []
    pcm = bytearray()
    for base in order:
        for i, cycle in enumerate(groups[base], 1):
            names.append(label_of(base, i))
            pcm.extend(struct.pack("<%dh" % len(cycle), *cycle))

    pcm_path = os.path.join(ROOT, "akwf.pcm")
    with open(pcm_path, "wb") as f:
        f.write(pcm)

    asm_path = os.path.join(ROOT, "akwf_pcm.s")
    with open(asm_path, "w") as f:
        f.write("/* Adventure Kid Waveforms, Kristoffer Ekstrand, CC0. */\n")
        f.write(".section __DATA,__const\n")
        f.write(".globl _mia_wt_pcm\n")
        f.write(".align 4\n")
        f.write("_mia_wt_pcm:\n")
        f.write('.incbin "akwf.pcm"\n')

    c_path = os.path.join(ROOT, "akwf_names.c")
    with open(c_path, "w") as f:
        f.write("/* Adventure Kid Waveforms, Kristoffer Ekstrand, CC0.\n")
        f.write("   Choir and string cycles are first. Packed by tools/pack_akwf.py. */\n")
        f.write('#include "engine.h"\n\n')
        f.write("extern const short mia_wt_pcm[];\n\n")
        f.write("static const char *const kWtName[] = {\n")
        for name in names:
            f.write('    "%s",\n' % name)
        f.write("};\n\n")
        f.write("int mia_wt_count(void)\n{\n    return %d;\n}\n\n" % len(names))
        f.write("const char *mia_wt_name(int index)\n{\n")
        f.write("    if (index < 0 || index >= %d)\n" % len(names))
        f.write("        index = 0;\n")
        f.write("    return kWtName[index];\n}\n\n")
        f.write("const short *mia_wt_samples(int index)\n{\n")
        f.write("    if (index < 0 || index >= %d)\n" % len(names))
        f.write("        index = 0;\n")
        f.write("    return mia_wt_pcm + index * MIA_WT_LEN;\n}\n")

    print("cycles", len(names), "bytes", len(pcm))


if __name__ == "__main__":
    main()
