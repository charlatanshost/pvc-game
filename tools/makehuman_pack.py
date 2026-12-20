#!/usr/bin/env python3
"""Pack MakeHuman's hm08 assets (CC0) into one binary file for the game (human.hpp).

Reads third_party/makehuman2/data (see tools/get_makehuman.sh): the base mesh, every
.target, the macro blend rules (macro.json), the default skeleton and its weights, and
writes third_party/makehuman2/hm08.pvch. Only MakeHuman's data is used, none of its code.

Units: metres (MakeHuman's are decimetres), y up, the face toward +z, feet on y = 0.
"""
import json, os, struct, sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party", "makehuman2")
DATA = os.path.join(ROOT, "data")
OUT = os.path.join(ROOT, "hm08.pvch")
S = 0.1  # decimetres -> metres

# parts (Tri::mat in human.hpp): what each face is
PART_SKIN, PART_EYE_L, PART_EYE_R, PART_TEETH, PART_TONGUE = 0, 1, 2, 3, 4
GROUP_PART = {"body": PART_SKIN, "helper-l-eye": PART_EYE_L, "helper-r-eye": PART_EYE_R,
              "helper-upper-teeth": PART_TEETH, "helper-lower-teeth": PART_TEETH, "helper-tongue": PART_TONGUE}

# components of the macro blends, in this order in the file (human.hpp kHumanComp*)
COMPS = ["phenotype", "gender", "age", "muscle", "weight", "proportion", "height", "cupsize", "firmness"]


def read_obj(path):
    v, vt, faces, g = [], [], [], None
    for line in open(path):
        if line.startswith("v "):
            v.append([float(x) for x in line.split()[1:4]])
        elif line.startswith("vt "):
            vt.append([float(x) for x in line.split()[1:3]])
        elif line.startswith("g "):
            g = line.split()[1]
        elif line.startswith("f "):
            ids = [t.split("/") for t in line.split()[1:]]
            faces.append((g, [int(a[0]) - 1 for a in ids], [int(a[1]) - 1 if len(a) > 1 and a[1] else -1 for a in ids]))
    return v, vt, faces


def read_target(path):
    out = []
    for line in open(path):
        if line[0] in "#\n":
            continue
        p = line.split()
        out.append((int(p[0]), float(p[1]) * S, float(p[2]) * S, float(p[3]) * S))
    return out


def main():
    base = os.path.join(DATA, "base", "hm08")
    v, vt, faces = read_obj(os.path.join(base, "base.obj"))
    nv = len(v)
    body = [f for f in faces if f[0] == "body"]
    ground = min(v[i][1] for f in body for i in f[1])
    pos = [(x * S, (y - ground) * S, z * S) for x, y, z in v]

    keep = [f for f in faces if f[0] in GROUP_PART]

    # targets: every .target under target/hm08, by its path without the extension
    tdir = os.path.join(DATA, "target", "hm08")
    names = []
    for dp, _, fs in os.walk(tdir):
        for f in fs:
            if f.endswith(".target"):
                names.append(os.path.relpath(os.path.join(dp, f), tdir)[:-7])
    names.sort()
    tindex = {n: i for i, n in enumerate(names)}

    # macro blends: each entry is (component value per component, target)
    macro = json.load(open(os.path.join(tdir, "macro.json")))
    comps = macro["components"]
    entries = []
    for md in macro["macrodef"]:
        cnames = md["comp"]
        for t in md["targets"]:
            toks = t["name"].split("-")
            assert len(toks) == len(cnames), t
            vals = []
            for c, tok in zip(cnames, toks):
                vals.append((COMPS.index(c), comps[c]["values"].index(tok)))
            if t["t"] is None:
                continue
            tn = md["folder"] + "/" + t["t"]
            entries.append((vals, tindex[tn]))

    # skeleton: joints are the means of helper cubes (vertex lists); bones by name
    sk = json.load(open(os.path.join(DATA, "rigs", "hm08", "default.mhskel")))
    jnames = list(sk["joints"].keys())
    jidx = {n: i for i, n in enumerate(jnames)}
    bnames = list(sk["bones"].keys())
    bidx = {n: i for i, n in enumerate(bnames)}
    # parents before children
    order, seen = [], set()
    def visit(b):
        if b in seen:
            return
        p = sk["bones"][b]["parent"]
        if p:
            visit(p)
        seen.add(b); order.append(b)
    for b in bnames:
        visit(b)
    bnames = order; bidx = {n: i for i, n in enumerate(bnames)}
    wts = json.load(open(os.path.join(DATA, "rigs", "hm08", sk["weights_file"])))["weights"]
    per = [[] for _ in range(nv)]
    for b, lst in wts.items():
        if b not in bidx:
            continue
        for vi, w in lst:
            per[vi].append((w, bidx[b]))
    infl = []
    for lst in per:
        lst.sort(reverse=True)
        lst = lst[:4]
        tot = sum(w for w, _ in lst)
        lst = [(b, w / tot) for w, b in lst] if tot > 0 else []
        while len(lst) < 4:
            lst.append((0, 0.0))
        infl.append(lst)

    with open(OUT, "wb") as o:
        w = lambda fmt, *a: o.write(struct.pack("<" + fmt, *a))
        def wstr(s):
            b = s.encode(); w("H", len(b)); o.write(b)
        o.write(b"PVCH"); w("I", 1)
        w("I", nv)
        for p in pos:
            w("3f", *p)
        w("I", len(vt))
        for t in vt:
            w("2f", *t)
        w("I", len(keep))
        for g, vi, ti in keep:
            n = len(vi)
            vi = vi + [-1] * (4 - n); ti = ti + [-1] * (4 - n)
            w("4i4iB", *vi, *ti, GROUP_PART[g])
        # components: value counts and steps (phenotype has none: its weights are given)
        w("I", len(COMPS))
        for c in COMPS:
            st = comps[c].get("steps", [])
            w("I", len(comps[c]["values"])); w("I", len(st))
            for s in st:
                w("f", s)
        w("I", len(entries))
        for vals, ti in entries:
            w("I", ti); w("B", len(vals))
            for ci, vi in vals:
                w("BB", ci, vi)
        w("I", len(names))
        for n in names:
            d = read_target(os.path.join(tdir, n + ".target"))
            wstr(n); w("I", len(d))
            for i, dx, dy, dz in d:
                w("I3f", i, dx, dy, dz)
        w("I", len(jnames))
        for n in jnames:
            wstr(n); ids = sk["joints"][n]; w("I", len(ids))
            for i in ids:
                w("I", i)
        w("I", len(bnames))
        for n in bnames:
            b = sk["bones"][n]
            wstr(n); w("i", bidx[b["parent"]] if b["parent"] else -1); w("II", jidx[b["head"]], jidx[b["tail"]])
        for lst in infl:
            for b, wt in lst:
                w("Hf", b, wt)
    print("wrote %s: %d verts, %d faces, %d targets, %d macro entries, %d bones (%.1f MB)" %
          (OUT, nv, len(keep), len(names), len(entries), len(bnames), os.path.getsize(OUT) / 1e6))


if __name__ == "__main__":
    sys.exit(main())
