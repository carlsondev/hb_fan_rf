"""Generate hb_bridge.kicad_sch (KiCad 7) from design.py. Label-connected: every pin gets a short
wire stub and a net label, so the drawing is a readable netlist rather than a wired diagram."""
import sys, uuid, os, copy
sys.path.insert(0, os.path.dirname(__file__))
from sexp import parse, dump, find, find1, Atom
import design

SYMDIR = "/usr/share/kicad/symbols"
_libs = {}


def U():
    return Atom(str(uuid.uuid4()))


def libsym(libid):
    lib, name = libid.split(":")
    if lib not in _libs:
        _libs[lib] = parse(open(f"{SYMDIR}/{lib}.kicad_sym").read())[0]
    L = _libs[lib]
    syms = {s[1]: s for s in find(L, "symbol")}
    s = copy.deepcopy(syms[name])
    ext = find1(s, "extends")
    if ext:  # flatten: parent's graphics/pins, child's properties
        parent = copy.deepcopy(syms[ext[1]])
        props = find(s, "property")
        body = [i for i in parent[2:] if not (isinstance(i, list) and i[0] in ("property",))]
        for i in body:
            if isinstance(i, list) and i[0] == "symbol":
                i[1] = i[1].replace(ext[1], name)
        s = ["symbol", name] + props + body
    s[1] = libid
    return s


def mksym(libid, ref, left, right, top=(), bottom=(), width=20.32, value=""):
    """Rectangle symbol. left/right/top/bottom: lists of (number, name, type) or None for a gap."""
    n = max(len(left), len(right))
    h = (n + 1) * 2.54
    w = width
    pins = []
    def add(lst, side):
        for i, p in enumerate(lst):
            if p is None:
                continue
            num, name, typ = p
            if side == "L":
                x, y, a = -w / 2 - 2.54, h / 2 - 2.54 * (i + 1), 0
            elif side == "R":
                x, y, a = w / 2 + 2.54, h / 2 - 2.54 * (i + 1), 180
            elif side == "T":
                x, y, a = -((len(lst) - 1) * 2.54) / 2 + 2.54 * i, h / 2 + 2.54, 270
            else:
                x, y, a = -((len(lst) - 1) * 2.54) / 2 + 2.54 * i, -h / 2 - 2.54, 90
            pins.append(["pin", typ, "line", ["at", f"{x:.2f}", f"{y:.2f}", str(a)], ["length", "2.54"],
                         ["name", name, ["effects", ["font", ["size", "1.27", "1.27"]]]],
                         ["number", num, ["effects", ["font", ["size", "1.27", "1.27"]]]]])
    add(left, "L"); add(right, "R"); add(top, "T"); add(bottom, "B")
    short = libid.split(":")[1]
    return ["symbol", libid, ["pin_names", ["offset", "1.016"]], ["in_bom", "yes"], ["on_board", "yes"],
            ["property", "Reference", ref, ["at", "0", f"{h / 2 + 1.5:.2f}", "0"], ["effects", ["font", ["size", "1.27", "1.27"]]]],
            ["property", "Value", value or short, ["at", "0", f"{-h / 2 - 1.5:.2f}", "0"], ["effects", ["font", ["size", "1.27", "1.27"]]]],
            ["property", "Footprint", "", ["at", "0", "0", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], "hide"]],
            ["property", "Datasheet", "", ["at", "0", "0", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], "hide"]],
            ["symbol", short + "_0_1", ["rectangle", ["start", f"{-w / 2:.2f}", f"{h / 2:.2f}"], ["end", f"{w / 2:.2f}", f"{-h / 2:.2f}"],
                                        ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]],
            ["symbol", short + "_1_1"] + pins]


B, IO, PI, PA, NC = "bidirectional", "bidirectional", "power_in", "passive", "no_connect"
esp_left = [("3", "3V3", PI), ("15", "VBAT", PI), ("8", "EN", "input"), None,
            ("9", "GPIO0", IO), ("10", "GPIO1", IO), ("5", "GPIO2", IO), ("6", "GPIO3", IO), ("18", "GPIO4", IO),
            ("19", "GPIO5", IO), ("22", "GPIO8", IO), ("23", "GPIO9", IO), ("20", "GPIO10", IO), ("21", "GPIO11", IO),
            ("16", "GPIO12", IO), ("12", "GPIO13", IO), ("13", "GPIO14", IO)]
esp_right = [("24", "GPIO22", IO), ("30", "GPIO23/U0RXD", IO), ("31", "GPIO24/U0TXD", IO), ("25", "GPIO25", IO),
             ("26", "GPIO26/USB_D-", IO), ("27", "GPIO27/USB_D+", IO), None] + \
            [(str(n), "NC", NC) for n in (4, 7, 17, 28, 29, 32, 33, 34, 35)]
