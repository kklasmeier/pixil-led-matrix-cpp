"""pixsim - a small offline previewer for Pixil (.pix) scripts.

Runs a script in Python and saves chosen frames as a PNG strip or an
animated GIF, so you can check layout, colours and logic before sending
anything to the Pi. It is an approximation of the real engine, not a
replacement: see README.md for what is and is not covered.

    python3 pixsim.py script.pix 30 300 900            -> script.png
    python3 pixsim.py script.pix --gif 0:300:2         -> script.gif
"""
import argparse, math, os, random, re, sys, colorsys
try:
    import numpy as np
except ImportError:
    np = None
from PIL import Image

NAMED = {"black":(0,0,0),"white":(255,255,255),"gray":(128,128,128),"light_gray":(192,192,192),
"dark_gray":(64,64,64),"silver":(192,192,192),"red":(255,0,0),"crimson":(220,20,60),"maroon":(128,0,0),
"rose":(255,0,128),"pink":(255,0,85),"salmon":(255,85,85),"coral":(255,64,64),"brown":(165,42,42),
"standard_brown":(139,69,19),"dark_brown":(101,67,33),"wood_brown":(133,94,66),"tan":(210,180,140),
"orange":(255,85,0),"gold":(255,170,0),"peach":(255,218,185),"bronze":(205,127,50),"yellow":(255,255,0),
"lime":(85,255,0),"green":(0,255,0),"olive":(128,128,0),"spring_green":(0,255,64),"forest_green":(0,212,42),
"mint":(62,255,192),"teal":(0,255,128),"turquoise":(0,255,212),"cyan":(0,255,255),"sky_blue":(0,128,255),
"azure":(42,212,255),"blue":(0,0,255),"navy":(0,0,128),"royal_blue":(65,105,225),"ocean_blue":(0,85,255),
"indigo":(85,0,255),"purple":(128,0,255),"violet":(212,0,255),"magenta":(255,0,255),"lavender":(212,0,212),
"transparent":None}


# ---------------------------------------------------------------- font
REAL = {}

def load_font(path):
    """Load tiny64_font.txt (char,row,row,row,row,row per line)."""
    REAL.clear()
    for line in open(path):
        p = line.rstrip("\n").split(",")
        if len(p) < 2:
            continue
        if line.startswith(",,"):
            REAL[","] = p[2:]
        elif line.startswith(","):
            REAL["\\"] = p[1:]
        else:
            REAL[p[0] if p[0] else " "] = p[1:]
    REAL.setdefault(" ", ["000"] * 5)

def find_font(script_path, explicit=None):
    cands = [explicit] if explicit else []
    here = os.path.dirname(os.path.abspath(__file__))
    sdir = os.path.dirname(os.path.abspath(script_path))
    for base in (sdir, os.path.dirname(sdir), os.path.dirname(os.path.dirname(sdir)), here, os.getcwd()):
        cands.append(os.path.join(base, "fonts", "tiny64_font.txt"))
        cands.append(os.path.join(base, "tiny64_font.txt"))
    for c in cands:
        if c and os.path.isfile(c):
            return c
    return None

def parse_hex_color(s):
    if not isinstance(s, str) or not s.startswith("#"):
        return None
    if len(s) != 7 or any(c not in "0123456789abcdefABCDEF" for c in s[1:]):
        raise ValueError('Invalid hex color: %s (expected "#RRGGBB")' % s)
    r, g, b = int(s[1:3], 16), int(s[3:5], 16), int(s[5:7], 16)
    if (r, g, b) == (0, 0, 1):
        return (0, 0, 0)  # never emit transparent sentinel as a real color
    return (r, g, b)

def rgb_literal(r, g, b):
    """Builtin rgb(r,g,b) → uppercase '#RRGGBB' with clamp/round."""
    def chan(v):
        return max(0, min(255, int(round(float(v)))))
    return "#%02X%02X%02X" % (chan(r), chan(g), chan(b))

