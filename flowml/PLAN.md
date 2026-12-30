# flowml: phân loại 5 nhãn theo từng flow (capture → kernel model → QoS → offload → userspace xét lại)

Board đang chạy: vnpt-2 (IPQ5332, kernel 6.6.47, cùng firmware với vnpt-3). Cập nhật: 2026-12-18.
Tài liệu này mô tả đúng cái đang được cài đặt và chạy.

## 1. Mục tiêu

Với mỗi flow hai chiều đi qua board:

1. Gán một trong 5 nhãn: Other, Game, RTVideo, VStream, Voice.
2. Có nhãn sớm nhất có thể, rồi cho flow offload xuống PPE với mức ưu tiên của nhãn đó.
3. Sau khi offload không kéo gói về CPU nữa; nhãn được xét lại chỉ từ bộ đếm PPE, và QoS được áp lại khi nhãn đổi.
4. Dùng ít tài nguyên nhất trên board.
5. Mọi nhãn, độ tin cậy, độ trễ xem được qua web do chính board phục vụ.

Ràng buộc:

- Model chỉ học từ gói, byte và chiều. Không dùng DNS, SNI, payload, địa chỉ, cổng hay giao thức làm đầu vào.
- Không có luật cứng: nhãn chỉ do model quyết định.
- Không sửa kernel, không rebuild ECM; đổi model và tham số không phải nạp lại module.

## 2. Điều kiện trên board

| Điểm | Kết quả | Hệ quả |
|---|---|---|
| PCC của ECM | Chỉ 1 registrant; callback tối đa 1 lần/giây/connection | flowml chiếm suất đó (không nạp cùng `ecm_pcc_test.ko`); có kết quả thì chủ động gọi permit |
| PCC tuple | Chỉ khớp tuple gốc trước NAT | flowml giữ bảng phụ theo tuple gốc |
| qos tag | ECM chỉ đưa `skb->priority` xuống PPE khi `ecm_classifier_dscp/enabled = 1` | `qos_setup.sh up` bật nó |
| Qdisc PPE | Không đặt được trên thiết bị VLAN; LAN và WAN đều ra qua `eth0` | Một `ppehtb` trên `eth0`, cùng classid cho hai chiều |
| PAUSE của cổng PPE | Khi một hàng đợi `ppehtb` đầy, cổng PPE của `eth0` phát khung PAUSE về switch LAN; switch dồn mọi gói của mọi lớp, cả hai chiều, vào một hàng (đo 2026-12-19: mọi lớp trễ ~200 ms khứ hồi) | `qos_setup.sh up` tắt bằng `ssdk_sh port txfcstatus set 2 disable`; `ethtool -a` không thấy và không đổi được cài đặt này |
| Ưu tiên của rule PPE | Chốt theo các gói đầu của connection ECM | Đổi ưu tiên phải gỡ rule (decel) để ECM tạo connection mới |
| ECM | `accel_delay_pkts` mặc định khác 0 | `start.sh` đặt về 0 |
| Conntrack | Entry của flowml được giải phóng bằng `IPCT_DESTROY` | `nf_conntrack_events` phải bằng 1 |
| eBPF | Không JIT, không BTF | Không dùng eBPF |
| Web của hãng | `uhttpd` chiếm 80/443 | Web flowml chạy cổng 8088 |

## 3. Kiến trúc

```
trình duyệt ◀── HTTP :8088 ── flowml-mon (web, chỉ đọc)
userspace   flowml-off (XGBoost, 220 đặc trưng)                      flowmlctl (nạp model, tham số)
              ▲ FALLBACK_REQ / EV_RING (32 gói)   │ SET_CLASS            │ LOAD_MODEL / SET_PARAM
              │ đọc bộ đếm conntrack ~1 lần/giây  ▼                      ▼
──────────────┴──────────────────────────────────────────────── generic netlink "flowml"
kernel      flowml_core.ko                                   flowml_policy.ko
            bảng flow · hook gói · ring 32 gói               33 đặc trưng số nguyên (flowml_off32.h)
            PCC · QoS · netlink · đổi nhãn sau offload       Random Forest 30 cây (k5.blob)
              │ PCC deny/permit/decel     │ skb->priority
            ECM ────────────────────────▶ PPE rule (qos tag) ──▶ ppehtb trên eth0
```

Hai model, chia việc như sau:

