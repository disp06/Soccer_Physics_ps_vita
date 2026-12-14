# Repaints the red team's "W" key icon in the atlas as a PlayStation triangle.
import sys
from PIL import Image
import numpy as np

D = sys.argv[1]
im = Image.open(D + '/atlas0.png').convert('RGBA')
W, H = im.size
px = np.array(im)
sp = {}
for l in open(D + '/sprites.txt'):
    v = l.split()
    sp[v[1]] = ([float(x) for x in v[2:10]], [float(x) for x in v[10:18]])

for name in ['button2', 'button2pressed']:
    pos, uv = sp[name]
    P = np.array(pos).reshape(4, 2); U = np.array(uv).reshape(4, 2)
    # affine map uv -> pos from three corners
    A = np.hstack([U[:3], np.ones((3, 1))])
    M = np.linalg.solve(A, P[:3])          # [u v 1] @ M = pos
    us, vs = U[:, 0], U[:, 1]
    x0, x1 = int(round(us.min() * W)), int(round(us.max() * W))
    y0, y1 = int(round((1 - vs.max()) * H)), int(round((1 - vs.min()) * H))
    region = px[y0:y1, x0:x1]
    red = (region[:, :, 0] > 200) & (region[:, :, 1] < 120) & (region[:, :, 3] > 200)
    ys, xs = np.nonzero(red)
    letter = region[ys[0], xs[0]].copy()
    # background = most common light pixel
    light = region[(region[:, :, 0] > 200) & (region[:, :, 1] > 200) & (region[:, :, 3] > 200)]
    cols, cnt = np.unique(light.reshape(-1, 4), axis=0, return_counts=True)
    bg = cols[cnt.argmax()]
    region[red] = bg
    # letter bbox in display space
    def disp(ix, iy):
        u = (x0 + ix + 0.5) / W; v = 1 - (y0 + iy + 0.5) / H
        return np.array([u, v, 1.0]) @ M
    pts = np.array([disp(x, y) for y, x in zip(ys, xs)])
    cx, cy = pts[:, 0].mean(), pts[:, 1].mean()
    size = max(np.ptp(pts[:, 0]), np.ptp(pts[:, 1])) * 1.05
    tri = np.array([[cx, cy + size * 0.55], [cx - size * 0.58, cy - size * 0.45], [cx + size * 0.58, cy - size * 0.45]])
    texel = size / 14.0
    def edge_dist(p):
        d = []
        inside = True
        for i in range(3):
            a, b = tri[i], tri[(i + 1) % 3]
            e = b - a; n = np.array([e[1], -e[0]]); n /= np.linalg.norm(n)
            c = tri[(i + 2) % 3]
            if np.dot(c - a, n) > 0: n = -n
            s = np.dot(p - a, n)   # >0 outside
            if s > 0: inside = False
            d.append(-s)
        return inside, min(d)
    for iy in range(region.shape[0]):
        for ix in range(region.shape[1]):
            p = disp(ix, iy)[:2]
            inside, dmin = edge_dist(p)
            if inside and dmin < texel * 2.2:
                region[iy, ix] = letter
    px[y0:y1, x0:x1] = region

Image.fromarray(px).save(D + '/atlas0.png')
print('patched')
