"""Sơ đồ thiết kế flowml theo design/flowml_design.md (2026-12-20):
model kernel (flowml_policy.ko) + model userspace (flowml-off), capture 32 gói -> nhãn -> QoS -> PPE offload -> xét lại theo bộ đếm.
Chạy: python3 gen_flowml_design.py  -> flowml_design.svg 
PNG: firefox --headless --window-size=1240,1290 --screenshot flowml_design.png file://$PWD/flowml_design.svg"""
W, H = 1240, 1290
o = []


def T(x, y, s, cls="", a="mid"):
    s = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    o.append(f'<text class="{(a+" "+cls).strip()}" x="{x}" y="{y}">{s}</text>')


def R(x, y, w, h, cls, rx=4):
    o.append(f'<rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}"/>')


def A(d, cls="flow", m="ah"):
    o.append(f'<path class="{cls}" d="{d}" marker-end="url(#{m})"/>')


def box(x, y, w, h, cls, title, lines=(), tcls="b"):
    R(x, y, w, h, cls)
    T(x + w / 2, y + 18, title, tcls)
    for i, l in enumerate(lines):
        T(x + w / 2, y + 34 + i * 14, l, "s")


# ---------------- title
T(20, 30, "flowml: capture 32 gói → model kernel / userspace → QoS → PPE offload → xét lại theo bộ đếm", "h", "")
T(20, 48, "vnpt-2 / vnpt-3 (IPQ5332, kernel 6.6.47) · 5 nhãn: Other, Game, RTVideo, VStream, Voice · chi tiết: flowml_design.md", "s", "")

# ---------------- 1. datapath
T(20, 82, "1. Đường dữ liệu (gói chỉ lên CPU khi flow chưa ở OFFLOADED)", "h2", "")
y = 100; bh = 56
st = [("Gói vào", ["eth0.x / eth1 / wifi"], "blk"),
      ("conntrack", ["+ NAT"], "blk"),
      ("Định tuyến", ["gói chuyển tiếp"], "blk"),
      ("HOOK flowml_core", ["POST_ROUTING · NAT_SRC+1", "chạy ngay trước ECM"], "modb"),
      ("HOOK ECM", ["POST_ROUTING · NAT_SRC+1", "classifier dscp + PCC"], "ecmb"),
      ("qdisc ppehtb", ["eth0"], "qd")]
bw = 164; gap = 40; x0 = 20
xs = [x0 + i * (bw + gap) for i in range(len(st))]
for i, (a, ls, c) in enumerate(st):
    box(xs[i], y, bw, bh, c, a, ls)
    if i:
        A(f"M{xs[i-1]+bw},{y+bh/2} H{xs[i]}")
hx = xs[3]; ex = xs[4]
T(hx + bw - 4, y + bh + 16, "① CAPTURE / RECAPTURE: ghi gói TCP/UDP vào ring", "s b mod", "end")
T(hx + bw - 4, y + bh + 30, "② mọi state: skb->priority = prio_up / prio_down", "s b mod", "end")
T(ex + 4, y + bh + 16, "dscp: skb->priority → qos tag", "s b ecm", "")
T(ex + 4, y + bh + 30, "PCC: hỏi flowml permit / deny", "s b ecm", "")

# PPE
py = 212
R(860, py, 360, 96, "ppef")
T(1040, py + 18, "PPE: rule chuyển tiếp phần cứng", "b")
T(1040, py + 36, "qos tag chốt lúc tạo rule → đổi nhãn phải decel", "s warnt")
T(1040, py + 52, "1:10 Voice, Game · 1:20 RTVideo", "s")
T(1040, py + 68, "1:30 VStream · 1:40 Other, chưa có nhãn", "s")
T(1040, py + 86, "gói đã offload không lên CPU · PAUSE cổng PPE tắt", "s")
A(f"M{ex+bw/2},{y+bh+36} V{py}", "ecmL", "ae")
T(ex + bw / 2 - 10, py - 6, "tạo rule khi permit", "s ecm", "end")
# counters
R(540, py + 30, 250, 44, "acct")
T(665, py + 48, "conntrack acct", "b")
T(665, py + 64, "byte / gói mỗi chiều, PPE đẩy về ~1 lần/s", "s")
A(f"M860,{py+52} H790", "sync", "as")

