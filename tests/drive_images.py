#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Drive images for tests/drive_file_test.c, made by dosfstools and mtools (not by this repository's own idea of FAT):
the same files on FAT32 and FAT16, bare, behind an MBR and behind a GPT whose first partition is an EFI one; and an exFAT
boot sector alone. drive_images.py OUTDIR [BREAK.wav FUNK.wav]"""
import math, os, struct, subprocess, sys, shutil

out = sys.argv[1]
src = os.path.join(out, "drive_src")
shutil.rmtree(src, ignore_errors=True)
for d in ("LOOPS/Deep Folder", "Many"):
    os.makedirs(os.path.join(src, d))


def wav(name, rate, ch, bits, secs, hz=441.0, real=False, ext=False, junk=False, cut_len=False, odd=False):
    n = int(rate * secs)
    b = bytearray()
    for i in range(n):
        v = 0.5 * math.sin(2 * math.pi * hz * i / rate)
        for c in range(ch):
            if real:
                b += struct.pack("<f", v)
            elif bits == 8:
                b.append(int(round(v * 127)) + 128)
            else:
                b += int(round(v * (2 ** (bits - 1) - 1))).to_bytes(bits // 8, "little", signed=True)
    tag = 3 if real else 1
    al = ch * bits // 8
    fmt = struct.pack("<HHIIHH", 0xFFFE if ext else tag, ch, rate, rate * al, al, bits)
    if ext:
        fmt += struct.pack("<HHI", 22, bits, 0) + struct.pack("<H", tag) + bytes.fromhex("000000001000800000aa00389b71")
    body = b"fmt " + struct.pack("<I", len(fmt)) + fmt
    if junk:                                            # an odd-sized chunk before the data, as DAWs write
        body = b"JUNK" + struct.pack("<I", 1001) + bytes(1002) + body + b"LIST" + struct.pack("<I", 5) + b"abcde\0"
    body += b"data" + struct.pack("<I", 0 if cut_len else len(b)) + bytes(b)
    with open(os.path.join(src, name), "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 4 + len(body)) + b"WAVE" + body)


wav("KICK.WAV", 44100, 1, 16, 0.5)
wav("A long name, with spaces and ends.wav", 48000, 2, 24, 0.5, ext=True, junk=True)
wav("float96.wav", 96000, 2, 32, 0.5, real=True)
wav("eight.wav", 8000, 1, 8, 0.5)
wav("up16k.wav", 16000, 1, 16, 0.5)
wav("odd rate.wav", 37799, 1, 16, 0.5)
wav("nolength.wav", 44100, 2, 16, 0.5, cut_len=True)
wav("minute.wav", 11025, 1, 16, 60.0)
wav("tiny.wav", 44100, 1, 16, 0.0001)
open(os.path.join(src, "bad.wav"), "wb").write(b"not a wav at all" * 40)
open(os.path.join(src, "empty.wav"), "wb").close()
open(os.path.join(src, "readme.txt"), "w").write("no")
open(os.path.join(src, "._KICK.WAV"), "wb").write(b"mac")
mp3 = bytearray(open(os.path.join(src, "KICK.WAV"), "rb").read())
mp3[20] = 0x55
open(os.path.join(src, "mp3 inside.wav"), "wb").write(mp3)
for i in range(850):
    open(os.path.join(src, "Many", "Hit number %03d.wav" % (849 - i)), "wb").write(b"RIFF")
wav("LOOPS/Deep Folder/deep.wav", 22050, 1, 16, 0.5)
for f in sys.argv[2:]:
    shutil.copy(f, os.path.join(src, "LOOPS"))


def run(*a):
    subprocess.run(a, check=True, stdout=subprocess.DEVNULL)


def volume(name, mb, bits, spc):
    p = os.path.join(out, name)
    with open(p, "wb") as f:
        f.truncate(mb << 20)
    run("mkfs.fat", "-F", str(bits), "-s", str(spc), "-n", "SOUNDS", p)
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    subprocess.run(["mcopy", "-s", "-i", p] + [os.path.join(src, x) for x in sorted(os.listdir(src))] + ["::"],
                   check=True, env=env)
    return p


def sector(*parts):
    b = bytearray(512)
    for at, x in parts:
        b[at:at + len(x)] = x
    return bytes(b)


def lay(name, blocks):
    with open(os.path.join(out, name), "wb") as f:
        for lba, data in blocks:
            f.seek(lba * 512)
            f.write(data)


f32 = volume("drive_fat32.img", 80, 32, 1)
f16 = volume("drive_fat16.img", 40, 16, 4)
vol = open(f32, "rb").read()
boot = (510, b"\x55\xaa")
lay("drive_mbr.img", [(0, sector((446, struct.pack("<B3sB3sII", 0x80, b"\0\0\0", 0x0C, b"\0\0\0", 2048, len(vol) // 512)), boot)),
                      (2048, vol)])
efi = bytes.fromhex("28732ac11ff8d211ba4b00a0c93ec93b")
basic = bytes.fromhex("a2a0d0ebe5b9334487c068b6b72699c7")
ent = lambda guid, a, n: guid + bytes(16) + struct.pack("<QQQ", a, a + n - 1, 0) + bytes(72)
hdr = b"EFI PART" + struct.pack("<IIIIQQQQ16sQIII", 0x10000, 92, 0, 0, 1, 0, 34, 0, bytes(16), 2, 128, 128, 0)
small = open(f16, "rb").read()                          # (a mountable volume there: it must not be the one listed)
lay("drive_gpt.img", [(0, sector((446, struct.pack("<B3sB3sII", 0, b"\0\0\0", 0xEE, b"\0\0\0", 1, 0xFFFFFFFF)), boot)),
                      (1, sector((0, hdr))), (2, sector((0, ent(efi, 40, len(small) // 512)), (128, ent(basic, 90000, len(vol) // 512)))),
                      (40, small), (90000, vol)])
lay("drive_exfat.img", [(0, sector((0, b"\xeb\x76\x90EXFAT   "), boot)), (4000, sector())])
lay("drive_blank.img", [(0, sector()), (4000, sector())])