| | Kernel | Userspace |
|---|---|---|
| Model | Random Forest 30 cây, sâu 12, `k5.blob` 477 561 B | XGBoost 5 × 200 cây, `off5j.fcm` |
| Đầu vào | Số gói + 33 đặc trưng số nguyên của 32 gói đầu | 220 đặc trưng: 32 gói đầu + chuỗi bộ đếm PPE + các flow khác của cùng máy |
| Khi nào quyết | Ngay khi đủ 32 gói, nếu tỉ lệ phiếu ≥ 230/255 và flow được bắt từ gói đầu | Khi kernel không đủ tin hoặc flow bị bắt giữa chừng; và xét lại mọi flow theo tuổi |
| Thời gian đo được | p50 91 µs | p50 1,45 ms cho một vòng hỏi–đáp |

## 4. Đường đi của một flow

1. **Gói đầu:** hook tạo entry, flow ở `CAPTURE`. PCC trả deny nên flow chưa offload.
2. **32 gói đầu:** ghi vào ring (chiều, kích thước L3, khoảng cách thời gian). Không có giới hạn thời gian: chưa đủ 32 gói thì flow ở lại `CAPTURE`, không có nhãn, đi qua CPU với ưu tiên mặc định 1:40.
3. **Suy luận trong kernel** (workqueue): tính 34 đặc trưng, chạy Random Forest, độ tin cậy = tỉ lệ phiếu của nhãn thắng (0..255).
4. **Chọn nguồn quyết định:**
   - Flow bắt từ gói đầu và độ tin cậy ≥ `conf_thresh`: kernel gán nhãn (nguồn `kernel`), đồng thời gửi 32 gói cho daemon bằng `FLOWML_EV_RING`.
   - Ngược lại: gửi `FALLBACK_REQ` kèm 32 gói, flow ở `WAIT_USER` tới khi daemon trả `SET_CLASS` (nguồn `user`).
   - Flow bắt giữa chừng (số gói conntrack lớn hơn số gói đã bắt quá 8, hoặc là recapture): không bao giờ để kernel tự quyết (counter `midflow`).
   - Daemon không trả lời trong `user_timeout_ms`, không có daemon, hoặc hàng chờ đầy: dùng nhãn của kernel (nguồn `timeout` / `kernel_low`).
5. **Áp QoS:** nhãn → `prio_up`/`prio_down` theo bảng lớp trong blob; hook gắn `skb->priority` cho mỗi gói. Flow ở `SET_PRIO` tới khi thấy gói cả hai chiều mang ưu tiên mới (hoặc hết `setprio_timeout_ms`).
6. **Offload:** PCC permit, flow sang `OFFLOADED`, gói đi qua PPE vào hàng đợi của nhãn.
7. **Xét lại từ bộ đếm:** daemon đọc bộ đếm của mọi flow khoảng 1,055 giây một lần và chạy lại XGBoost ở các mốc tuổi 1, 2, 3, 5, 8, 12, 16, 20, 30, 45, 60, 90, 120, 180, 240, 300, 420, 600 giây, sau đó mỗi 60 giây.
8. **Đổi nhãn:** daemon gửi `SET_CLASS` cho flow đang `OFFLOADED` (counter `relabel`).
   - Ưu tiên của nhãn mới khác nhãn cũ: gỡ rule PPE (decel), flow về `SET_PRIO`, gói qua CPU mang ưu tiên mới, rồi offload lại.
   - Ưu tiên giống nhau (Voice ↔ Game) hoặc nhãn không đổi: chỉ cập nhật nhãn và độ tin cậy, không đụng tới rule.
9. **Kết thúc:** `IPCT_DESTROY` xoá entry.

Bảng lớp và hàng đợi (`ppehtb` trên `eth0`, 4 mức):

| Nhãn | classid |
|---|---|
| Voice, Game | 1:10 |
| RTVideo | 1:20 |
| VStream | 1:30 |
| Other và flow chưa có nhãn | 1:40 (hàng đợi mặc định) |

## 5. Các khối

### 5.1 flowml_core.ko (`kmod/core/flowml_core.c`)

- **Bảng flow:** hai `rhashtable`, một theo con trỏ conntrack (cho hook), một theo tuple gốc (cho callback PCC). Không giữ ref conntrack; entry sống tới `IPCT_DESTROY`.
- **Hook gói:** `NF_INET_POST_ROUTING`, IPv4 và IPv6, priority `NAT_SRC + 1`. Ghi ring khi đang capture, gắn `skb->priority`, luôn `NF_ACCEPT`.
- **Bỏ qua:** flow có cổng trong `bypass_ports` (mặc định 53) không bị quản lý và được offload ngay.
- **Ring:** bản ghi 4 B = `dir:1 | size:11 | iat_us:20`.
- **PCC:** deny ở mọi state trừ `OFFLOADED`; permit/deny/decel chủ động gọi từ workqueue.
- **Netlink:** family `flowml`, nhóm `fallback` và `monitor` (`include/flowml_uapi.h`).
- **debugfs:** `flowml/flows`, `flowml/stats`.
- **Vòng đời:** chưa có model hoặc policy thì flow mới bypass; gỡ module trả mọi flow về offload.