# ---------------- 2. kernel
my = 362
T(20, my - 10, "2. Kernel: flowml_core.ko (giữ flow, điều khiển offload) + flowml_policy.ko (model)", "h2", "")
R(20, my, 820, 300, "modf", 8)
R(40, my + 20, 330, 212, "ent")
T(205, my + 40, "entry của một flow", "b")
rows = [("khoá", "by_ct: nf_conn* · by_tk: tuple gốc"),
        ("chk", "phát hiện nf_conn bị cấp lại"),
        ("fid, seq", "khớp câu trả lời của userspace"),
        ("state", "CAPTURE … OFFLOADED (mục 3)"),
        ("ring*", "32 × 4 B {dir:1, size:11, iat_us:20}"),
        ("cls,conf,src", "+ k_cls, k_conf (nhãn kernel)"),
        ("prio_up/down", "classid ppehtb, lấy từ blob model"),
        ("hist[8]", "byte, gói mỗi chiều × 8 nhịp")]
for i, (k, v) in enumerate(rows):
    T(50, my + 62 + i * 21, k, "mono b", "")
    T(152, my + 62 + i * 21, v, "s", "")
T(40, my + 256, "genetlink \"flowml\" → userspace (mục 4)", "s", "")
T(40, my + 272, "debugfs: flowml/flows, flowml/stats", "s", "")
T(40, my + 288, "enable: 0 bypass · 1 quản lý · 2 chỉ theo dõi", "s", "")
cx = 400; cw = 410
comps = [("Hook gói (softirq)", "tra by_ct → ghi ring (tách segment GSO) + skb->priority"),
         ("Hàng đợi suy luận (workqueue có thứ tự)", "policy.infer → tự quyết (EV_RING) hoặc FALLBACK_REQ"),
         ("fast_work · 20 ms", "hết hạn WAIT_USER → nhãn kernel · SET_PRIO xong → permit"),
         ("sync_work · 1 s", "lịch sử bộ đếm · drift → recapture (đang tắt) · dọn entry treo"),
         ("Notifier conntrack IPCT_DESTROY", "EV_DESTROY, xoá entry")]
for i, (a, b) in enumerate(comps):
    box(cx, my + 16 + i * 54, cw, 46, "comp", a, [b])
    A(f"M{cx},{my+39+i*54} H370", "flow")
# counters -> sync_work
A(f"M770,{py+74} V{my-22} H826 V{my+16+3*54+23} H{cx+cw}", "sync", "as")
# PCC
R(880, my, 340, 40, "pccb")
T(1050, my + 25, "ECM · classifier PCC (một chỗ đăng ký)", "b")
A(f"M1050,{my} V{py+96}", "pccL", "ap")
A(f"M840,{my+84} H900 V{my+40}", "pccL", "ap")
for i, l in enumerate(["callback: deny, trừ khi OFFLOADED",
                       "permit: khi vào OFFLOADED",
                       "decel: đổi ưu tiên flow đã offload",
                       "deny: khi RECAPTURE"]):
    T(914, my + 62 + i * 15, l, "mono pcc", "")
# policy
R(880, my + 132, 340, 168, "pol", 6)
T(1050, my + 152, "flowml_policy.ko · model kernel", "b pcol")
for i, l in enumerate(["ops: validate · infer · drift",
                       "34 đặc trưng số nguyên Q32 từ 32 gói đầu:",
                       "số gói + 33 giá trị OFF32 (hỏi–đáp, thống kê gói)",
                       "Random Forest 30 cây, sâu 12 · k5.blob",
                       "độ tin = phiếu nhãn thắng / số cây (0..255)",
                       "blob mang bảng lớp → prio_up / prio_down",
                       "nạp qua LOAD_MODEL, đổi model bằng RCU",
                       "flowml_eval.h: cùng mã lúc huấn luyện và lúc chạy"]):
    T(1050, my + 172 + i * 16, l, "s")
A(f"M840,{my+216} H880", "polL", "ao")
T(860, my + 208, "infer", "s pcol")

# ---------------- 3. state machine
sy = 712
T(20, sy - 10, "3. Máy trạng thái của một flow", "h2", "")
yy = sy + 62; sh = 54
S = [("CAPTURE", "deny · ghi ring, prio 1:40", 20, 190, "stt"),
     ("INFER", "model kernel", 262, 160, "stt"),
     ("SET_PRIO", "deny · gói mang prio mới", 520, 190, "stt"),
     ("OFFLOADED", "permit · gói đi trên PPE", 800, 190, "sto"),
     ("RECAPTURE", "deny · thu lại 32 gói", 1050, 170, "sttw")]
for a, b, x, w, c in S:
    R(x, yy, w, sh, c, 10)
    T(x + w / 2, yy + 22, a, "b")
    T(x + w / 2, yy + 40, b, "s")