def resolve_rgb(color, inten):
    if isinstance(color, str):
        hexed = parse_hex_color(color) if color.startswith("#") else None
        if hexed is not None:
            base = hexed
        else:
            if color.lower() not in NAMED: raise ValueError("bad color "+color)
            base = NAMED[color.lower()]
            if base is None: return None
    else:
        if isinstance(color, int) and not 0 <= color <= 99: raise ValueError(f"spectral out of range {color}")
        i = max(0, min(99, int(round(color))))
        r, g, b = colorsys.hsv_to_rgb(i*359.9/99/360, 1, 1); base = (r*255, g*255, b*255)
    inten = int(inten)
    if inten <= 0: inten = 100
    s = min(inten, 100)/100
    out = (int(base[0]*s), int(base[1]*s), int(base[2]*s))
    # Dimming must not create the transparent sentinel (0,0,1).
    if out == (0, 0, 1):
        out = (0, 0, 0)
    return out

# Back-compat alias used by older call sites in this file.
rgb = resolve_rgb

def split_args(s):
    out, depth, cur, q = [], 0, "", False
    for ch in s:
        if ch == '"': q = not q
        if not q and ch in "([": depth += 1
        if not q and ch in ")]": depth -= 1
        if ch == "," and depth == 0 and not q: out.append(cur.strip()); cur = ""
        else: cur += ch
    if cur.strip(): out.append(cur.strip())
    return out

KEYWORDS = {"true":True,"false":False,"pi":math.pi,"e":math.e,"tau":math.tau}

