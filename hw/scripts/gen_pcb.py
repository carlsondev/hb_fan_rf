"""Build hb_bridge.kicad_pcb from the schematic's netlist (run with KiCad's python: /usr/bin/python3).

Placement is hand-chosen below; routing is done by Freerouting through Specctra DSN/SES
(see route.sh). RF parts are packed tight so the 304 MHz traces stay a few mm long."""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pcbnew
from sexp import parse, find, find1
import design

HERE = os.path.dirname(os.path.abspath(__file__))
KDIR = os.path.join(HERE, "..", "kicad")
FPLIB = "/usr/share/kicad/footprints"
W, H = 40.0, 44.0
mm = pcbnew.FromMM

# ref: (x, y, rot_deg)   origin top-left, y down. Module antenna at the top-left corner.
PLACE = {
    "U1": (9.0, 8.3, 0),
    "C5": (1.6, 20.6, 90), "C4": (3.4, 20.6, 90), "R3": (5.4, 20.6, 90), "C6": (6.8, 20.6, 90),
    "R5": (8.4, 20.6, 90), "R4": (9.8, 20.6, 90),
    "R6": (11.6, 23.0, 90), "R7": (13.2, 23.0, 90), "R8": (14.8, 23.0, 90),
    "D1": (11.6, 25.6, 90), "D2": (13.2, 25.6, 90), "D3": (14.8, 25.6, 90),
    "SW1": (5.4, 31.0, 0), "SW2": (14.6, 31.0, 0),
    # CC1101 and its front end
    "U2": (26.0, 13.5, 0),
    "C11": (22.2, 14.3, 0), "C51": (22.2, 15.5, 0), "C15": (22.4, 10.2, 90), "C14": (26.0, 9.8, 90),
    "R171": (27.2, 9.8, 90), "C13": (28.4, 9.8, 90), "C12": (28.4, 16.8, 0),
    "Y1": (26.0, 19.0, 0), "C81": (22.9, 19.2, 90), "C101": (29.1, 19.2, 90),
    "L131": (29.8, 12.6, 0), "C131": (29.8, 11.2, 0), "C121": (29.8, 14.0, 0), "L121": (29.8, 15.4, 0),
    "C124": (31.4, 16.4, 90), "L122": (31.8, 13.3, 0), "C122": (32.9, 14.9, 90), "L123": (33.9, 13.3, 0),
    "C123": (34.8, 14.9, 90), "C125": (35.4, 12.82, 90), "J2": (40.0, 13.3, 0),
    # USB-C and power along the bottom edge
    "J1": (21.0, H - 3.3, 0), "R1": (14.8, 35.2, 90), "R2": (25.6, 33.6, 90),
    "U3": (21.0, 33.6, 0), "C1": (24.0, 33.6, 90), "U4": (29.0, 33.4, 0), "C2": (32.2, 33.4, 90), "C3": (33.6, 33.4, 90),
    "TP1": (31.0, 40.6, 0), "TP2": (33.2, 40.6, 0), "TP3": (35.4, 40.6, 0), "TP4": (37.6, 40.6, 0),
    "H1": (3.4, 40.6, 0), "H2": (37.0, 3.4, 0),
}
POWER_NETS = {"VBUS", "+3V3", "GND"}
RF_NETS = {"RF_P", "RF_N", "BAL", "RF_PDC", "LPF1", "LPF2", "ANT"}


def load_fp(fpid):
    lib, name = fpid.split(":")
    path = os.path.join(KDIR, "hb.pretty") if lib == "hb" else os.path.join(FPLIB, lib + ".pretty")
    fp = pcbnew.FootprintLoad(path, name)
    if fp is None:
        raise SystemExit("footprint not found: " + fpid)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp


def netlist():
    x = parse(open(os.path.join(KDIR, "hb_bridge.net")).read())[0]
    comps = {}
    for c in find(find1(x, "components"), "comp"):
        ref = find1(c, "ref")[1]
        comps[ref] = dict(value=find1(c, "value")[1], fp=find1(c, "footprint")[1] if find1(c, "footprint") else "")
    pin2net = {}
    for n in find(find1(x, "nets"), "net"):
        name = find1(n, "name")[1].lstrip("/")
        for d in find(n, "node"):
            pin2net[(find1(d, "ref")[1], find1(d, "pin")[1])] = name
    return comps, pin2net