m = yy + sh / 2
A(f"M210,{m} H262"); T(236, yy - 8, "đủ 32 gói", "s b")
A(f"M422,{m} H520"); T(471, yy - 8, "đủ tin ≥ conf_thresh, thu từ gói đầu", "s b")
A(f"M710,{m} H800"); T(755, yy - 8, "thấy 2 chiều / timeout", "s b")
A(f"M990,{m} H1050"); T(1020, yy - 8, "RECLASSIFY", "s b warnt")
T(20, yy + sh + 16, "gói đầu → tạo entry", "s", "")
# recapture -> infer (over the top)
A(f"M1135,{yy} V{yy-36} H342 V{yy}", "back", "ar")
T(738, yy - 42, "đủ 32 gói → INFER; flow thu giữa chừng luôn hỏi userspace", "s warnt")
# WAIT_USER
R(262, yy + 104, 160, sh, "sttu", 10)
T(342, yy + 126, "WAIT_USER", "b")
T(342, yy + 144, "deny · prio tạm", "s")
A(f"M342,{yy+sh} V{yy+104}", "usrL", "au")
T(350, yy + 84, "kém tin / thu giữa chừng → FALLBACK_REQ", "s b usr", "")
A(f"M422,{yy+131} H590 V{yy+sh+2}", "usrL", "au")
T(432, yy + 121, "SET_CLASS (key, fid, seq khớp)", "s b usr", "")
T(432, yy + 148, "hoặc hết user_timeout_ms → nhãn kernel", "s usr", "")
# relabel
A(f"M895,{yy+sh} V{yy+104} H660 V{yy+sh+2}", "usrL", "au")
T(905, yy + 86, "flowml-off xét lại theo bộ đếm:", "s b usr", "")
T(905, yy + 100, "SET_CLASS nhãn khác → decel,", "s usr", "")
T(905, yy + 114, "tạo lại rule với ưu tiên mới", "s usr", "")
T(20, yy + 190, "IPCT_DESTROY ở bất kỳ state nào → xoá entry. Flow chưa đủ 32 gói ở lại CPU với ưu tiên mặc định 1:40.", "s b", "")
T(20, yy + 208, "Nguồn nhãn: kernel · user · timeout · kernel_low (không có daemon hoặc quá max_pending_user) · default.  Chưa nạp policy / model → bypass, ECM offload như thường.", "s", "")

# ---------------- 4. userspace
uy = yy + 252
T(20, uy - 10, "4. Userspace qua generic netlink \"flowml\" (2 nhóm multicast)", "h2", "")
R(20, uy, 560, 236, "modf", 8)
T(300, uy + 20, "genetlink family (trong flowml_core)", "b mod")
L = [("Lệnh", "", "b"),
     ("GET_FLOWS / GET_STATS", "flow_info · bộ đếm, histogram, tham số", "m"),
     ("SET_CLASS", "{key, fid, seq, cls, conf}; lệch seq → ESTALE", "m"),
     ("LOAD_MODEL / UNLOAD_MODEL", "blob gửi theo đoạn 16 KiB", "m"),
     ("SET_PARAM", "cả struct flowml_params", "m"),
     ("RECLASSIFY", "một flow hoặc tất cả → RECAPTURE", "m"),
     ("MON_ON / MON_OFF", "bật / tắt event giám sát", "m"),
     ("Nhóm fallback", "", "b"),
     ("EV_FALLBACK_REQ", "ring + đặc trưng + nhãn kernel; chờ trả lời", "m"),
     ("EV_RING", "ring của flow kernel đã tự quyết", "m"),
     ("Nhóm monitor", "", "b"),
     ("EV_CLASSIFIED / EV_DRIFT / EV_DESTROY", "", "m")]
for i, (k, v, c) in enumerate(L):
    yl = uy + 40 + i * 16.5
    if c == "b":
        T(36, yl, k, "s b", "")
    else:
        T(46, yl, k, "mono", ""); T(250, yl, v, "s", "")
ax = 664; aw = 556
R(ax, uy, aw, 122, "app", 8)
T(ax + aw / 2, uy + 20, "flowml-off · model userspace", "b")
for i, l in enumerate(["XGBoost 5 × 200 cây (off5.fcm) · 220 đặc trưng · độ lệch theo tuổi flow",
                       "32 gói đầu + chuỗi bộ đếm theo nhịp PPE (~1 s) + flow khác của cùng máy",
                       "trả lời FALLBACK_REQ; giữ ring từ EV_RING cho các lần xét sau",
                       "flow > 15 kB: xét lại ở tuổi 0, 1, 2, 3, 5, 8, 12, 16, 20, 30 … 600 s, rồi mỗi 60 s",
                       "nhãn khác → SET_CLASS · flow đã offload chưa thấy gói → RECLASSIFY",
                       "-R FILE: ghi hàng đặc trưng làm dữ liệu huấn luyện"]):
    T(ax + aw / 2, uy + 38 + i * 15, l, "s")