class Sim:
    def __init__(self, src, frames_wanted, seed=7):
        random.seed(seed)
        self.lines = []
        for raw in src.split("\n"):
            l = raw.split("#")[0].strip() if not raw.strip().startswith("print") else ""
            self.lines.append(l)
        self.procs = {}
        self.programs = {}
        self.g = {}
        self.layers = {}
        self.cur = 0
        self.burn = []  # (layer, x, y, rgb, start, dur, fade)
        self.frame = 0
        self.want = set(frames_wanted)
        self.maxf = max(frames_wanted)
        self.shots = {}
        self.in_frame = False
        self.fn = dict(sin=math.sin, cos=math.cos, tan=math.tan, abs=abs, pow=math.pow, sqrt=math.sqrt,
            exp=math.exp, log=math.log, floor=math.floor, ceil=math.ceil, round=round, trunc=math.trunc,
            int=int, min=min, max=max, atan2=math.atan2, atan=math.atan, fmod=math.fmod, radians=math.radians,
            degrees=math.degrees, random=self.rnd, get_system=lambda m: int(self.frame*1000/30),
            rgb=rgb_literal)
        self.cache = {}
        self.body = self.parse(0, len(self.lines))

    def rnd(self, a, b, p):
        if p == 0: return random.randint(int(a), int(b))
        return round(random.uniform(a, b), int(p))

    # ---------- parsing ----------
    def parse(self, i, end):
        out = []
        while i < end:
            l = self.lines[i]
            if not l: i += 1; continue
            m = re.match(r"def\s+(\w+)\s*(\((.*)\))?\s*\{$", l)
            if m:
                j = i + 1
                while self.lines[j] != "}": j += 1
                params = [p.strip() for p in m.group(3).split(",")] if m.group(3) else []
                self.procs[m.group(1)] = (params, self.parse(i+1, j))
                i = j + 1; continue
            m = re.match(r"(field_program|grid_program)\s+(\w+)\s*\{$", l)
            if m:
                depth, j, body = 1, i + 1, []
                while True:
                    lj = self.lines[j]
                    depth += lj.count("{") - lj.count("}")
                    if depth <= 0: break
                    body.append(lj); j += 1
                self.programs[m.group(2)] = (m.group(1), body)
                i = j + 1; continue
            m = re.match(r"for\s+(v_\w+)\s+in\s+\((.*)\)$", l)
            if m:
                j = self.find_end(i, "for ", "endfor")
                a = split_args(m.group(2))
                out.append(("for", m.group(1), a, self.parse(i+1, j))); i = j + 1; continue
            m = re.match(r"while\s+(.*)\s+then$", l)
            if m:
                j = self.find_end(i, "while ", "endwhile")
                out.append(("while", m.group(1), self.parse(i+1, j))); i = j + 1; continue
            m = re.match(r"if\s+(.*)\s+then$", l)
            if m:
                branches, depth, j, start, cond = [], 0, i+1, i+1, m.group(1)
                while True:
                    lj = self.lines[j]
                    if re.match(r"if\s+.*\s+then$", lj): depth += 1
                    elif lj == "endif":
                        if depth == 0: break
                        depth -= 1
                    elif depth == 0 and (lj.startswith("elseif ") or lj == "else"):
                        branches.append((cond, self.parse(start, j)))
                        cond = re.match(r"elseif\s+(.*)\s+then$", lj).group(1) if lj != "else" else "True"
                        start = j + 1
                    j += 1
                branches.append((cond, self.parse(start, j)))
                out.append(("if", branches)); i = j + 1; continue
            out.append(("stmt", l, i+1)); i += 1
        return out

    def find_end(self, i, opener, closer):
        depth, j = 0, i + 1
        while True:
            lj = self.lines[j]
            if lj.startswith(opener) and (opener != "while " or lj.endswith("then")): depth += 1
            elif lj.startswith(closer):
                if depth == 0: return j
                depth -= 1
            j += 1

    # ---------- eval ----------
    def ev(self, expr, scope):
        code = self.cache.get(expr)
        if code is None:
            py = re.sub(r"\btrue\b", "True", expr)
            py = re.sub(r"\bfalse\b", "False", py)
            code = compile(py, "<pix>", "eval"); self.cache[expr] = code
        return eval(code, {"__builtins__": {}}, _Scope(self, scope))

    def arg(self, a, scope):
        if re.fullmatch(r"[a-z_]+", a) and a.lower() in NAMED: return a.lower()
        # Quoted or bare "#RRGGBB"
        raw = a.strip()
        if (raw.startswith('"') and raw.endswith('"')) or (raw.startswith("'") and raw.endswith("'")):
            raw = raw[1:-1]
        if raw.startswith("#"):
            return raw
        if a in ("fade", "instant"): return a
        v = self.ev(a, scope)
        return v

    # ---------- exec ----------
    def run(self):
        try:
            self.block(self.body, None)
        except _Stop:
            pass
        return self.shots

    def block(self, body, scope):
        for st in body:
            k = st[0]
            if k == "stmt": self.stmt(st[1], scope, st[2])
            elif k == "for":
                a, b, s = (self.ev(x, scope) for x in st[2])
                v = a
                while (v <= b + 1e-9) if s > 0 else (v >= b - 1e-9):
                    self.setv(st[1], v, scope)
                    try: self.block(st[3], scope)
                    except _Break: break
                    v += s
            elif k == "while":
                while self.ev(st[1], scope):
                    try: self.block(st[2], scope)
                    except _Break: break
            elif k == "if":
                for cond, b in st[1]:
                    if self.ev(cond, scope): self.block(b, scope); break

    def setv(self, name, val, scope):
        if scope is not None and (name in scope): scope[name] = val
        elif scope is not None and name not in self.g: scope[name] = val
        elif scope is not None and name in self.g and not isinstance(self.g[name], list): scope[name] = val
        else: self.g[name] = val

    def stmt(self, l, scope, ln):
        try:
            self._stmt(l, scope)
        except (_Stop, _Break): raise
        except Exception as ex:
            raise RuntimeError(f"line {ln}: {l}\n  {type(ex).__name__}: {ex}")

    def _stmt(self, l, scope):
        if l == "break": raise _Break()
        m = re.match(r"(v_\w+)\[(.*)\]\s*=\s*(.*)$", l)
        if m:
            arr = self.lookup(m.group(1), scope)
            idx = int(self.ev(m.group(2), scope))
            if idx < 0 or idx >= len(arr): raise IndexError(f"{m.group(1)}[{idx}] size {len(arr)}")
            arr[idx] = self.ev(m.group(3), scope); return
        m = re.match(r"(v_\w+)\s*=\s*(.*)$", l)
        if m:
            val = self.ev(m.group(2), scope)
            self.setv(m.group(1), val, scope); return
        m = re.match(r"call\s+(\w+)\s*(\((.*)\))?$", l)
        if m:
            params, body = self.procs[m.group(1)]
            args = split_args(m.group(3)) if m.group(3) else []
            if len(args) != len(params): raise TypeError("arg count")
            if params:
                ns = {p: self.ev(a, scope) for p, a in zip(params, args)}
                self.block(body, ns)
            else:
                self.block(body, scope)
            return
        m = re.match(r"(\w+)\s*(\((.*)\))?$", l)
        if not m: raise SyntaxError("cannot parse")
        cmd = m.group(1); args = split_args(m.group(3)) if m.group(3) else []
        getattr(self, "c_" + cmd)(args, scope)

    def lookup(self, name, scope):
        if scope is not None and name in scope: return scope[name]
        return self.g[name]

    # ---------- commands ----------
    def c_fps(self, a, s): pass
    def c_throttle(self, a, s): pass
    def c_rest(self, a, s): pass
    def c_sync_queue(self, a, s): pass
    def c_run_ahead(self, a, s): pass
    def c_mflush(self, a, s): pass
    def c_create_array(self, a, s):
        n = int(self.ev(a[1], s)); kind = a[2] if len(a) > 2 else "numeric"
        self.g[a[0]] = [0 if kind == "numeric" else ""] * n
    def c_set_layer(self, a, s): self.cur = int(self.ev(a[0], s))
    def c_clear_layer(self, a, s):
        n = int(self.ev(a[0], s)); self.layers[n] = {}
        self.burn = [b for b in self.burn if b[0] != n]
    def c_clear(self, a, s): self.layers = {}; self.cur = 0; self.burn = []
    def c_begin_frame(self, a, s):
        keep = a and self.ev(a[0], s)
        if not keep: self.layers = {}
        self.cur = 0; self.in_frame = True
    def c_end_frame(self, a, s):
        self.cur = 0; self.in_frame = False
        if self.frame in self.want: self.shots[self.frame] = self.compose()
        self.frame += 1
        self.burn = [b for b in self.burn if self.frame - b[4] < b[5]]
        if self.frame > self.maxf: raise _Stop()

    def compose(self):
        img = Image.new("RGB", (64, 64))
        bl = {}
        for b in self.burn:
            t = (self.frame - b[4]) / b[5]
            c = b[3] if b[6] != "fade" else tuple(int(v*(1-t)) for v in b[3])
            bl.setdefault(b[0], {})[(b[1], b[2])] = c
        for k in sorted(set(self.layers) | set(bl)):
            for d in (self.layers.get(k, {}), bl.get(k, {})):
                for (x, y), c in d.items():
                    if c is not None: img.putpixel((x, y), c)
        return img

    def put(self, x, y, c, burn=None, mode="instant"):
        x, y = int(x), int(y)
        if not (0 <= x < 64 and 0 <= y < 64): return
        if burn is not None and burn > 0:
            self.burn.append((self.cur, x, y, c, self.frame, max(1, burn*30/1000), mode)); return
        self.layers.setdefault(self.cur, {})[(x, y)] = c

    def _cb(self, a, s, i0):
        col = self.arg(a[i0], s)
        inten = self.ev(a[i0+1], s) if len(a) > i0+1 else 100
        return col, inten

    def c_plot(self, a, s):
        col, inten = self._cb(a, s, 2)
        burn = self.ev(a[4], s) if len(a) > 4 else None
        mode = a[5] if len(a) > 5 else "instant"
        self.put(self.ev(a[0], s), self.ev(a[1], s), rgb(col, inten), burn, mode)
    c_mplot = c_plot

    def line(self, x0, y0, x1, y1, c, burn=None, mode="instant"):
        x0, y0, x1, y1 = int(x0), int(y0), int(x1), int(y1)
        dx = abs(x1-x0); dy = -abs(y1-y0); sx = 1 if x0 < x1 else -1; sy = 1 if y0 < y1 else -1; e = dx+dy
        n = 0
        while True:
            self.put(x0, y0, c, burn, mode)
            if x0 == x1 and y0 == y1: break
            n += 1
            if n > 4000: break
            e2 = 2*e
            if e2 >= dy: e += dy; x0 += sx
            if e2 <= dx: e += dx; y0 += sy

    def c_draw_line(self, a, s):
        col, inten = self._cb(a, s, 4)
        burn = self.ev(a[6], s) if len(a) > 6 else None
        mode = a[7] if len(a) > 7 else "instant"
        self.line(*(self.ev(x, s) for x in a[:4]), rgb(col, inten), burn, mode)

    def c_draw_rectangle(self, a, s):
        x, y, w, h = (int(self.ev(v, s)) for v in a[:4])
        col, inten = self._cb(a, s, 4)
        filled = self.ev(a[6], s) if len(a) > 6 else False
        burn = self.ev(a[7], s) if len(a) > 7 else None
        mode = a[8] if len(a) > 8 else "instant"
        c = rgb(col, inten)
        for yy in range(y, y+h):
            for xx in range(x, x+w):
                if filled or yy in (y, y+h-1) or xx in (x, x+w-1): self.put(xx, yy, c, burn, mode)

    def c_draw_circle(self, a, s):
        cx, cy, r = (self.ev(v, s) for v in a[:3])
        col, inten = self._cb(a, s, 3)
        filled = self.ev(a[5], s) if len(a) > 5 else False
        burn = self.ev(a[6], s) if len(a) > 6 else None
        mode = a[7] if len(a) > 7 else "instant"
        c = rgb(col, inten); r = int(r); cx = int(cx); cy = int(cy)
        for yy in range(-r, r+1):
            for xx in range(-r, r+1):
                d = xx*xx + yy*yy
                if d <= r*r + r and (filled or d >= (r-1)*(r-1) + (r-1)): self.put(cx+xx, cy+yy, c, burn, mode)

    def c_draw_text(self, a, s):
        x, y = int(self.ev(a[0], s)), int(self.ev(a[1], s))
        val = self.arg(a[2], s)
        if isinstance(val, float) and val.is_integer(): val = int(val)
        txt = str(val)
        col, inten = self._cb(a, s, 5)
        align = a[8].strip() if len(a) > 8 else "LEFT"
        if not REAL:
            raise RuntimeError("draw_text needs tiny64_font.txt - pass --font PATH")
        glyphs = [REAL.get(ch, REAL.get(ch.upper(), ["000"]*5)) for ch in txt]
        w = sum(len(g[0]) + 1 for g in glyphs) - 1
        if align == "CENTER": x -= w // 2
        elif align == "RIGHT": x -= w
        c = rgb(col, inten)
        cx = x
        for g in glyphs:
            for ry, row in enumerate(g):
                for rx, b in enumerate(row):
                    if b == "1": self.put(cx + rx, y + ry, c)
            cx += len(g[0]) + 1
    def c_clear_text(self, a, s): pass

    # ---------- field_program / grid_program (numpy approximation) ----------
    def _np_env(self, scope, extra):
        if np is None:
            raise RuntimeError("field/grid programs need numpy: pip install numpy")
        env = dict(sin=np.sin, cos=np.cos, sqrt=lambda v: np.sqrt(np.maximum(v, 0)), atan2=np.arctan2,
                   floor=np.floor, abs=np.abs, pow=np.power, min=np.minimum, max=np.maximum,
                   clamp=np.clip, where=np.where, pi=math.pi)
        for k, v in self.g.items():
            if not isinstance(v, list): env[k] = v
        if scope:
            for k, v in scope.items():
                if not isinstance(v, list): env[k] = v
        env.update(extra)
        return env

    def _np_eval(self, expr, env):
        py = re.sub(r"\band\b", "&", expr); py = re.sub(r"\bor\b", "|", py)
        return eval(py, {"__builtins__": {}}, env)

    def _plot_field(self, mask, col, op):
        H, W = mask.shape
        col = np.broadcast_to(col, mask.shape); op = np.broadcast_to(op, mask.shape)
        for y in range(H):
            for x in range(W):
                if mask[y, x]:
                    c = rgb(int(round(float(col[y, x]))), float(op[y, x]))
                    self.put(x, y, c)

    def c_field_render(self, a, s):
        kind, body = self.programs[a[0].strip()]
        spec, value, i = {}, [], 0
        while i < len(body):
            l = body[i].strip()
            if l.startswith("value"):
                i += 1
                while body[i].strip() != "}":
                    value.append(body[i].strip()); i += 1
            elif l:
                k, _, rest = l.partition(" ")
                spec[k] = rest.strip()
            i += 1
        n = int(self.ev(spec.get("size", "64"), s))
        gy, gx = np.mgrid[0:n, 0:n].astype(float)
        sx, sy = [x.strip() for x in spec["sites"].split(",")]
        xs, ys = self.g[sx], self.g[sy]
        ws = self.g[spec["weights"]] if "weights" in spec else [1] * len(xs)
        env = self._np_env(s, dict(grid_x=gx, grid_y=gy))
        def sum_sites_factory(src):
            def ss(_unused=None):
                tot = np.zeros_like(gx)
                for X, Y, Wt in zip(xs, ys, ws):
                    dx, dy = gx - X, gy - Y
                    e2 = dict(env, dx=dx, dy=dy, dist2=dx*dx+dy*dy, weight=Wt, phase=0, active=1)
                    tot = tot + self._np_eval(src, e2)
                return tot
            return ss
        last = None
        for line in value:
            name, _, expr = line.partition("=")
            name = name.strip(); expr = expr.strip()
            m = re.match(r"sum_sites\((.*)\)$", expr)
            if m:
                val = sum_sites_factory(m.group(1))()
            else:
                val = self._np_eval(expr, env)
            env[name] = val + np.zeros_like(gx); last = name
        env["v_sum"] = env[last]
        if "v_iter" not in env: env["v_iter"] = env[last]
        if spec.get("signed") == "true":
            v = env[last]; sc = float(self.ev(spec.get("intensity_scale", "50"), s))
            pc = self.ev(spec.get("peak_color", "white"), s) if spec.get("peak_color", "").startswith("v_") else spec.get("peak_color", "white")
            tc = self.ev(spec.get("trough_color", "blue"), s) if spec.get("trough_color", "").startswith("v_") else spec.get("trough_color", "blue")
            for y in range(n):
                for x in range(n):
                    val = float(v[y, x]); inten = min(abs(val) * sc, 100)
                    if inten >= 1: self.put(x, y, rgb(pc if val > 0 else tc, inten))
            return
        mask = self._np_eval(spec.get("plot_if", "1 > 0"), env)
        col = self._np_eval(spec.get("color", "50"), env)
        op = self._np_eval(spec.get("opacity", "80"), env)
        self._plot_field(np.broadcast_to(mask, gx.shape), col, op)

    def c_grid_fill(self, a, s):
        arr = self.g[a[0].strip()]; v = self.ev(a[1], s)
        for i in range(len(arr)): arr[i] = v
    def c_grid_reset(self, a, s): pass

    def c_grid_step(self, a, s):
        kind, body = self.programs[a[0].strip()]
        spec, steps, draw, i = {}, {}, [], 0
        while i < len(body):
            l = body[i].strip()
            m = re.match(r"step\s+(v_\w+)\s*\{", l)
            if m:
                i += 1; lines = []
                while body[i].strip() != "}":
                    lines.append(body[i].strip()); i += 1
                steps[m.group(1)] = lines
            elif l.startswith("draw"):
                i += 1
                while body[i].strip() != "}":
                    draw.append(body[i].strip()); i += 1
            elif l:
                k, _, rest = l.partition(" "); spec[k] = rest.strip()
            i += 1
        n = int(self.ev(spec["size"], s))
        gy, gx = np.mgrid[0:n, 0:n].astype(float)
        for fld, lines in steps.items():
            F = np.array(self.g[fld], dtype=float).reshape(n, n)
            def below_avg(_f, F=F):
                P = np.pad(F, 1, mode="edge")
                return (P[2:, 0:-2] + P[2:, 1:-1] + P[2:, 2:]) / 3.0
            env = self._np_env(s, dict(grid_x=gx, grid_y=gy, at=lambda _f, F=F: F, below_avg=below_avg,
                                       random_field=lambda lo, hi: np.random.uniform(lo, hi, (n, n))))
            env[fld] = F
            for line in lines:
                name, _, expr = line.partition("=")
                env[name.strip()] = self._np_eval(expr.strip(), env) + np.zeros((n, n))
            new = env[fld + "_next"]
            self.g[fld][:] = list(new.flatten())
        for d in draw:
            if d.startswith("fire_field"):
                F = np.array(self.g[d.split()[1]], dtype=float).reshape(n, n)
                for y in range(n):
                    for x in range(n):
                        h = F[y, x]
                        if h > 3:
                            t = min(h / 100.0, 1.0)
                            r = int(255 * min(1, t * 2.2)); gg = int(255 * max(0, min(1, (t - 0.35) * 2))); b = int(255 * max(0, (t - 0.85) * 4))
                            self.put(x, y, (r, gg, min(b, 255)))
    def c_print(self, a, s): pass

    def c_draw_ellipse(self, a, s):
        cx, cy, rx, ry = (self.ev(v, s) for v in a[:4])
        col, inten = self._cb(a, s, 4)
        filled = self.ev(a[6], s) if len(a) > 6 else False
        c = rgb(col, inten); rx = max(int(rx), 1); ry = max(int(ry), 1)
        for yy in range(-ry, ry+1):
            for xx in range(-rx, rx+1):
                d = (xx/rx)**2 + (yy/ry)**2
                if d <= 1.0 and (filled or d >= 0.7): self.put(int(cx)+xx, int(cy)+yy, c)

    def c_draw_polygon(self, a, s):
        cx, cy, r, n = (self.ev(v, s) for v in a[:4])
        col, inten = self._cb(a, s, 4)
        rot = self.ev(a[6], s) if len(a) > 6 else 0
        c = rgb(col, inten)
        pts = [(cx + r*math.cos(math.radians(rot + 360*k/n - 90)), cy + r*math.sin(math.radians(rot + 360*k/n - 90))) for k in range(int(n))]
        for k in range(int(n)): self.line(*pts[k], *pts[(k+1) % int(n)], c)