### 5.2 flowml_policy.ko (`kmod/policy`, `include/flowml_eval.h`, `include/flowml_off32.h`)

- Kiểm tra blob trước khi nhận, rồi chạy cây bằng số nguyên fixed-point; không dùng dấu phẩy động.
- Đặc trưng `FLOWML_OP_OFF32` (33 giá trị), tính một lần cho mỗi ring:
  - 17 giá trị về cấu trúc hỏi–đáp: số yêu cầu (gói lên > 120 byte), số và cỡ khối tải xuống sau mỗi yêu cầu, cỡ ba yêu cầu đầu, khoảng cách giữa các yêu cầu, tỉ lệ ACK.
  - 16 giá trị về gói: thời gian tới gói xuống đầu tiên, tổng thời gian, tỉ lệ gói lên, byte mỗi chiều, gói xuống lớn nhất, số gói đầy, khoảng cách giữa các gói xuống, tốc độ 16 gói cuối.
- Cùng file `flowml_off32.h` được dùng để tạo bảng huấn luyện (`off5/k32host.c`), nên kernel và lúc huấn luyện thấy cùng con số.

### 5.3 flowml-off (`off5/flowml-off.c`, `offfeat.h`, `offtap.h`)

- Nhận 32 gói của mọi flow (qua `FALLBACK_REQ` hoặc `EV_RING`).
- Tìm thời điểm PPE đẩy bộ đếm sang conntrack bằng cách hỏi một flow đang bận mỗi 50 ms, rồi đọc tất cả flow trong một lần dump.
- 220 đặc trưng, gồm ba nhóm:
  - 33 đặc trưng của 32 gói đầu; đặt −1 khi flow bị bắt giữa chừng.
  - Chuỗi bộ đếm theo nhịp ~1 giây: tổng, thống kê trên toàn bộ / 5 / 15 nhịp gần nhất, các đợt tải, hình dạng cỡ gói.
  - Các flow khác của cùng máy.
- Cộng độ lệch theo nhãn vào log-xác suất trước khi chọn: tuổi < 1,5 s: RTVideo +0,5, Voice +0,5; từ 1,5 s: Game +1,25.
- Luôn trả nhãn có điểm cao nhất; không có nhãn "không biết".

### 5.4 flowml-mon và web (`user/flowml-mon.c`, `user/web/index.html`)

- `flowml-mon --http 8088 --bind br-lan,eth0.1`: trang HTML nhúng trong binary, chỉ đọc.
- Endpoint: `/api/stats`, `/api/flows`, `/api/flow?id=`, `/api/events?since=`.
- Web không hiện flow chưa đủ 32 gói: bảng flow, số đếm, thanh state (`NEW`, `CAPTURE`) và nguồn `none` đều bị ẩn.
- Có ô "Relabelled after offload" đếm số lần đổi nhãn.

### 5.5 flowmlctl (`user/flowmlctl.c`)

`stats`, `flows [STATE]`, `flow FID`, `load MODEL.blob`, `unload`, `set NAME=VALUE`, `mon on|off`, `reclassify [FID]`, `check`.

## 6. Máy trạng thái

| State | Gói đi đâu | PCC | Rời state khi | Sang |
|---|---|---|---|---|
| CAPTURE | CPU, ghi ring | deny | Đủ 32 gói | INFER |
| INFER | CPU | deny | Kernel đủ tin và flow bắt từ đầu | SET_PRIO |
| | | | Không đủ tin hoặc bắt giữa chừng | WAIT_USER |
| WAIT_USER | CPU | deny | `SET_CLASS` khớp / hết `user_timeout_ms` | SET_PRIO |
| SET_PRIO | CPU, ưu tiên mới | deny | Thấy cả hai chiều / hết `setprio_timeout_ms` | OFFLOADED |
| OFFLOADED | PPE | permit | `SET_CLASS` với nhãn có ưu tiên khác | SET_PRIO |
| | | | `reclassify` | RECAPTURE |
| RECAPTURE | CPU, ghi ring | deny | Đủ 32 gói | INFER (luôn hỏi userspace) |
| bất kỳ | | | `IPCT_DESTROY` | xoá entry |

## 7. Tham số đang chạy

