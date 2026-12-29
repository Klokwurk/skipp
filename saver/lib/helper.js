// SPDX-License-Identifier: MIT
// The helper this page starts on an FM-1: m-bootloader 3.1's RAM stage (tidelands/m-bootloader, docs/SPEC.md 11.7),
// as M-Flasher's web page carries it. sizedImage() is M-Unbricker's (web/lib/assets.js, MIT).
import { crc16, enc, parsePackage } from "./formats.js";

export const FILES = {
  "stage-fm1.fwsc": "b00d99269bc2e96a8b50b7e12ceb4cd559b8e6caec46c26d1f8a3f657bbaee07",
  "stage-fm1-listed.fwsc": "7a725a5972b0110bd041d25386a510c0d4a506ab647f86a2709bdbe9881393df",
};
const FLASH_LEN = 0x93000;     // flash.bin's size in the FM-1's packages: what Skiff 2.0.2 and later ask for (ota.c OTA_FL_LEN)

const u16 = (b, at) => b[at] | (b[at + 1] << 8);
const u32 = (b, at) => (b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (b[at + 3] << 24)) >>> 0;
const put16 = (b, at, v) => { b[at] = v & 0xff; b[at + 1] = (v >>> 8) & 0xff; };
const put32 = (b, at, v) => { for (let i = 0; i < 4; i++) b[at + i] = (v >>> (8 * i)) & 0xff; };

/** The listed package with its blank flash.bin listed at the FM-1's full size. Nothing reads or writes that flash.bin:
 * Skiff checks only its size for a loader with the FELUCCA-LOADER-1 mark, and the helper ignores it. */
export function sizedImage(listed) {
  const image = listed.image;
  const head = enc(image.subarray(0, 0x40), 0xffff);
  const count = u16(head, 8);
  const list = image.slice(0x40, 0x40 + 0x50 * count);
  let at = -1;
  for (let i = 0; i < count; i++) if (u16(enc(list.subarray(i * 0x50, i * 0x50 + 0x50), 0xffff), 0) === 0) at = i * 0x50;
  if (at < 0) throw new Error("the helper's package lists no flash.bin");
  const entry = enc(list.subarray(at, at + 0x50), 0xffff);
  const offset = u32(entry, 8);
  const out = new Uint8Array(offset + FLASH_LEN).fill(0xff);
  out.set(image.subarray(0, offset));
  put16(entry, 4, crc16(out.subarray(offset, offset + FLASH_LEN)));
  put32(entry, 12, FLASH_LEN);
  put32(entry, 16, FLASH_LEN);
  list.set(enc(entry, 0xffff), at);
  out.set(list, 0x40);
  put16(head, 2, crc16(list));
  put32(head, 4, out.length);
  put16(head, 0, crc16(head.subarray(2)));
  out.set(enc(head, 0xffff), 0);
  return out;
}

/** Which packages to offer a firmware, in order. A refusal changes nothing, so the next can follow. */
export const kindsFor = (identity) =>
  Number(/_(\d+)$/.exec(identity || "")?.[1]) >= 200 ? ["sized", "listed", "plain"] : ["plain", "listed", "sized"];

const hexOf = (b) => [...new Uint8Array(b)].map((x) => x.toString(16).padStart(2, "0")).join("");

export async function loadHelper(kind, get = async (f) => {
  const r = await fetch(new URL(`../assets/${f}`, import.meta.url), { cache: "no-cache" });
  if (!r.ok) throw new Error(`this page is missing ${f}`);
  return new Uint8Array(await r.arrayBuffer());
}) {
  const file = kind === "plain" ? "stage-fm1.fwsc" : "stage-fm1-listed.fwsc";
  const bytes = await get(file);
  if (hexOf(await crypto.subtle.digest("SHA-256", bytes)) !== FILES[file]) throw new Error("the helper on this page is damaged: reload the page. Nothing was sent");
  const pkg = parsePackage(bytes), ota = pkg.files["ota.bin"];
  return { image: kind === "sized" ? sizedImage(pkg) : pkg.image, end: ota.data.byteOffset - pkg.image.byteOffset + ota.data.length };
}
