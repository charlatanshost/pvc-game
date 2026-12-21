#!/usr/bin/env python3
"""Write the CC-BY credits for the MakeHuman asset packs into CREDITS.md (between its markers).

Reads every pack's index (third_party/makehuman_assets/packs/<pack>/packs/*.json, as fetched by
tools/get_makehuman.sh): each item's author, licence and source page. Lists every CC-BY item by
author, with its name and source. Run after fetching new packs.
"""
import glob
import json
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
PACKS = os.path.join(ROOT, "third_party", "makehuman_assets", "packs")
CREDITS = os.path.join(ROOT, "CREDITS.md")
BEGIN, END = "<!-- makehuman-ccby:begin -->", "<!-- makehuman-ccby:end -->"


def main():
    if not os.path.isdir(PACKS):
        sys.exit("no packs: run tools/get_makehuman.sh first")
    by_author = {}
    packs_cc0, packs_ccby = set(), set()
    for j in sorted(glob.glob(os.path.join(PACKS, "*", "packs", "*.json"))):
        pack = os.path.basename(os.path.dirname(os.path.dirname(j)))
        try:
            index = json.load(open(j, encoding="utf-8", errors="replace"))
        except ValueError as e:
            print(f"skipped {j}: {e}", file=sys.stderr)
            continue
        for name, it in index.items():
            if not isinstance(it, dict):
                continue
            lic = str(it.get("license", "")).upper().replace("-", "")
            if lic == "CCBY":
                packs_ccby.add(pack)
                author = str(it.get("author") or "unknown").strip()
                by_author.setdefault(author, []).append((pack, name, str(it.get("source") or "").strip()))
            elif lic == "CC0":
                packs_cc0.add(pack)
    lines = [BEGIN, ""]
    lines.append(f"CC-BY items in the asset packs, by author ({sum(len(v) for v in by_author.values())} items, "
                 f"{len(by_author)} authors). Each is used under Creative Commons Attribution 4.0 "
                 "(creativecommons.org/licenses/by/4.0), unchanged except fitted to the body and tinted.")
    lines.append("")
    for author in sorted(by_author, key=str.lower):
        items = sorted(by_author[author])
        lines.append(f"- **{author}**: " + "; ".join(
            f"{name} ({pack}{', ' + src if src else ''})" for pack, name, src in items))
    lines += ["", END]
    text = open(CREDITS, encoding="utf-8").read()
    if BEGIN in text and END in text:
        text = text[:text.index(BEGIN)] + "\n".join(lines) + text[text.index(END) + len(END):]
    else:
        text = text.rstrip("\n") + "\n\n" + "\n".join(lines) + "\n"
    open(CREDITS, "w", encoding="utf-8").write(text)
    print(f"CREDITS.md: {len(by_author)} CC-BY authors; packs with CC0 items {len(packs_cc0)}, with CC-BY items {len(packs_ccby)}")


if __name__ == "__main__":
    main()