R(ax, uy + 134, aw, 50, "app", 8)
T(ax + aw / 2, uy + 154, "flowml-mon · web :8088", "b")
T(ax + aw / 2, uy + 172, "dump định kỳ + nhóm monitor → /api/stats · /api/flows · /api/flow · /api/events", "s")
R(ax, uy + 196, aw, 40, "app", 8)
T(ax + aw / 2, uy + 214, "flowmlctl", "b")
T(ax + aw / 2, uy + 229, "load k5.blob · set tham số · stats · flows · reclassify · check", "s")
mx = (580 + ax) / 2
A(f"M580,{uy+32} H{ax}", "usrL", "au"); T(mx, uy + 26, "REQ, RING", "s usr")
A(f"M{ax},{uy+62} H580", "usrL", "au"); T(mx, uy + 56, "SET_CLASS", "s usr")
A(f"M{ax},{uy+92} H580", "usrL", "au"); T(mx, uy + 86, "GET_FLOWS", "s usr")
A(f"M580,{uy+159} H{ax}", "usrL", "au"); T(mx, uy + 153, "event, dump", "s usr")
A(f"M{ax},{uy+216} H580", "usrL", "au"); T(mx, uy + 210, "LOAD, SET", "s usr")

svg = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}">
<style>
text{{font-family:"DejaVu Sans",Arial,sans-serif;font-size:12px;fill:#1b2420}}
.s{{font-size:11px;fill:#4b5751}}.mid{{text-anchor:middle}}.end{{text-anchor:end}}.b{{font-weight:bold}}
.h{{font-size:17px;font-weight:bold}}.h2{{font-size:14px;font-weight:bold;fill:#0f3d36}}
.mono{{font-family:"DejaVu Sans Mono",monospace;font-size:11px}}
.blk{{fill:#fbe8cf;stroke:#b45309;stroke-width:1.3}}
.ecmb{{fill:#fde68a;stroke:#b45309;stroke-width:2}}.qd{{fill:#ffffff;stroke:#0f766e;stroke-width:1.5}}
.modb{{fill:#dbeafe;stroke:#1d4ed8;stroke-width:2}}.modf{{fill:#eff6ff;stroke:#1d4ed8;stroke-width:1.5;stroke-dasharray:6 3}}
.ent{{fill:#ffffff;stroke:#1d4ed8;stroke-width:1.3}}.comp{{fill:#dbeafe;stroke:#1d4ed8;stroke-width:1.2}}
.ppef{{fill:#d5efea;stroke:#0f766e;stroke-width:1.5}}.acct{{fill:#ffffff;stroke:#0f766e;stroke-width:1.3}}
.pccb{{fill:#f3e8ff;stroke:#7e22ce;stroke-width:1.5}}
.pol{{fill:#e0f2fe;stroke:#0369a1;stroke-width:1.8}}.polL{{stroke:#0369a1;stroke-width:2;fill:none}}.pcol{{fill:#0369a1}}
.stt{{fill:#f5f7f4;stroke:#4b5751;stroke-width:1.3}}.sttw{{fill:#fee2e2;stroke:#b91c1c;stroke-width:1.5}}
.sto{{fill:#d5efea;stroke:#0f766e;stroke-width:1.5}}
.flow{{stroke:#1b2420;stroke-width:1.6;fill:none}}.back{{stroke:#b91c1c;stroke-width:1.6;fill:none;stroke-dasharray:5 3}}
.ecmL{{stroke:#b45309;stroke-width:2;fill:none;stroke-dasharray:6 4}}
.sync{{stroke:#0f766e;stroke-width:1.8;fill:none;stroke-dasharray:3 3}}.pccL{{stroke:#7e22ce;stroke-width:2;fill:none}}
.sttu{{fill:#ede9fe;stroke:#6d28d9;stroke-width:1.5}}.app{{fill:#ede9fe;stroke:#6d28d9;stroke-width:1.3}}
.usrL{{stroke:#6d28d9;stroke-width:1.8;fill:none;stroke-dasharray:4 3}}.usr{{fill:#6d28d9}}
.mod{{fill:#1d4ed8}}.ecm{{fill:#b45309}}.sy{{fill:#0f766e}}.pcc{{fill:#7e22ce}}.warnt{{fill:#b91c1c}}
</style>
<defs>
''' + "".join(f'<marker id="{i}" markerWidth="7" markerHeight="7" refX="7" refY="3.5" orient="auto"><path d="M0,0 L7,3.5 L0,7 z" fill="{c}"/></marker>\n'
              for i, c in [("ah", "#1b2420"), ("ae", "#b45309"), ("as", "#0f766e"), ("au", "#6d28d9"), ("ap", "#7e22ce"), ("ao", "#0369a1"), ("ar", "#b91c1c")]) + f'''</defs>
<rect width="{W}" height="{H}" fill="#ffffff"/>
''' + "\n".join(o) + "\n</svg>\n"
open("flowml_design.svg", "w").write(svg)
