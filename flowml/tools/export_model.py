#!/usr/bin/env python3
"""Export a sklearn RandomForest (models/*.pkl + *.json) to a flowml model blob.

  export_model.py MODEL.pkl OUT.blob [--ver N] [--prio Class=UP:DOWN ...] [--max-trees T]

Feature values in the kernel are fixed point (FLOWML_FP bits) in bytes / us / pps / ratio,
so thresholds are rescaled here (IAT features: seconds -> us). Trees are laid out in
preorder (left child = node + 1). Leaves hold the class distribution as votes 0..255.
"""
import sys, json, pickle, struct, argparse
import numpy as np

FP = 32
OP = dict(MIN=0, MAX=1, MEAN=2, STD=3, PCTL=4, SKEW=5, KURT=6, COUNT=7, SUM=8, RAW=9,
          UP_RATIO=10, UP_BYTES_RATIO=11, RATE=12)
Q_SIZE, Q_IAT = 0, 1
# feature name -> (op, qty, dir, arg, threshold scale)
def stats8(prefix, qty, scale):
    return {f"{prefix}_min": (OP["MIN"], qty, 0, 0, scale), f"{prefix}_max": (OP["MAX"], qty, 0, 0, scale),
            f"{prefix}_mean": (OP["MEAN"], qty, 0, 0, scale), f"{prefix}_std": (OP["STD"], qty, 0, 0, scale),
            f"{prefix}_q25": (OP["PCTL"], qty, 0, 25, scale), f"{prefix}_q75": (OP["PCTL"], qty, 0, 75, scale),
            f"{prefix}_skew": (OP["SKEW"], qty, 0, 0, 1), f"{prefix}_kurt": (OP["KURT"], qty, 0, 0, 1)}
FEATS = {**stats8("len", Q_SIZE, 1), **stats8("iat", Q_IAT, 1e6),
         "fwd_ratio": (OP["UP_RATIO"], 0, 0, 0, 1), "fwd_bytes_ratio": (OP["UP_BYTES_RATIO"], 0, 0, 0, 1),
         "duration": (OP["SUM"], Q_IAT, 0, 0, 1e6), "rate": (OP["RATE"], 0, 0, 0, 1)}
# default skb->priority per class: tc classid 1:<minor>, same on the WAN and the LAN qdisc
DEFAULT_PRIO = {"Voice": 0x10010, "Game": 0x10010, "RTVideo": 0x10020, "VStream": 0x10030, "Background": 0x10040}

def align8(b):
    return b + bytes((-len(b)) % 8)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pkl"); ap.add_argument("out")
    ap.add_argument("--ver", type=int, default=1)
    ap.add_argument("--prio", action="append", default=[], help="Class=UP:DOWN (hex classid, e.g. 1:10 or 0x10010)")
    ap.add_argument("--max-trees", type=int, default=0, help="keep only the first T trees")
    ap.add_argument("--size-off", type=int, default=14, help="added to the L3 length (model trained on frame length)")
    a = ap.parse_args()

    m = pickle.load(open(a.pkl, "rb"))
    if isinstance(m, dict): m = m.get("model", m)
    meta = json.load(open(a.pkl.replace(".pkl", ".json")))
    classes, names, N = meta["classes"], meta["features"], int(meta["N"])
    prio = {c: (DEFAULT_PRIO.get(c, 0), DEFAULT_PRIO.get(c, 0)) for c in classes}
    def classid(s):
        if ":" in s: mj, mn = s.split(":"); return (int(mj, 16) << 16) | int(mn, 16)
        return int(s, 0)
    for p in a.prio:
        c, v = p.split("="); up, dn = (v.split("/") + [v])[:2] if "/" in v else (v, v)
        prio[c] = (classid(up), classid(dn))

    est = m.estimators_[: a.max_trees] if a.max_trees else m.estimators_
    roots, nodes, leaves = [], [], []          # nodes: (thr_fixed, right, feat)
    for e in est:
        t = e.tree_; roots.append(len(nodes))
        # iterative preorder; sklearn already stores trees this way, but do not rely on it
        stack = [(0, None)]
        while stack:
            i, fix = stack.pop()
            me = len(nodes)
            if fix is not None: nodes[fix][1] = me
            if t.children_left[i] == -1:
                v = t.value[i][0]; p = v / v.sum()
                nodes.append([0, len(leaves), 0xff]); leaves.append(np.rint(p * 255).astype(np.uint8))
            else:
                scale = FEATS[names[t.feature[i]]][4]
                thr = int(np.clip(np.floor(float(t.threshold[i]) * scale * (1 << FP)), -2**62, 2**62))
                nodes.append([thr, 0, int(t.feature[i])])
                stack.append((t.children_right[i], me))      # right visited after the whole left subtree
                stack.append((t.children_left[i], None))     # left = me + 1
    hdr_len = 48
    feat_b = align8(b"".join(struct.pack("<4B", *FEATS[n][:4]) for n in names))
    cls_b = align8(b"".join(struct.pack("<12sII", c.encode()[:11], *prio[c]) for c in classes))
    root_b = align8(struct.pack(f"<{len(roots)}I", *roots))
    node_b = align8(b"".join(struct.pack("<qIB3x", *n) for n in nodes))
    leaf_b = np.stack(leaves).tobytes()
    total = hdr_len + len(feat_b) + len(cls_b) + len(root_b) + len(node_b) + len(leaf_b)
    hdr = struct.pack("<IHBBHHHhIIII16x", 0x4c4d4c46, 1, 1, len(classes), len(names), N, a.ver, a.size_off,
                      len(roots), len(nodes), len(leaves), total)
    assert len(hdr) == hdr_len
    open(a.out, "wb").write(hdr + feat_b + cls_b + root_b + node_b + leaf_b)
    print(f"{a.out}: N={N} trees={len(roots)} nodes={len(nodes)} leaves={len(leaves)} bytes={total} ver={a.ver}")
    for c in classes: print(f"  {c:12s} prio_up={prio[c][0]:#x} prio_down={prio[c][1]:#x}")

if __name__ == "__main__":
    main()