esp_bottom = [(str(n), "GND", PI if n == 1 else PA) for n in [1, 2, 11, 14] + list(range(36, 54))]
cc_left = [("1", "SCLK", "input"), ("20", "SI", "input"), ("2", "SO/GDO1", "output"), ("7", "CSn", "input"),
           ("6", "GDO0", IO), ("3", "GDO2", "output"), None, ("8", "XOSC_Q1", PA), ("10", "XOSC_Q2", PA)]
cc_right = [("12", "RF_P", PA), ("13", "RF_N", PA), None, ("5", "DCOUPL", "power_out"), ("17", "RBIAS", PA)]
cc_top = [("4", "DVDD", PI), ("9", "AVDD", PI), ("11", "AVDD", PA), ("14", "AVDD", PA), ("15", "AVDD", PA), ("18", "DGUARD", PA)]
cc_bottom = [("16", "GND", PI), ("19", "GND", PA), ("21", "EP", PA)]

CUSTOM = {
    "hb:ESP32-H2-MINI-1": mksym("hb:ESP32-H2-MINI-1", "U", esp_left, esp_right, bottom=esp_bottom, width=60.96),
    "hb:CC1101": mksym("hb:CC1101", "U", cc_left, cc_right, top=cc_top, bottom=cc_bottom, width=22.86),
    "hb:SW_Tact4": mksym("hb:SW_Tact4", "SW", [("1", "A", PA), ("4", "nc", PA)], [("3", "B", PA), ("2", "nc", PA)], width=7.62),
}

# Placement (mm, A3 sheet). Unlisted parts fall into the 'misc' grid.
POS = {
    "J1": (40, 70), "R1": (75, 45), "R2": (85, 45), "U3": (75, 95), "C1": (95, 95), "U4": (125, 70),
    "C2": (150, 75), "C3": (160, 75),
    "U1": (215, 120), "C4": (150, 120), "C5": (160, 120), "R3": (150, 150), "C6": (160, 150), "SW1": (150, 175),
    "R4": (175, 175), "SW2": (175, 200), "R5": (195, 200),
    "R6": (40, 140), "D1": (40, 160), "R7": (55, 140), "D2": (55, 160), "R8": (70, 140), "D3": (70, 160),
    "TP1": (40, 190), "TP2": (55, 190), "TP3": (70, 190), "TP4": (85, 190),
    "U2": (320, 120), "C51": (360, 150), "R171": (372, 150), "Y1": (290, 175), "C81": (275, 190), "C101": (305, 190),
    "C11": (290, 60), "C12": (302, 60), "C13": (314, 60), "C14": (326, 60), "C15": (338, 60),
    "C121": (365, 100), "L121": (380, 85), "C124": (380, 70), "C131": (365, 125), "L131": (385, 120),
    "L122": (395, 100), "C122": (400, 125), "L123": (395, 150), "C123": (400, 175), "C125": (385, 175), "J2": (395, 200),
    "H1": (40, 250), "H2": (60, 250),
}

STUB = 2.54


def pin_list(sym):
    out = []
    def walk(x):
        for i in x:
            if isinstance(i, list):
                if i[0] == "pin":
                    at = find1(i, "at")
                    out.append((find1(i, "number")[1], float(at[1]), float(at[2]), float(at[3])))
                elif i[0] == "symbol":
                    walk(i)
    walk(sym)
    return out


