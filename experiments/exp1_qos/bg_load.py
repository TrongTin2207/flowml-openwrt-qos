#!/usr/bin/env python3
"""bg_load.py SECONDS LOG [N_DOWNLOAD] [N_WEB] -- runs ON pi42: best-effort traffic from the Internet, without a pause.
N_DOWNLOAD workers each download one large file after another; N_WEB workers each open one web page after another
(the page and the files it links, like a browser without rendering) with 1-4 s between pages.
One LOG line per transfer: kind start end local_port remote_ip bytes http_code url"""
import sys, time, subprocess, threading, random, re, urllib.parse
secs, log = float(sys.argv[1]), open(sys.argv[2], "a"); nd = int(sys.argv[3]) if len(sys.argv) > 3 else 12; nw = int(sys.argv[4]) if len(sys.argv) > 4 else 2
end = time.time() + secs; lk = threading.Lock()
BIG = ["https://speed.cloudflare.com/__down?bytes=90000000", "https://proof.ovh.net/files/1Gb.dat", "https://ash-speed.hetzner.com/1GB.bin",
       "https://releases.ubuntu.com/24.04/ubuntu-24.04.3-desktop-amd64.iso", "https://cdimage.debian.org/debian-cd/current/amd64/iso-dvd/debian-13.2.0-amd64-DVD-1.iso",
       "https://mirror.bizflycloud.vn/ubuntu-releases/24.04/ubuntu-24.04.3-live-server-amd64.iso", "https://download.fedoraproject.org/pub/fedora/linux/releases/43/Workstation/x86_64/iso/Fedora-Workstation-Live-43-1.6.x86_64.iso"]
WEB = ["https://vnexpress.net", "https://tuoitre.vn", "https://thanhnien.vn", "https://dantri.com.vn", "https://www.wikipedia.org", "https://vietnamnet.vn",
       "https://www.bbc.com", "https://genk.vn", "https://soha.vn", "https://www.24h.com.vn", "https://cafef.vn", "https://github.com/torvalds/linux"]
UA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0 Safari/537.36"
def curl(kind, u, maxs, body=False):
    left = end - time.time()
    if left <= 1: return ""
    t = time.time(); p = subprocess.run(["curl", "-4", "-sL", "--compressed", "-A", UA, "-m", str(int(min(maxs, left))), "-o", "-" if body else "/dev/null",
        "-w", "\n%{local_port} %{remote_ip} %{size_download} %{http_code}", u], capture_output=True)
    out = p.stdout.rsplit(b"\n", 1); w = out[-1].decode()
    with lk: log.write(f"{kind} {t:.2f} {time.time():.2f} {w} {u}\n"); log.flush()
    return out[0].decode("utf8", "replace") if body and len(out) > 1 else w
def down(i):
    r = random.Random(i); bad = {}
    while time.time() < end - 1:
        u = r.choice([x for x in BIG if bad.get(x, 0) < 2] or BIG); w = curl("download", u, 3600).split()
        if len(w) < 4 or int(w[2]) < 1000000: bad[u] = bad.get(u, 0) + 1; time.sleep(1)      # refused or tiny answer: use the other sources
def web(i):
    r = random.Random(100 + i)
    while time.time() < end - 1:
        u = r.choice(WEB); h = curl("page", u, 20, True); a = re.findall(r'(?:src|href)="(https?://[^"]+\.(?:js|css|png|jpg|jpeg|webp|woff2)[^"]*)"', h)[:25]
        th = [threading.Thread(target=curl, args=("asset", x, 15)) for x in a]
        for k in range(0, len(th), 6):
            [t.start() for t in th[k:k + 6]]; [t.join() for t in th[k:k + 6]]
        time.sleep(r.uniform(1, 4))
T = [threading.Thread(target=down, args=(i,)) for i in range(nd)] + [threading.Thread(target=web, args=(i,)) for i in range(nw)]
[t.start() for t in T]; [t.join() for t in T]