| Tham số | Giá trị | Ý nghĩa |
|---|---|---|
| `n_pkts` | 0 (lấy từ model: 32) | Số gói capture |
| `min_pkts` | 32 | Dưới mức này không suy luận |
| `capture_timeout_ms` | 0 | Không giới hạn thời gian capture |
| `conf_thresh` | 230 | Kernel tự quyết khi tỉ lệ phiếu ≥ 230/255; 256 = mọi flow hỏi userspace |
| `accept_thresh` | 0 | Tắt: không hạ nhãn kém tin về lớp mặc định |
| `user_timeout_ms` | 100 | Chờ `SET_CLASS` |
| `max_pending_user` | 256 | Số yêu cầu chờ tối đa |
| `setprio_timeout_ms` | 200 | Chờ thấy cả hai chiều |
| `min_rate_bps` | 4 000 000 000 | Tắt cơ chế drift → recapture của kernel; việc xét lại do daemon làm |
| `default_prio_up/down` | 1:40 | Ưu tiên khi chưa có nhãn |
| `bypass_ports` | 53 | Không quản lý |
| `mon_events` | 1 | Event cho web |

## 8. Model và dữ liệu

- **Userspace:** `off5/off5j.fcm` (`off5.fcm` là cùng file), huấn luyện bằng `off5/final14.py`. Tám đặc trưng cũ về cổng/giao thức/dải địa chỉ luôn bằng 0 và model không tách trên chúng.
- **Kernel:** `off5/k5.blob`, huấn luyện bằng `off5/kfinal.py` (bảng từ `kdata.py`).
- **Dữ liệu:** bộ fil_relabeling, phiên thật ghi trên board, phiên tải và xem video từ pi42, cuộc gọi Google Meet của người dùng (Voice), các lượt tải nhiều kết nối song song từ pi42 (`par_dl.py`, Other), và các flow người dùng gán nhãn khi xem board (`off5/data/user_labels.tsv`).
- **Tăng cường:** bản sao đổi nhịp theo thiết bị khác, bản sao bắt giữa chừng, flow dài tổng hợp, game TCP giả lập (`aug_dev.py`, `aug_long.py`, `aug_tcp.py`).
- Cổng và địa chỉ chỉ được dùng để chọn dòng huấn luyện, không bao giờ là đầu vào của model.

## 9. Kết quả đã đo

- **Kernel so với sklearn:** 6000 flow, 0 flow lệch nhãn (`off5/kcheck.py`).
- **Lần xét đầu, ứng dụng chưa học (20 042 flow):** đúng 92,2% (Other 97,3%, Game 24%, RTVideo 30,1%, VStream 55,0%, Voice 62,9%). Kernel tự quyết 73% số flow và đúng 97,5% trên phần đó.
- **Mọi lần xét, theo ứng dụng chưa học (model userspace):** Other 86,8%, Game 68%, RTVideo 72,1%, VStream 76,2%, Voice 63%.
- **Trên board, phiên tải/xem video từ pi42 (42 flow ≥ 100 kB):** nhãn cuối 42/42; nhãn đầu do kernel gán 34/34 đúng, do userspace gán 8/8 đúng.
- **Tài nguyên:** suy luận kernel p50 91 µs; vòng hỏi userspace p50 1,45 ms; daemon ~1,9 MB RSS; board bận 0,7% trong lần đo.

Chưa đo: Game, Voice, RTVideo chạy thật trên bản tách kernel/userspace; QoS sau khi đổi nhãn (xác nhận bằng `tc -s class`).

Việc còn mở:

- Đường hầm Tailscale trên máy .125 bị gán Game ở tuổi 12–16 giây rồi về Other ở 20 giây.
- Game nhận kém ở lần xét đầu; dữ liệu game thật chỉ có 50 flow của 6 game.
- Nếu daemon chết, mọi flow dùng nhãn của kernel, yếu ở cuộc gọi (file giữ lại: RTVideo 9/13, Voice 8/12).

## 10. Chạy trên board

Mọi thứ nằm ở `/tmp/flowml/` trên board và mất khi board khởi động lại.

- Chạy: `sh start.sh` (nạp module, đặt tham số, nạp `k5.blob`, chạy `flowml-off`, dựng QoS, chạy web).
- Dừng: `sh stop.sh`.
- Mọi flow hỏi userspace: `CONF=256 sh start.sh`.
- Web: `http://<IP board>:8088/`.

## 11. Bố cục thư mục

```
flowml-kmod/
  PLAN.md            tài liệu này
  design/            tài liệu thiết kế (flowml_design.md) + hình + script sinh hình
  include/           flowml_uapi.h, flowml_eval.h, flowml_off32.h, flowml_kapi.h
  kmod/core/         flowml_core.ko
  kmod/policy/       flowml_policy.ko
  user/              flowmlctl, flowml-mon (kèm web/index.html)
  off5/              flowml-off, offfeat.h, offtap.h, model, script huấn luyện và chấm điểm, start.sh, stop.sh
  off5/data/         dữ liệu ghi từ board và pi42
  tools/             export_model.py, qos_setup.sh, verify_kernel_vs_sklearn.py
  out/               file đã build cho board
```
