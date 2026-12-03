"""Write JLCPCB fabrication outputs: Gerbers + drill (zip), BOM and CPL CSVs.
Run with KiCad's python: /usr/bin/python3 export_jlc.py OUTDIR"""
import csv
import math
import os
import subprocess
import sys
import zipfile
from collections import defaultdict

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import design  # noqa: E402
from gen_pcb import KDIR  # noqa: E402

PCB = os.path.join(KDIR, "hb_bridge.kicad_pcb")
LAYERS = "F.Cu,B.Cu,F.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts"
# JLC's part models use a different zero orientation than KiCad for these footprints.
# Checked in JLC's placement preview (Nov 2026): KiCad's SOT-23-5/6 have pins 1-3 in a column
# on the left; JLC's models have them in a row along the bottom, so they need -90 degrees.
ROT_OFFSET = {"SOT-23-5": 270, "SOT-23-6": 270}
# JLC centres its part model on the CPL point, so the CPL needs the body centre, not the footprint
# origin. The MINI-1U footprint keeps the MINI-1's origin (centre of the 16.6 mm body with antenna);
# the 12.5 mm 1U body spans y -4.2..8.3, so its centre is 2.05 mm toward the pads (KiCad +y).
CENTER_OFFSET = {"ESP32-H2-MINI-1U": (0.0, 2.05),
                 # our SMA footprint's origin is the board edge; JLC's model is centred on the pad rows
                 "SMA_Edge_BWSMA-KE-P001": (-2.05, 0.0)}


def main(out):
    os.makedirs(out, exist_ok=True)
    gdir = os.path.join(out, "gerbers")
    os.makedirs(gdir, exist_ok=True)
    subprocess.run(["kicad-cli", "pcb", "export", "gerbers", "-l", LAYERS, "--subtract-soldermask",
                    "--no-x2", "-o", gdir + "/", PCB], check=True)
    subprocess.run(["kicad-cli", "pcb", "export", "drill", "--format", "excellon", "--excellon-separate-th",
                    "--generate-map", "--map-format", "gerberx2", "-o", gdir + "/", PCB], check=True)
    with zipfile.ZipFile(os.path.join(out, "hb_bridge_gerbers.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(os.listdir(gdir)):
            z.write(os.path.join(gdir, f), f)

    b = pcbnew.LoadBoard(PCB)
    origin = b.GetDesignSettings().GetAuxOrigin()
    by_ref = {p["ref"]: p for p in design.P}
    groups = defaultdict(list)
    cpl = []
    for fp in b.GetFootprints():
        ref = fp.GetReference()
        p = by_ref[ref]
        if not p["lcsc"] or p["dnp"]:
            continue
        lcsc = design.LCSC[p["lcsc"]][0]
        fpname = fp.GetFPID().GetLibItemName().wx_str()
        groups[(fpname, lcsc)].append((ref, p["value"]))
        pos = fp.GetPosition()
        x = pcbnew.ToMM(pos.x - origin.x)
        y = -pcbnew.ToMM(pos.y - origin.y)
        if fpname in CENTER_OFFSET:
            # footprint-local offset (KiCad axes, y down) rotated by the footprint orientation
            dx, dy = CENTER_OFFSET[fpname]
            a = math.radians(fp.GetOrientationDegrees())
            x += dx * math.cos(a) + dy * math.sin(a)
            y -= -dx * math.sin(a) + dy * math.cos(a)
        cpl.append([ref, f"{x:.3f}mm", f"{y:.3f}mm", "Top" if fp.GetLayer() == pcbnew.F_Cu else "Bottom",
                    f"{(fp.GetOrientationDegrees() + ROT_OFFSET.get(fpname, 0)) % 360:.0f}"])
    with open(os.path.join(out, "hb_bridge_bom.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (fpname, lcsc), items in sorted(groups.items(), key=lambda kv: sorted(kv[1])[0][0]):
            refs = sorted(r for r, _ in items)
            val = "/".join(sorted({v for _, v in items}))
            w.writerow([val, ",".join(refs), fpname, lcsc])
    with open(os.path.join(out, "hb_bridge_cpl.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        w.writerows(sorted(cpl))
    print(f"{len(groups)} BOM lines, {len(cpl)} placements")


if __name__ == "__main__":
    main(sys.argv[1])