class _Scope(dict):
    def __init__(self, sim, local):
        self.sim, self.local = sim, local
    def __getitem__(self, k):
        if self.local is not None and k in self.local: return self.local[k]
        if k in self.sim.g: return self.sim.g[k]
        if k in self.sim.fn: return self.sim.fn[k]
        if k in KEYWORDS: return KEYWORDS[k]
        if k.lower() in NAMED: return k.lower()
        raise NameError(k)

class _Stop(Exception): pass
class _Break(Exception): pass

def main():
    ap = argparse.ArgumentParser(description="Preview a Pixil .pix script offline.")
    ap.add_argument("script", help="path to the .pix script")
    ap.add_argument("frames", nargs="*", type=int, help="frame numbers to capture (30 per second)")
    ap.add_argument("-o", "--out", help="output file (default: <script>.png or .gif)")
    ap.add_argument("--gif", metavar="START:END[:STEP]", help="write an animated GIF of this frame range")
    ap.add_argument("--seed", type=int, default=7, help="random seed (change it to see other random outcomes)")
    ap.add_argument("--scale", type=int, default=8, help="pixel size of each LED in the output (default 8)")
    ap.add_argument("--font", help="path to tiny64_font.txt (found automatically if inside the repo)")
    args = ap.parse_args()

    font = find_font(args.script, args.font)
    if font:
        load_font(font)
    src = open(args.script).read()
    base = os.path.splitext(os.path.basename(args.script))[0]

    if args.gif:
        parts = [int(x) for x in args.gif.split(":")]
        start, end = parts[0], parts[1]
        step = parts[2] if len(parts) > 2 else 1
        frames = list(range(start, end + 1, step))
        shots = Sim(src, frames, seed=args.seed).run()
        imgs = [shots[f].resize((64 * args.scale, 64 * args.scale), Image.NEAREST) for f in frames if f in shots]
        out = args.out or base + ".gif"
        imgs[0].save(out, save_all=True, append_images=imgs[1:], duration=int(1000 * step / 30), loop=0)
        print(f"wrote {out}: {len(imgs)} frames")
        return

    frames = args.frames or [30, 300, 900]
    shots = Sim(src, frames, seed=args.seed).run()
    sz, gap = 64 * args.scale, 8
    strip = Image.new("RGB", (len(frames) * (sz + gap) - gap, sz), (20, 20, 20))
    for i, f in enumerate(frames):
        if f in shots:
            strip.paste(shots[f].resize((sz, sz), Image.NEAREST), (i * (sz + gap), 0))
    out = args.out or base + ".png"
    strip.save(out)
    print(f"wrote {out}: frames {sorted(shots)}")


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as ex:
        print("pixsim error:", ex, file=sys.stderr)
        sys.exit(1)
