#!/usr/bin/env python3
"""analyze_app.py RUN_DIR... -- the application flows of runs made with APP=... (run_inet.sh), one line per flow.

Which flows are "the application": flows from the pi that began during the run, were not opened by the load generator
(client.csv), and
  voice, rtvideo: UDP to port 10000 (the Jitsi bridge) with at least 20 kB sent -- one per run (the other
                  participant is on the lab server, not behind the board);
  vstream:        to a server the page fetched video segments from (the names the player requested, as app.sh logged
                  them with their addresses), with at least 300 kB received. The page's other connections (scripts,
                  pictures) are not video and are left out;
  game:           TCP to the game server the page named (its WebSocket), one flow per game played.
Addresses and ports are used here only to pick the flows to score; the classifier never sees them.
Truth label: vstream -> VStream, voice -> Voice, rtvideo -> RTVideo, game -> Game.
Per flow: the kernel's own label, every label the board gave with the age of the flow at that moment, and the last one."""
import json, sys, os, re
TRUTH = {"vstream": "VStream", "voice": "Voice", "rtvideo": "RTVideo", "game": "Game"}
PI = "192.168.50.2"
rows = []
# the video CDN's name gives other addresses from one lookup to the next, and the lookup in app.log is not always the one the
# browser got: so the addresses seen for a name in any of the runs given count for all of them
POOL = {}
for d in sys.argv[1:]:
    if os.path.exists(f"{d}/app.log"):
        for l in open(f"{d}/app.log"):
            if l.startswith("MEDIA "): POOL.setdefault(l.split()[1], set()).update(l.split()[2:])
for d in sys.argv[1:]:
    meta = dict(kv.split("=", 1) for kv in open(f"{d}/meta.txt").read().split() if "=" in kv)
    app = meta.get("app", "none")
    if app not in TRUTH: continue
    gen = {(l.split(",")[1], l.split(",")[4]) for l in open(f"{d}/client.csv") if l[:1].isdigit()}
    media = {ip for l in open(f"{d}/app.log") if l.startswith("MEDIA ") for ip in POOL[l.split()[1]]}
    if app in ("vstream", "game") and not media: print(f"{d}: no MEDIA lines in app.log, skipped", file=sys.stderr); continue
    ev = {}
    for l in open(f"{d}/events.jsonl"):
        try: e = json.loads(l)
        except ValueError: continue
        ev.setdefault(e["flow"]["fid"], []).append(e)
    final = {}
    for l in open(f"{d}/flows"):
        p = l.split()
        if len(p) > 8 and p[0].isdigit():
            m = re.search(r"up=(\d+) dn=(\d+)", l); final[int(p[0])] = (p[6], int(m.group(1)), int(m.group(2)))
    for fid, es in ev.items():
        f0 = es[0]["flow"]; cl = [e for e in es if e["event"] == "CLASSIFIED"]
        if not cl or not f0["src"].startswith(PI + ":"): continue
        c0 = cl[0]["flow"]
        if c0["n_recap"] != 0 or c0["age_ms"] > 60000: continue                      # older than this run
        sport, dip = f0["src"].split(":")[1], f0["dst"].rsplit(":", 1)[0]
        if (sport, dip) in gen: continue
        up = max([e["flow"]["bytes_up"] for e in es] + [final.get(fid, ("", 0, 0))[1]])
        dn = max([e["flow"]["bytes_down"] for e in es] + [final.get(fid, ("", 0, 0))[2]])
        if app == "vstream":
            if dip not in media or dn < 300_000: continue
        elif app == "game":
            if dip not in media or f0["proto"] != "tcp": continue
        elif not (f0["proto"] == "udp" and f0["dst"].endswith(":10000") and up >= 20000): continue
        hist = []
        for e in cl:
            f = e["flow"]
            if not hist or hist[-1][1] != f["cls"]: hist.append((f["age_ms"], f["cls"], f["conf"], f["source"]))
        last = final.get(fid, (hist[-1][1],))[0]
        if last == "-": last = hist[-1][1]
        t = TRUTH[app]; right = [h[0] for h in hist if h[1] == t]
        rows.append((app, int(float(meta["fps"])), os.path.basename(d), f0["proto"], f0["dst"], up, dn, c0["k_cls"], c0["k_conf"], hist, last, t, right[0] if right else None))
print("| app (truth) | background flows/s | flow | sent / received kB | kernel alone | labels given: age -> label conf% (who) | first right after | last label |")
print("|---|---|---|---|---|---|---|---|")
for app, fps, run, proto, dst, up, dn, kc, kp, hist, last, t, fr in sorted(rows):
    h = "; ".join(f"{a / 1000:.1f} s -> {c} {p}% ({s})" for a, c, p, s in hist)
    print(f"| {app} ({t}) | {fps} | {proto} {dst} | {up // 1000} / {dn // 1000} | {kc} {kp}% | {h} | {'never' if fr is None else f'{fr / 1000:.1f} s'} | {last}{'' if last == t else ' (wrong)'} |")
n = len(rows); print(f"\n{n} application flows; first label right {sum(1 for r in rows if r[9][0][1] == r[11])}, right at some time {sum(1 for r in rows if r[12] is not None)}, last label right {sum(1 for r in rows if r[10] == r[11])}")
