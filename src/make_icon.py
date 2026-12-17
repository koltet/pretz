# Pretzel icon: one rope in a single flat colour; where a strand passes over another, a small gap is cut
# out of the strand below. Writes a PNG-in-ICO plus previews.
import math, struct, zlib, sys

def catmull(pts, n=24):
    out = []
    P = [pts[0]] + pts + [pts[-1]]
    for i in range(1, len(P) - 2):
        p0, p1, p2, p3 = P[i-1], P[i], P[i+1], P[i+2]
        for k in range(n):
            t = k / n; t2 = t*t; t3 = t2*t
            out.append(tuple(0.5*(2*p1[j] + (-p0[j]+p2[j])*t + (2*p0[j]-5*p1[j]+4*p2[j]-p3[j])*t2 + (-p0[j]+3*p1[j]-3*p2[j]+p3[j])*t3) for j in (0, 1)))
    out.append(pts[-1])
    return out

# Arm A: left tip (resting on the belly) up through the twist. Main: right lobe, round the belly, left lobe.
# Arm B: down from the left lobe through the twist (over arm A) to the right tip (resting on the belly).
def fit(pts): return [(0.5 + (x - 0.5) * 0.84, 0.5 + (y - 0.52) * 0.84) for x, y in pts]
armA = fit([(0.30, 0.79), (0.40, 0.64), (0.50, 0.52), (0.60, 0.40), (0.66, 0.31)])
main = fit([(0.66, 0.31), (0.70, 0.25), (0.78, 0.18), (0.91, 0.24), (0.95, 0.42), (0.90, 0.62), (0.76, 0.80),
            (0.50, 0.89), (0.24, 0.80), (0.10, 0.62), (0.05, 0.42), (0.09, 0.24), (0.22, 0.18), (0.30, 0.25), (0.34, 0.31)])
armB = fit([(0.34, 0.31), (0.40, 0.40), (0.50, 0.52), (0.60, 0.64), (0.70, 0.79)])
segs = []  # (a, b, z)
for pts, z in ((catmull(armA), 2), (catmull(main), 1), (catmull(armB), 3)):
    segs += [(pts[i], pts[i+1], z) for i in range(len(pts) - 1)]
path = catmull(main)
JOIN = {2: armA[-1], 3: armB[0]}
W = 0.064  # half-width of the rope

def seg_dist(px, py, a, b):
    dx, dy = b[0]-a[0], b[1]-a[1]
    L = dx*dx + dy*dy or 1e-12
    t = max(0.0, min(1.0, ((px-a[0])*dx + (py-a[1])*dy) / L))
    x, y = a[0] + t*dx - px, a[1] + t*dy - py
    return math.sqrt(x*x + y*y)

COLOR = (246, 216, 128)  # Pretzel's accent (soft butter yellow)

def solid(px, py, G):
    """True where the single-colour mark is filled. A strand passing over another is cut out of the one
    below by a gap of G, which is what shows the over/under in one flat colour."""
    best = {}
    for a, b, z in segs:
        if abs(px - a[0]) > 0.25 or abs(py - a[1]) > 0.25: continue
        d = seg_dist(px, py, a, b)
        if d < W + G and d < best.get(z, 9): best[z] = d
    inside = [z for z, d in best.items() if d < W]
    if not inside: return False
    top = max(inside)
    for z, d in best.items():
        if z <= top or d < W: continue
        # In the gap ring of a strand above: cut, except where an arm runs into the main rope (same strand).
        if top == 1 and z in JOIN:
            jx, jy = JOIN[z]
            if (px - jx)**2 + (py - jy)**2 < (1.6 * W)**2: continue
        return False
    return True

def salt_points():
    pts = []
    for f in (0.10, 0.28, 0.45, 0.55, 0.72, 0.90):
        idx = int(f * (len(path) - 1))
        (x0, y0), (x1, y1) = path[idx], path[min(idx + 1, len(path) - 1)]
        nx, ny = -(y1 - y0), x1 - x0
        n = math.hypot(nx, ny) or 1
        side = 0.025 if f < 0.5 else -0.025
        pts.append((x0 + nx/n*side, y0 + ny/n*side - 0.012))
    return pts
SALT = salt_points()

def shade(d):
    u = d / W
    if u > 0.80: return (92, 48, 18)                   # crust outline
    k = math.sqrt(max(0.0, 1 - (u/0.80)**2))            # cylinder
    base = (176, 98, 36); hi = (240, 170, 84)
    c = tuple(int(base[j] + (hi[j] - base[j]) * k) for j in range(3))
    return c

def render(S):
    ss = 4 if S <= 64 else 3
    G = max(0.022, 0.9 / S)
    rows = []
    for y in range(S):
        row = bytearray()
        for x in range(S):
            a = 0
            for sy in range(ss):
                for sx in range(ss):
                    a += solid((x + (sx + 0.5)/ss) / S, (y + (sy + 0.5)/ss) / S, G)
            row += bytes(COLOR) + bytes((255 * a // (ss * ss),)) if a else bytes(4)
        rows.append(bytes(row))
    raw = b''.join(b'\0' + r for r in rows)
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', S, S, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')

sizes = [16, 20, 24, 32, 40, 48, 64, 256]
pngs = {s: render(s) for s in sizes}
hdr = struct.pack('<HHH', 0, 1, len(sizes)); off = 6 + 16*len(sizes); ent = b''
for s in sizes:
    p = pngs[s]; ent += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(p), off); off += len(p)
open(sys.argv[1], 'wb').write(hdr + ent + b''.join(pngs[s] for s in sizes))
for s in (256, 32, 16): open(sys.argv[2] + '_%d.png' % s, 'wb').write(pngs[s])
