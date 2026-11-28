"""Autoroute hb_bridge.kicad_pcb with Freerouting, then pour GND and write a DRC report.

Two steps, both run with KiCad's python (/usr/bin/python3):
  python3 route.py export  WORKDIR   -> WORKDIR/hb.dsn (GND routed to a bottom plane, net classes filled in)
  java -jar freerouting-1.9.0.jar -de WORKDIR/hb.dsn -do WORKDIR/hb.ses -mp 40
  python3 route.py import  WORKDIR   -> imports hb.ses, fills zones, writes WORKDIR/drc.rpt
"""
import os
import re
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from gen_pcb import POWER_NETS, RF_NETS, KDIR  # noqa: E402

PCB = os.path.join(KDIR, "hb_bridge.kicad_pcb")


def patch_dsn(src, dst):
    s = open(src).read()
    # GND goes to the bottom-layer plane only; the top pour is not guaranteed to be continuous.
    s = re.sub(r"\(plane GND \(polygon F\.Cu[^\n]*\n", "", s)
    m = re.search(r'\(class kicad_default ""(.*?)\n\s*\(circuit', s, re.S)
    names = re.findall(r'"[^"]*"|\S+', m.group(1))
    keep = [n for n in names if n.strip('"') not in POWER_NETS | RF_NETS]
    s = s[:m.start(1)] + " " + " ".join(keep) + s[m.end(1):]
    for cls, nets in (("Power", POWER_NETS), ("RF", RF_NETS)):
        s = s.replace(f"(class {cls}\n", f"(class {cls} " + " ".join(sorted(nets)) + "\n", 1)
    open(dst, "w").write(s)


def export(work):
    os.makedirs(work, exist_ok=True)
    b = pcbnew.LoadBoard(PCB)
    for t in list(b.GetTracks()):
        if t.GetClass() == "PCB_TRACK" or t.GetClass() == "PCB_ARC":
            b.Remove(t)
    pcbnew.SaveBoard(PCB, b)
    raw = os.path.join(work, "raw.dsn")
    assert pcbnew.ExportSpecctraDSN(b, raw)
    patch_dsn(raw, os.path.join(work, "hb.dsn"))


def import_ses(b, path):
    """KiCad 7's ImportSpecctraSES needs the GUI, so read the session's wires and vias here."""
    from sexp import parse, find, find1
    ses = parse(open(path).read())[0]
    routes = find1(ses, "routes")
    res = find1(find1(routes, "resolution") and routes or find1(ses, "placement"), "resolution")
    div = float(res[2])  # units per um
    nets = {n.GetNetname(): n for n in b.GetNetsByName().values()}

    def pt(x, y):
        return pcbnew.VECTOR2I(int(float(x) / div * 1000), int(-float(y) / div * 1000))
    layers = {"F.Cu": pcbnew.F_Cu, "B.Cu": pcbnew.B_Cu}
    for net in find(find1(routes, "network_out"), "net"):
        ni = nets[net[1]]
        for w in find(net, "wire"):
            p = find1(w, "path")
            width = int(float(p[2]) / div * 1000)
            xy = p[3:]
            for i in range(0, len(xy) - 2, 2):
                t = pcbnew.PCB_TRACK(b)
                t.SetStart(pt(xy[i], xy[i + 1])); t.SetEnd(pt(xy[i + 2], xy[i + 3]))
                t.SetWidth(width); t.SetLayer(layers[p[1]]); t.SetNet(ni)
                b.Add(t)
        for v in find(net, "via"):
            p0 = pt(v[2], v[3])
            if any(e.GetClass() == "PCB_VIA" and e.GetPosition() == p0 for e in b.GetTracks()):
                continue  # our own stitching vias come back in the session file
            m = re.search(r"_(\d+):(\d+)_um", v[1])
            via = pcbnew.PCB_VIA(b)
            via.SetPosition(pt(v[2], v[3]))
            via.SetWidth(pcbnew.FromMM(int(m.group(1)) / 1000)); via.SetDrill(pcbnew.FromMM(int(m.group(2)) / 1000))
            via.SetNet(ni)
            b.Add(via)


def do_import(work):
    b = pcbnew.LoadBoard(PCB)
    import_ses(b, os.path.join(work, "hb.ses"))
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    pcbnew.SaveBoard(PCB, b)
    rpt = os.path.join(work, "drc.rpt")
    pcbnew.WriteDRCReport(b, rpt, pcbnew.EDA_UNITS_MILLIMETRES, True)


if __name__ == "__main__":
    {"export": export, "import": do_import}[sys.argv[1]](sys.argv[2])