def main(out):
    comps, pin2net = netlist()
    b = pcbnew.BOARD()
    b.SetCopperLayerCount(2)
    ds = b.GetDesignSettings()
    ds.SetCopperLayerCount(2)
    ds.m_TrackMinWidth = mm(0.15)
    ds.m_MinClearance = mm(0.15)
    ds.m_ViasMinSize = mm(0.5)
    ds.m_MinThroughDrill = mm(0.3)
    ds.m_CopperEdgeClearance = mm(0.3)
    nc = ds.m_NetSettings.m_DefaultNetClass
    nc.SetTrackWidth(mm(0.2)); nc.SetClearance(mm(0.15)); nc.SetViaDiameter(mm(0.6)); nc.SetViaDrill(mm(0.3))
    for cname, width, nets in (("Power", 0.25, POWER_NETS), ("RF", 0.25, RF_NETS)):
        c = pcbnew.NETCLASS(cname)
        c.SetTrackWidth(mm(width)); c.SetClearance(mm(0.15)); c.SetViaDiameter(mm(0.6)); c.SetViaDrill(mm(0.3))
        ds.m_NetSettings.m_NetClasses[cname] = c
        for n in nets:
            ds.m_NetSettings.m_NetClassPatternAssignments.append((pcbnew.EDA_COMBINED_MATCHER(n, pcbnew.CTX_NETCLASS), cname)) if False else None
    nets = {}
    for name in sorted(set(pin2net.values())):
        ni = pcbnew.NETINFO_ITEM(b, name)
        b.Add(ni)
        nets[name] = ni
    by_ref = {p["ref"]: p for p in design.P}
    for ref, c in comps.items():
        fp = load_fp(c["fp"])
        fp.SetReference(ref)
        fp.SetValue(c["value"])
        x, y, r = PLACE[ref]
        fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        fp.SetOrientationDegrees(r)
        p = by_ref[ref]
        lcsc = design.LCSC.get(p["lcsc"], ("", False))[0] if p["lcsc"] else ""
        if lcsc:
            fp.SetField("LCSC", lcsc) if hasattr(fp, "SetField") else None
        if not p["lcsc"]:
            fp.SetAttributes(fp.GetAttributes() | pcbnew.FP_EXCLUDE_FROM_BOM | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
        for pad in fp.Pads():
            n = pin2net.get((ref, pad.GetNumber()))
            if n:
                pad.SetNet(nets[n])
            if ref == "C12" and n == "GND":
                pad.SetZoneConnection(pcbnew.ZONE_CONNECTION_FULL)  # only one thermal spoke fits
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        fp.Reference().SetTextThickness(mm(0.12))
        if ref[0] in "RCL" and not ref.startswith("CC"):
            fp.Reference().SetVisible(False)  # 0402/0603 passives: no room, JLC places from the CPL
        b.Add(fp)
    # outline
    pts = [(0, 0), (W, 0), (W, H), (0, H)]
    for i in range(4):
        s = pcbnew.PCB_SHAPE(b)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(pts[i][0]), mm(pts[i][1])))
        s.SetEnd(pcbnew.VECTOR2I(mm(pts[(i + 1) % 4][0]), mm(pts[(i + 1) % 4][1])))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        b.Add(s)
    # GND pour, both layers
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(b)
        z.SetLayer(layer)
        z.SetNet(nets["GND"])
        ol = z.Outline(); ol.NewOutline()
        for px, py in pts:
            ol.Append(mm(px), mm(py))
        z.SetLocalClearance(mm(0.25))
        z.SetMinThickness(mm(0.2))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetThermalReliefGap(mm(0.25)); z.SetThermalReliefSpokeWidth(mm(0.3))
        z.SetAssignedPriority(0)
        b.Add(z)
    # Board-level keepout continuing the module's antenna keepout to the board edges (left/top), all copper
    z = pcbnew.ZONE(b)
    z.SetIsRuleArea(True); z.SetDoNotAllowCopperPour(True); z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True)
    z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
    ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.B_Cu); z.SetLayerSet(ls)
    ol = z.Outline(); ol.NewOutline()
    for px, py in [(0, 0), (16.6, 0), (16.6, 5.6), (0, 5.6)]:
        ol.Append(mm(px), mm(py))
    b.Add(z)
    # stitching vias for GND around the board and the RF section
    stitch = [(x, 1.0) for x in (19, 22, 25, 28, 31, 34, 37)] + [(39.0, y) for y in (7, 10, 17, 20, 23, 26, 29, 32, 36)] + \
             [(x, 22.0) for x in (20, 23, 26, 29, 32, 35)] + [(31.2, 10.8), (33.0, 11.4), (35.4, 11.4), (34.0, 16.6), (37.4, 16.0), (31.6, 18.0),
              (1.0, 24.0), (1.0, 34.0), (9.0, 38.0), (19.0, 26.0)]
    for sx, sy in stitch:
        v = pcbnew.PCB_VIA(b)
        v.SetPosition(pcbnew.VECTOR2I(mm(sx), mm(sy)))
        v.SetWidth(mm(0.6)); v.SetDrill(mm(0.3)); v.SetNet(nets["GND"])
        b.Add(v)
    # GND vias in the CC1101 exposed pad (the footprint has none)
    ux, uy, _ = PLACE["U2"]
    for dx in (-0.6, 0.6):
        for dy in (-0.6, 0.6):
            v = pcbnew.PCB_VIA(b)
            v.SetPosition(pcbnew.VECTOR2I(mm(ux + dx), mm(uy + dy)))
            v.SetWidth(mm(0.5)); v.SetDrill(mm(0.3)); v.SetNet(nets["GND"])
            b.Add(v)
    # silkscreen label
    t = pcbnew.PCB_TEXT(b)
    t.SetText("Fan Bridge v1.0")
    t.SetPosition(pcbnew.VECTOR2I(mm(28), mm(26.4)))
    t.SetLayer(pcbnew.F_SilkS); t.SetTextSize(pcbnew.VECTOR2I(mm(1.3), mm(1.3))); t.SetTextThickness(mm(0.2))
    b.Add(t)
    t1 = pcbnew.PCB_TEXT(b)
    t1.SetText("304 MHz + Thread")
    t1.SetPosition(pcbnew.VECTOR2I(mm(28), mm(28.3)))
    t1.SetLayer(pcbnew.F_SilkS); t1.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8))); t1.SetTextThickness(mm(0.12))
    b.Add(t1)
    t2 = pcbnew.PCB_TEXT(b)
    t2.SetText("304 MHz ANT")
    t2.SetPosition(pcbnew.VECTOR2I(mm(35.6), mm(17.8)))
    t2.SetLayer(pcbnew.F_SilkS); t2.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8))); t2.SetTextThickness(mm(0.12))
    b.Add(t2)
    pcbnew.SaveBoard(out, b)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(KDIR, "hb_bridge.kicad_pcb"))