def main(out):
    root = U()
    libsyms = {}
    items = []
    for p in design.P:
        sid = p["sym"]
        if sid not in libsyms:
            libsyms[sid] = CUSTOM[sid] if sid in CUSTOM else libsym(sid)
        sym = libsyms[sid]
        X, Y = POS[p["ref"]]
        lcsc = design.LCSC.get(p["lcsc"], ("", False))[0] if p["lcsc"] else ""
        props = [("Reference", p["ref"], 0, -4), ("Value", p["value"], 0, 4), ("Footprint", p["fp"], 0, 6),
                 ("Datasheet", "", 0, 0), ("LCSC", lcsc, 0, 8)]
        inst = ["symbol", ["lib_id", sid], ["at", f"{X}", f"{Y}", "0"], ["unit", "1"], ["in_bom", "yes" if p["lcsc"] else "no"],
                ["on_board", "yes"], ["dnp", "yes" if p["dnp"] else "no"], ["uuid", U()]]
        rp = find1(sym, "property")
        for k, v, dx, dy in props:
            src = [q for q in find(sym, "property") if q[1] == k]
            if k in ("Reference", "Value") and src:
                at = find1(src[0], "at"); pos = ["at", f"{X + float(at[1]):.2f}", f"{Y - float(at[2]):.2f}", "0"]
                eff = ["effects", ["font", ["size", "1.27", "1.27"]]]
            else:
                pos = ["at", f"{X}", f"{Y}", "0"]; eff = ["effects", ["font", ["size", "1.27", "1.27"]], "hide"]
            inst.append(["property", k, v, pos, eff])
        pins = pin_list(sym)
        for num, *_ in {pp[0]: pp for pp in pins}.values():
            inst.append(["pin", num, ["uuid", U()]])
        inst.append(["instances", ["project", "hb_bridge", ["path", "/" + root, ["reference", p["ref"]], ["unit", "1"]]]])
        items.append(inst)
        done = set()
        for num, px, py, a in pins:
            sx, sy = X + px, Y - py
            if (round(sx, 2), round(sy, 2)) in done:
                continue
            done.add((round(sx, 2), round(sy, 2)))
            if num not in p["pins"] and p["pins"]:
                raise SystemExit(f"{p['ref']} pin {num} not assigned")
            net = p["pins"].get(num)
            if net is None:
                items.append(["no_connect", ["at", f"{sx:.2f}", f"{sy:.2f}"], ["uuid", U()]])
                continue
            # outward direction = opposite of pin angle (lib coords, y up)
            d = {0: (-1, 0), 180: (1, 0), 90: (0, 1), 270: (0, -1)}[int(a) % 360]  # schematic dx, dy
            ex, ey = sx + d[0] * STUB, sy + d[1] * STUB
            items.append(["wire", ["pts", ["xy", f"{sx:.2f}", f"{sy:.2f}"], ["xy", f"{ex:.2f}", f"{ey:.2f}"]],
                          ["stroke", ["width", "0"], ["type", "default"]], ["uuid", U()]])
            ang, just = {(-1, 0): ("180", "right"), (1, 0): ("0", "left"), (0, 1): ("270", "right"), (0, -1): ("90", "left")}[d]
            items.append(["label", net, ["at", f"{ex:.2f}", f"{ey:.2f}", ang],
                          ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just, "bottom"]], ["uuid", U()]])
    # PWR_FLAGs so ERC knows the rails are driven
    pf = libsym("power:PWR_FLAG")
    libsyms["power:PWR_FLAG"] = pf
    for i, net in enumerate(["VBUS", "+3V3", "GND", "DCOUPL"]):
        X, Y = 110 + 15 * i, 250
        items.append(["symbol", ["lib_id", "power:PWR_FLAG"], ["at", f"{X}", f"{Y}", "0"], ["unit", "1"], ["in_bom", "no"],
                      ["on_board", "no"], ["uuid", U()],
                      ["property", "Reference", f"#FLG0{i + 1}", ["at", f"{X}", f"{Y - 3}", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], "hide"]],
                      ["property", "Value", "PWR_FLAG", ["at", f"{X}", f"{Y - 4}", "0"], ["effects", ["font", ["size", "1.27", "1.27"]]]],
                      ["property", "Footprint", "", ["at", f"{X}", f"{Y}", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], "hide"]],
                      ["property", "Datasheet", "", ["at", f"{X}", f"{Y}", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], "hide"]],
                      ["pin", "1", ["uuid", U()]],
                      ["instances", ["project", "hb_bridge", ["path", "/" + root, ["reference", f"#FLG0{i + 1}"], ["unit", "1"]]]]])
        items.append(["wire", ["pts", ["xy", f"{X}", f"{Y}"], ["xy", f"{X}", f"{Y + 2.54}"]], ["stroke", ["width", "0"], ["type", "default"]], ["uuid", U()]])
        items.append(["label", net, ["at", f"{X}", f"{Y + 2.54}", "270"], ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "right", "bottom"]], ["uuid", U()]])
    notes = [
        ("hb_bridge rev A: ESP32-H2-MINI-1U-H4S + CC1101 (303.9 MHz OOK) Harbor Breeze fan bridge. Generated by hw/scripts/gen_sch.py from design.py; edit design.py, not this file.", 20, 15),
        ("Firmware pins (hb_board_pins.h): SCK GPIO4, MOSI GPIO5, MISO GPIO0, CS GPIO1, GDO0 GPIO10, GDO2 GPIO11.", 20, 20),
        ("315 MHz balun + LC filter: TI CC1101 datasheet Table 21 (315 MHz column), 315/433 MHz topology.", 230, 235),
        ("LEDs replace the DevKit WS2812 (GPIO8): R GPIO12, G GPIO13, B GPIO22. GPIO8 is a strap, pulled up.", 20, 130),
    ]
    for t, x, y in notes:
        items.append(["text", t, ["at", f"{x}", f"{y}", "0"], ["effects", ["font", ["size", "1.8", "1.8"]], ["justify", "left", "bottom"]], ["uuid", U()]])
    sch = ["kicad_sch", ["version", "20230121"], ["generator", Atom("eeschema")], ["uuid", Atom(root)], ["paper", "A3"],
           ["title_block", ["title", "hb_bridge: Harbor Breeze RF to Matter bridge"], ["rev", "A"], ["company", "carlsondev/hb_fan_rf"]],
           ["lib_symbols"] + list(libsyms.values())] + items + \
          [["sheet_instances", ["path", "/", ["page", "1"]]]]
    open(out, "w").write(dump(sch) + "\n")


if __name__ == "__main__":
    design.check()
    main(sys.argv[1] if len(sys.argv) > 1 else "hb_bridge.kicad_sch")
