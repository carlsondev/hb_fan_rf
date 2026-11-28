"""Minimal KiCad s-expression reader/writer. Atoms read unquoted stay unquoted (Atom); every other
string is written quoted unless it is a number or a known keyword."""
import re


class Atom(str):
    pass


class Q(str):
    pass


NUMKEYS = {"at", "xy", "size", "start", "end", "mid", "center", "width", "length", "offset", "version", "unit",
           "thickness", "radius", "angle", "drill", "layers", "clearance"}


KW = set("yes no hide default none background outline line passive input output bidirectional power_in power_out "
         "no_connect tri_state unspecified open_collector open_emitter free left right top bottom mirror smd thru_hole "
         "np_thru_hole rect roundrect circle oval custom".split())


def parse(s):
    tok = re.compile(r'\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+')
    stack = [[]]
    for m in tok.finditer(s):
        t = m.group(0)
        if t == '(':
            stack.append([])
        elif t == ')':
            x = stack.pop()
            stack[-1].append(x)
        elif t[0] == '"':
            stack[-1].append(Q(t[1:-1].replace('\\"', '"').replace('\\\\', '\\')))
        else:
            stack[-1].append(Atom(t))
    return stack[0]


def atom(x, first, key=None):
    if first or isinstance(x, Atom):
        return str(x)
    if isinstance(x, (int, float)):
        return str(x)
    if not isinstance(x, Q) and ((key in NUMKEYS and re.fullmatch(r'-?[0-9]+(\.[0-9]+)?', x)) or x in KW):
        return x
    return '"' + x.replace('\\', '\\\\').replace('"', '\\"') + '"'


def dump(x, ind=0):
    parts = []
    nested = False
    for k, i in enumerate(x):
        if isinstance(i, list):
            nested = True
            parts.append("\n" + "  " * (ind + 1) + dump(i, ind + 1))
        else:
            parts.append((" " if k else "") + atom(i, k == 0, x[0]))
    return "(" + "".join(parts) + ("\n" + "  " * ind if nested else "") + ")"


def find(x, key):
    return [i for i in x if isinstance(i, list) and i and i[0] == key]


def find1(x, key):
    r = find(x, key)
    return r[0] if r else None
