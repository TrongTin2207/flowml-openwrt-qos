import json, random, glob
random.seed(5); S = {}
for f in ("train_c", "train_d", "train_f", "train_i", "train2", "off1"):
    for x in json.load(open(f"/home/user/vnpt/experiments/board_classifier/scenarios/{f}.json")): S.setdefault(x["id"].lstrip("o_"), x)
A = list(S.values()); vid = [x for x in A if x.get("urls") and any(k in x["id"] for k in ("_ff_", "yt", "tt", "vtv", "vim", "short"))]; web = [x for x in A if x.get("urls") and "_w_" in x["id"]]; random.shuffle(vid); random.shuffle(web)
DL = [["https://releases.ubuntu.com/24.04/ubuntu-24.04.5-live-server-amd64.iso", 60, None], ["https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.6.47.tar.xz", 50, None], ["https://dl.google.com/go/go1.22.5.windows-amd64.zip", 50, "1500k"], ["https://github.com/git-for-windows/git/releases/download/v2.46.0.windows.1/Git-2.46.0-64-bit.exe", 50, None], ["https://huggingface.co/openai-community/gpt2/resolve/main/model.safetensors", 60, "4M"], ["https://download.geofabrik.de/asia/vietnam-latest.osm.pbf", 60, None], ["https://nodejs.org/dist/v20.11.0/node-v20.11.0-win-x64.zip", 50, None], ["https://releases.ubuntu.com/22.04/ubuntu-22.04.5-live-server-amd64.iso", 60, "3M"], ["https://awscli.amazonaws.com/awscli-exe-linux-x86_64.zip", 45, None], ["https://geo.mirror.pkgbuild.com/iso/latest/archlinux-x86_64.iso", 60, None]]
out = []
for i in range(24):
    x = dict((vid if i % 4 else web)[i]); x["id"] = f"wn{i}_" + x["id"]; x["secs"] = min(x["secs"], 45); x["curl"] = []; out.append(x)
    if i % 2: out.append({"id": f"wd{i}", "split": "known", "urls": [], "secs": 1, "env": {}, "curl": random.sample(DL, 2 if i % 3 else 1)})
json.dump(out, open("data/win.json", "w")); print(len(out), [x["id"] for x in out][:20])
