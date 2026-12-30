"""Doi model RFB1 cua lab sang dang cho kernel (RFK1): nguong so nguyen + gia tri la x 2^30.
Dung: python3 -I rf_export.py <model.bin> <out.rfk>
Dinh dang RFK1 (little endian):
  "RFK1" | u32 n_trees | u32 n_nodes | u32 root[16] |
  n_nodes x struct rf_node { i32 feat, i32 left, i32 right, u32 pad, i64 thr, u32 val[5], u32 pad2 }  (48 byte)
"""
import sys, struct, numpy as np
sys.path.insert(0, '/home/claude/kml')
import rf_common as rc
import emul

def export(model_path, out_path):
    m = rc.RFB1(model_path)
    assert m.nc == 5 and m.nf == 20 and m.n == 64 and m.nt <= 16
    thr = emul.int_thresholds(m)
    roots, nodes = [], []
    base = 0
    for t, (fe, th, le, ri, va) in enumerate(m.trees):
        roots.append(base)
        for n in range(len(fe)):
            if fe[n] >= 0:
                nodes.append((int(fe[n]), base + int(le[n]), base + int(ri[n]), int(thr[t][n]), (0,) * 5))
            else:
                q = tuple(int(round(float(p) * (1 << 30))) for p in va[n])
                nodes.append((-1, -1, -1, 0, q))
        base += len(fe)
    assert base <= 65536
    with open(out_path, 'wb') as f:
        f.write(b'RFK1'); f.write(struct.pack('<II', m.nt, base))
        f.write(struct.pack('<16I', *(roots + [0] * (16 - len(roots)))))
        for feat, l, r, th, q in nodes:
            f.write(struct.pack('<iiiIq5II', feat, l, r, 0, th, *q, 0))
    return m, thr, roots, nodes

if __name__ == '__main__':
    m, thr, roots, nodes = export(sys.argv[1], sys.argv[2])
    print('trees', m.nt, 'nodes', len(nodes), 'bytes', 4 + 8 + 64 + 48 * len(nodes))
