// SPDX-License-Identifier: GPL-3.0-only
// What the page decides without the screen or the cable: names, what a saved file is, and whether it may go back.
import { AppStatus, BOOT_AREA, FLASH_SIZE, appFilesStatus, appRead, appTable, packageImage, sha256Hex } from "./formats.js";
import { CHIP_KEY, FM1, analyse, planRestore } from "./unit.js";

/** An FM-1 by its identity: "FM-1_726", "Melodee FM-1_91061", "ota-FM-1_900" (the helper, m-bootloader). */
export const isFm1 = (identity) => /^(ota-)?(.* )?(FM-1|MiniFM)(\+VA)?_\d+$/.test(identity || "");

const pad = (n) => String(n).padStart(2, "0");
export const stamp = (d) => `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}-${pad(d.getHours())}${pad(d.getMinutes())}${pad(d.getSeconds())}`;

/** What to call the firmware: the name found in it, else what the unit answered before the helper started. */
export function firmwareName(analysis, identity) {
  const t = analysis.firmwareText;
  if (t && t !== "unknown" && t !== "none") return t;
  return identity && !identity.startsWith("ota-") ? identity : "unknown firmware";
}

export function fileName(analysis, identity, date) {
  const label = firmwareName(analysis, identity).replace(/[^A-Za-z0-9.+-]+/g, "-").replace(/^[.-]+|[.-]+$/g, "") || "unknown";
  const bad = analysis.appStatus === AppStatus.OK ? "" : "-DAMAGED";
  return `FM-1-image-${label}${bad}-${stamp(date)}.bin`;
}

/** Skipp and Skiff with their version, from the text they answer the editor ("FELUCCA Skipp v0.9.6", "FELUCCA v2.8"). */
export function skiffName(flash, key) {
  const app = appTable(flash, key).find((e) => e.name === "app.bin");
  if (!app || BOOT_AREA + app.addr + app.len > flash.length) return null;
  const text = new TextDecoder("latin1").decode(appRead(flash, BOOT_AREA, app.addr, app.len, key));
  const m = /FELUCCA (Skipp )?v(\d[\w.]*)/.exec(text);
  return m && (m[1] || text.includes("SKIFF CRASH")) ? `${m[1] ? "Skipp" : "Skiff"} ${m[2]}` : null;
}

/** The unit as planRestore() wants it. A unit cut off in the middle of a write has no firmware to tell the model by:
 * the helper itself then does (it answers ota-FM-1 only in the FM-1's build), unless the flash says SMK-37. */
export function session(flash, info, identity) {
  const analysis = analyse(flash, info.jedec, info.key);
  if (!analysis.board && !analysis.evidence.some((e) => e[0].key !== FM1.key) && /^ota-FM-1_/.test(identity || "")) analysis.board = FM1;
  const own = skiffName(flash, info.key);
  if (own) analysis.firmwareText = own;
  return { flash, analysis, key: info.key, unitId: info.unitId };
}

const V15 = "d9f43191", V16 = "8f5228c2";        // SHA-256 of the 16 KiB start-up part M-VAVE's versions carry
export async function startUpPart(flash) {
  const h = await sha256Hex(flash.slice(0, BOOT_AREA));
  return h.startsWith(V15) ? "V15" : h.startsWith(V16) ? "V16" : analyse(flash, null, CHIP_KEY).bootloaderKind === "open" ? "m-bootloader" : "another";
}

const refuse = (m) => Object.assign(new Error(m), { refused: true });

/** A saved file against the connected unit: the plan to write it, or a refusal in plain words. */
export async function planPutBack(unit, data) {
  if (data.length !== FLASH_SIZE) throw refuse("This is not an FM-1 image: an image is exactly 1 MB (1,048,576 bytes). Firmware packages (.fwsc) go through their own installer.");
  if (unit.analysis.board && unit.analysis.board.key !== FM1.key) throw refuse("The connected unit is not an FM-1.");
  if (appFilesStatus(data, unit.key) !== AppStatus.OK) throw refuse("The firmware in this file is damaged or missing, so it might not start. Nothing was written.");
  for (let i = 0; i < BOOT_AREA; i++) {
    if (data[i] === unit.flash[i]) continue;
    // the helper can't write the start-up part, and firmware on another one's may not start
    const [want, have] = [await startUpPart(data), await startUpPart(unit.flash)];
    const say = (v) => (v === "another" ? "a start-up part this page doesn't know" : v === "m-bootloader" ? "m-bootloader" : `M-VAVE ${v}'s start-up part`);
    throw refuse(`This file was saved from an FM-1 with ${say(want)}, and this one has ${say(have)}. This page can't change that part, and the firmware might not start on the other one. `
      + (/^V1/.test(want) ? `Install M-VAVE's ${want} with M-UPGRADE first, then put this file back.` : "M-Flasher on a computer can put the whole file back."));
  }
  return planRestore(unit, data, null);
}

/** The package the helper installs from: the flash up to the last sector that changes. */
export const imageOf = (plan) => packageImage(plan.target, Math.max(plan.size, BOOT_AREA + 0x1000));
