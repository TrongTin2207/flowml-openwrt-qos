# Dữ liệu train của flowml — mô tả và thống kê cơ bản

Gói này không chứa dữ liệu. File này mô tả dữ liệu đã dùng và nơi nó nằm trên máy lab
(gốc: /home/user/vnpt). Số liệu tính ngày 2026-12-24.

Nhãn: Other, Game, RTVideo, VStream, Voice (mã 0..4). Định nghĩa: theo loại dữ liệu flow vận chuyển
(gameplay / video gọi thời gian thực / video phát lại / thoại / còn lại). Model chỉ học từ kích thước gói, thời gian
và chiều; cổng, địa chỉ, DNS, SNI chỉ dùng để chọn dòng và gán nhãn, không phải đầu vào của model.

## 1. Bộ PCAP gốc có nhãn theo flow — data/fil_relabeling

PCAP thu tại router qua port mirror, gán lại nhãn theo từng flow (nDPI/nfstream + duyệt).

| Loại bản thu | Số bản thu | Số ứng dụng | Dung lượng | Thời lượng |
|---|---|---|---|---|
| Background | 20 | 4 (dota, drive, fb, new) | 4,50 GB | 0,49 giờ |
| Game | 50 | 6 (lol, lq, pubg, roblox, tft, valorant) | 1,38 GB | 4,59 giờ |
| RTVideo | 75 | 5 (meet, mess, msteam, zalo, zoom) | 1,71 GB | 2,42 giờ |
| VStream | 195 | 14 (fb, fpt, fptplay, ins, netflix, tiktok, vieon, vtvgo, youtube các độ phân giải, ...) | 11,14 GB | 4,51 giờ |
| Voice | 75 | 5 (dis, mess, msteam, viber, zalo) | 0,26 GB | 3,35 giờ |
| Tổng | 415 | | 19,0 GB, 24,3 triệu gói | 15,4 giờ |

Thiết bị: pc 145 bản thu, android 135, ios 135.

Nhãn theo flow (flows_def.csv, 24 200 flow):

| Nhãn | Số flow | Số gói | Dung lượng | TCP | UDP | ICMP |
|---|---|---|---|---|---|---|
| Other | 22 256 | 7,28 triệu | 6,39 GB | 16 971 | 5 077 | 208 |
| VStream | 1 168 | 12,16 triệu | 10,73 GB | 718 | 450 | 0 |
| RTVideo | 403 | 2,16 triệu | 1,58 GB | 0 | 403 | 0 |
| Voice | 323 | 0,78 triệu | 0,13 GB | 0 | 323 | 0 |
| Game | 50 | 1,19 triệu | 0,22 GB | 0 | 50 | 0 |

Lưu ý: mọi flow TCP trong bản thu game được gán Other; Game chỉ có 50 flow UDP (mỗi bản thu một flow).

## 2. Dữ liệu train model userspace (XGBoost, off5*.fcm) — experiments/flowml-kmod/off5/data

Mỗi dòng là một flow tại một thời điểm xét (daemon xét lại flow khoảng mỗi 1,05 s), 220 đặc trưng.
Một flow cho nhiều dòng.

| Nguồn | File | Số dòng | Nhãn |
|---|---|---|---|
| fil_relabeling phát lại qua mô phỏng offload | fil.txt / fil.npz, fil_ids.tsv | 79 481 dòng của 23 105 flow | Other 21 162, VStream 1 167, RTVideo 403, Voice 323, Game 50 (theo flow) |
| Game TCP giả lập từ bản thu game (aug_tcp.py) | aug.txt / aug.npz, aug_ids.tsv | 82 946 dòng, 217 flow được dùng | Game |
| Flow dài: tải file và video dài | long.txt / long.npz, long_ids.tsv | 14 760 dòng của 1 000 flow | Other 500, VStream 500 |
| Phiên thật trên board, 10 phiên | live_{b2,b3,b4,i1,o1,o2,o4,t1,t2,t3}.npz | 224 216 dòng | VStream / Other theo file truth của phiên; tunnel Tailscale = Other |
| Tải từ pi (một kết nối) | pi_rows.npz | 1 840 | Other 1 680, VStream 160 |
| Tải nhiều kết nối song song từ pi (par_dl.py) | par_rows.npz | 3 651 | Other |
| Dòng daemon ghi trên board (-R) | live/rows*.csv, 13 file | 143 366 dòng | chỉ dùng các flow người dùng xác nhận (bảng dưới) và các flow được xác nhận là Other |
| Giữ lại để kiểm tra | hold.csv, pi_fin.npz (644 dòng) | | không train |

Flow do người dùng gán nhãn trực tiếp khi quan sát board (user_labels.tsv, 12 mục):

| Nhãn | Flow |
|---|---|
| RTVideo | Discord video call: chiều nhận và chiều gửi (2 flow) |
| Voice | Google Meet voice (4 flow), PUBG voice chat Vivox (1 flow) |
| Game | Yu-Gi-Oh (TCP), Genshin Impact (UDP) |
| Other | tải bản cập nhật game qua 178 kết nối song song; tunnel Tailscale trực tiếp; Tailscale DERP relay TCP |

Script dựng model cuối: final14.py (đọc common9.py, data5.py, aug_dev.py). Kiểm tra chéo theo ứng dụng chưa học: cv*.py.

## 3. Dữ liệu train model kernel (RandomForest 30 cây, k5.blob) — off5/data/k32_*.npz

33 đặc trưng số nguyên của 32 gói đầu mỗi flow (cùng các flow ở mục 2), một dòng mỗi flow.

| Nguồn | Số flow |
|---|---|
| fil_relabeling | 22 922 |
| game TCP giả lập | 23 139 |
| 10 phiên thật trên board | 72 696 |

Script: kdata.py, kfinal.py; kiểm tra C kernel = sklearn: kcheck.py (6 000 dòng).

## 4. Bộ v2 cũ (32 gói đầu, cho RandomForest rf_v2_n32) — data/seq_32_v2

Mỗi dòng là một đoạn 32 gói (len, iat, dir của từng gói), chia train/test theo file.

| | Số dòng | Số flow | Số file | Background | Game | RTVideo | VStream | Voice |
|---|---|---|---|---|---|---|---|---|
| train.csv | 394 827 | 599 | 280 | 65 869 | 26 085 | 42 010 | 244 285 | 16 578 |
| test.csv | 168 629 | 271 | 123 | 29 116 | 7 740 | 19 973 | 105 919 | 5 881 |

## 5. Dòng thu trên board lúc đóng gói — /tmp/flowml trên board

rows_up.csv: 41 394 dòng (daemon ghi với -R từ 2026-12-19, chưa gán nhãn, chưa dùng để train).
rows_pubg.csv: 1 099 dòng (phiên PUBG 2026-12-19).

## 6. PCAP thô

data/vnpt_pcap (42 GB) là PCAP gốc; data/fil_relabeling/packets (3,1 GB) là gói tin theo từng flow mà các script
train đọc lại.
