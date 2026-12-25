#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""(Skiff 2.0) The sprites (Skipp's skipper), packed for src/ui_skipp.c ui_sprite (run by tools/build.py generate()).
Each is drawn here as rows of characters; a character of its keys is a pixel of that colour (the caller's cols[], in the
keys' order), a space nothing. In the header each is
    SPR_x[] = {w, h, bits, the pixels ...}
bits a pixel (1 to 4: as few as its keys need), the key's number (1..) or 0, MSB first, rows back to back, a byte
spare at the end (ui_sprite reads two at a time).
  gen_sprites.py OUT.h"""
import sys
from pathlib import Path

# name: (keys, rows): where it is drawn
SPRITES = {
    # (Skipp) ui_skipp.c: the skipper at the wheel, weathered and stern, looking out to the right, cut off at the waist: W cap and cuff, w its
    # shade, N band, peak and seams, G brass, S skin, s its shade, B beard, b its shade, C coat, c where it is lit, R scarf,
    # r its folds, M the wheel, m its shade, L the sunset on it
    "SKIPPER_HEAD": ("WwNGSsBbCcRrMmL", [        # apart: it nods, and his beard goes down behind the coat (ui_skipp.c)
        "         WWWWWWWWWWWW             ",
        "       WWWWWWWWWWWWWWWWWGW        ",
        "      WWWWWWWWWWWWWWWGGGGW        ",
        "    WWWWWWWWWWWWWWWwwGGGGW        ",
        "  WWWWWWWWWWWWWWWwwWWGGNGGW       ",
        "  WWWWWWWWWWWWwwwWWWWWGGGGN       ",
        " WWWWWWWWWwwwwWWWWWWWWGGGGN       ",
        " WWWWWWwwwWWWWWWWWWNNNGNNNN       ",
        "WWWWwwwWWWWWWWWNNNNNNNNNNNNNN     ",
        "wwwwwWWWWWWNNNNNNNNNNNNNNNccNNN   ",
        "wwwwwwWWNNNNGGNNNNNNCCNNNNNNcccN  ",
        " wwwNNNNNNNNGGNNCCCCNssNNNNNNNNccN",
        " wwwwNNNNNNNCCCCNssssssNNNNNNNNNNN",
        "     NNNCCCCNNsssssssSSbbbS       ",
        "     bCCNNSssssssSSSSbbSSSS       ",
        "     bNbbbSsssSSSSSSSSSNNSSS      ",
        "      bbbbSsssSSSSSSsSSSSSSSS     ",
        "      bbbbSsSssSSSSSSssSSSSSSS    ",
        "      bbbbSssBsSSSSSSSSSSSSSSSS   ",
        "      bbbbSssbBSSSSSSSSSSSSsSSS   ",
        "       bbbSssbBBSSSSSSSBSSSSssS   ",
        "       bbbSSSbBBBBBBBBBBBBBB      ",
        "       bbbbSSbBBBBBBBBBBBBBBBBB   ",
        "           SSbBBBBBBBBBbbbbbbBB   ",
        "            SbBBbBBBBBBBBrrBBBB   ",
        "            SbBBbBBBbBBBrBBBBBBB  ",
        "             BBBBbBBbBBBBbBBbBBB  ",
        "              BBBbBBBbBBBbBBbBBB  ",
        "              BBBbBBBbBBBbBBbBBB  ",
        "               BBBbBBbBBBbBbBBB   ",
        "               BBBbBBbBBBbBbBBB   ",
        "                BBBBBBbBBbBbBBB   ",
        "                BBBBBBbBBbBBBB    ",
        "                 BBBBBbBBbBBB     ",
        "                   BBBBBBBBBB     ",
        "                    BBBBBBBB      ",
    ]),
    "SKIPPER_BODY": ("WwNGSsBbCcRrMmL", [        # his coat, scarf and hand at the wheel; the head behind them, at (8, -22)
        "              R                                                     ",
        "              RRR                                                   ",
        "            ccRRRRR                                                 ",
        "          ccCcRrRRRR                                                ",
        "         c CCcRRrRRRR                                               ",
        "        cCCCCCcRRrRRRR                                              ",
        "       cCCCCCCccRRrRRR                                              ",
        "      cCCCCCCccccRRrRRR                           LL                ",
        "     cCCCCCCcccccRRRrRR                         LLSSS               ",
        "    cCCCCCCCCCccccRRRrRR                     WLLSSSSSSSM            ",
        "   cCCCCCCCCCCCccccRRRrR                   WWWSSSSsssssM            ",
        "   cCCCCCCCCCCCCCcccRRRrR                ccWWWSSSSSSSSSM            ",
        "  cCCCCCCCCCCCCCCCccccRrRRR            cccCCWWWSSSsssssm            ",
        "  cCCCCCCCCCCCCCCCCCcccccccR        cccCCCCCWWWSSSSSSSSm            ",
        "  cCCCCCCCCCCCCCcCCCCCCCCCCccccccccccCCCCCCCWWWSSSsssssm            ",
        " cCCCCCCCCCCCCCCCcCCCCCCCCCCCCCCCcCCCCCCCCCCWWWSSSSSSLLLLL          ",
        " cCCCCCCCCCCCCCCCCccCCCCCCCCCCCCCCCCCCCCCCCCCWWW  SMMMMMMMLL        ",
        "cCCCCCCCCCCCCCCCCCCCcCCCCCCcCCCCCCCCCCCCCCCCCW   MMMMmmmMMMML       ",
        "cCCCCCCCCCCCCCCCCCCCCcCCCCCCcCCCCCCCCCCCCCCNN   MMMmmmmmmmMMML  MLM ",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCcCCCCCCCCCCCNNMMm mMMmmmmmmmmmMML mMMM ",
        "CCCCCCCCCNNCCCCCCCCCCCCCCCCCCcCCCCCCCCCCN MMMmmMMMmm mMm mmMMMLmMMM ",
        "CCCCCCCCCCCNNNCCCCCCCCCCCCCCCCcCCCCCCCNN   mMmMMMmm  mMm  mmMMMLMm  ",
        "CCCCCCCCCCCCCCNNNNCCCCCCCCCCCCCCCCCCNN     mMmMMmm   mMm   mmMMLMm  ",
        "CCCCCCCCCCCCCCCCCCNNNCCCCCCCCNNNNNNN        mmMMm    mMm    mMMLm   ",
        "CCCCCCCCCCCCCCCCCCCCCNNNNNNNNCC             mMMmm    mMm    mmMML   ",
        "CCCCCCCCCCCCCCCCCCCCCCCCCNccCCCC           mMMMmm    mMm    mmMMML  ",
        "CCCCCCCCCCCCCCCCCCCCCCCCCNccCCCC           mMMmmmm   mMm   mmmmMML  ",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNcCCCCC         mmMMmmMm   mMm   mMmmMMLm ",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC         mmMMmmMmm  mMm  mmMmmMMLm ",
        "CCCCCCCCCCCCCCCCCCCCCCGGCCNCCCCCC         mmMMm mMmm mMm mmMm mMMLm ",
        "CCCCCCCCCCCCCCCCCCCCCCGGCCNCCCCCC         mmMmm mMmm mMm mmMm mmMmL ",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC        mmMMmm  mMmmmMmmmMm  mmMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC        mmMMm   mmMmmMmmMmm   mMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC        mmMMm    mMmmmmmMm    mMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC        mmMMm     mmmmmmm     mMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCGGCCNCCCCCC        mmMMm     mmmGmmm     mMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCGGCCNCCCCCC        mmMMm     mmGGGmm     mMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC        mmMMm     mmGGGmm     mMMLm",
        "CCCCCCCCCCCCCCCCCCCCCCCCCCNCCCCCC        mmMMm     mmGGGmm     mMMmm",
    ]),
}


def pack(keys, rows):
    w, h = len(rows[0]), len(rows)
    assert all(len(r) == w for r in rows) and w < 256 and h < 256
    bits = max(1, (len(keys)).bit_length())
    acc = n = 0
    out = bytearray([w, h, bits])
    for r in rows:
        for ch in r:
            assert ch == " " or ch in keys, ch
            acc = acc << bits | (keys.index(ch) + 1 if ch != " " else 0)
            n += bits
            while n >= 8:
                out.append(acc >> (n - 8) & 255)
                n -= 8
    if n:
        out.append(acc << (8 - n) & 255)
    out.append(0)                                        # (the spare byte)
    return out


def main():
    lines = ["/* generated by tools/gen_sprites.py: the sprites (src/ui_skipp.c ui_sprite) */", "#pragma once", ""]
    total = 0
    for name, (keys, rows) in SPRITES.items():
        b = pack(keys, rows)
        total += len(b)
        lines.append(f"static const uint8_t SPR_{name}[{len(b)}] = {{" + ", ".join(str(v) for v in b) + "};   /* "
                     f"{len(rows[0])} x {len(rows)}, keys {keys} */")
    Path(sys.argv[1]).write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"sprites: {len(SPRITES)}, {total} bytes")


if __name__ == "__main__":
    main()
