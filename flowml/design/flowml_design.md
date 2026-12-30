# flowml — tài liệu thiết kế

Cập nhật 2026-12-20. Mô tả thiết kế đang được cài đặt trong thư mục `experiments/flowml-kmod` và chạy trên board vnpt-2 / vnpt-3 (IPQ5332, kernel 6.6.47, aarch64). Số đo và cách chạy nằm ở `PLAN.md`; tài liệu này mô tả cấu trúc và cơ chế.

Mục lục

1. [Mục tiêu và ràng buộc](#1-mục-tiêu-và-ràng-buộc)
2. [Điều kiện của board quyết định thiết kế](#2-điều-kiện-của-board-quyết-định-thiết-kế)
3. [Kiến trúc tổng thể](#3-kiến-trúc-tổng-thể)
4. [Đường đi của gói và của một flow](#4-đường-đi-của-gói-và-của-một-flow)
5. [flowml_core.ko](#5-flowml_coreko)
6. [Máy trạng thái](#6-máy-trạng-thái)
7. [flowml_policy.ko và model kernel](#7-flowml_policyko-và-model-kernel)
8. [flowml-off: model userspace và xét lại theo bộ đếm](#8-flowml-off-model-userspace-và-xét-lại-theo-bộ-đếm)
9. [QoS: từ nhãn tới hàng đợi PPE](#9-qos-từ-nhãn-tới-hàng-đợi-ppe)
10. [Giao diện netlink](#10-giao-diện-netlink)
11. [Tham số](#11-tham-số)
12. [Công cụ userspace khác](#12-công-cụ-userspace-khác)
13. [Huấn luyện và xuất model](#13-huấn-luyện-và-xuất-model)
14. [Build, triển khai, khởi động và gỡ](#14-build-triển-khai-khởi-động-và-gỡ)
15. [Hành vi khi một thành phần vắng mặt](#15-hành-vi-khi-một-thành-phần-vắng-mặt)
16. [Bố cục mã nguồn](#16-bố-cục-mã-nguồn)

---

## 1. Mục tiêu và ràng buộc

flowml gán cho mỗi flow TCP/UDP đi qua router một trong 5 nhãn và đưa flow vào hàng đợi ưu tiên tương ứng, trong khi flow vẫn được PPE tăng tốc phần cứng.

| Chỉ số | Nhãn | Hàng đợi (`ppehtb` trên `eth0`) |
|---|---|---|
| 0 | Other | 1:40 |
| 1 | Game | 1:10 |
| 2 | RTVideo | 1:20 |
| 3 | VStream | 1:30 |
| 4 | Voice | 1:10 |

Ràng buộc:

- Model chỉ nhìn số gói, số byte, cỡ gói, thời điểm và chiều. Không dùng DNS, SNI, payload, địa chỉ, cổng, giao thức.
- Không có luật cứng. Mọi nhãn do model quyết định; sửa nhãn sai bằng dữ liệu huấn luyện.
- Không vá kernel, không build lại ECM. Mọi thứ là module ngoài cây và chương trình userspace.
- Đổi model hoặc tham số không cần nạp lại module.
- Flow đã có nhãn phải chạy trên PPE; CPU chỉ thấy các gói đầu của mỗi flow.

## 2. Điều kiện của board quyết định thiết kế

| Điều kiện | Hệ quả trong thiết kế |
|---|---|
| Flow đã offload không đi qua CPU | Chỉ thu được gói trước khi offload; sau đó chỉ còn bộ đếm byte/gói mà PPE đồng bộ về conntrack khoảng 1 lần/giây |
| ECM quyết định offload; classifier PCC cho module ngoài chặn/cho phép từng kết nối | Core đăng ký làm PCC: *deny* khi còn cần gói, *permit* khi đã có nhãn |
| PCC chỉ có một chỗ đăng ký; callback được gọi tối đa 1 lần/giây cho mỗi kết nối; chỉ so tuple trước NAT | Core giữ bảng tra theo tuple trước NAT; ngoài callback còn chủ động gọi permit/deny/decel |
| Ưu tiên của rule PPE lấy từ `skb->priority` của các gói đầu và bị chốt khi rule được tạo | Phải đặt `skb->priority` trước khi permit; đổi nhãn sau khi offload phải gỡ rule (decel) rồi cho tạo lại |
| ECM chỉ chép `skb->priority` sang qos tag khi `ecm_classifier_dscp/enabled=1` | `qos_setup.sh` bật tham số này |
| `ppehtb` chỉ gắn được trên `eth0` | Bốn lớp ưu tiên nằm trên `eth0`; `prio_up` và `prio_down` dùng cùng classid |
| Khi một hàng `ppehtb` đầy, cổng PPE phát khung PAUSE, làm mọi lớp trễ như nhau | `qos_setup.sh` chạy `ssdk_sh port txfcstatus set 2 disable` |
| `accel_delay_pkts` của ECM trì hoãn offload | `start.sh` đặt về 0; việc trì hoãn do core điều khiển |
| Entry chỉ được giải phóng qua sự kiện `IPCT_DESTROY` | Cần `nf_conntrack_events=1` |
| Không có eBPF JIT/BTF | Thu gói bằng netfilter hook trong module |
| Cây build kernel không trùng hẳn nguồn kernel của board (một số struct lệch layout) | `kmod/probe` kiểm tra layout trước khi nạp; core có cách vòng cho `genl_multicast_group` (18 byte trên board, 17 trong cây build) |
| uhttpd giữ cổng 80/443 | Web giám sát ở cổng 8088 |

## 3. Kiến trúc tổng thể

Hình tổng hợp (sinh bằng `gen_flowml_design.py`):

![Sơ đồ thiết kế flowml](flowml_design.svg)

```
                           USERSPACE
 ┌──────────────┐   ┌──────────────────────────┐   ┌───────────────────────┐
 │  flowmlctl   │   │  flowml-off              │   │  flowml-mon           │
 │  nạp model,  │   │  XGBoost 5×200 cây,      │   │  web :8088, /api/*    │
 │  tham số,    │   │  220 đặc trưng           │   │  (nhóm monitor)       │
 │  xem nhanh   │   │  (nhóm fallback)         │   └──────────▲────────────┘
 └──────┬───────┘   └───▲──────────────┬───────┘              │
        │               │ FALLBACK_REQ │ SET_CLASS            │ EV_CLASSIFIED,
        │ LOAD_MODEL    │ EV_RING      │ RECLASSIFY           │ EV_DESTROY, ...
        │ SET_PARAM     │ GET_FLOWS    │                      │ GET_STATS/FLOWS
 ═══════▼═══════════════╧══════════════▼══════════════════════╧═══ genetlink "flowml"
                            KERNEL
 ┌───────────────────────────────────────────────┐    ┌─────────────────────┐
 │ flowml_core.ko                                │    │ flowml_policy.ko    │
 │  bảng flow · hook POST_ROUTING · ring 32 gói  │◄──►│ validate / infer /  │
 │  máy trạng thái · PCC · skb->priority         │    │ drift (số nguyên)   │
 │  fast_work 20 ms · sync_work 1 s · debugfs    │    │ Random Forest 30 cây│
 └──────┬──────────────────────┬─────────────────┘    └─────────────────────┘
        │ skb->priority        │ permit / deny / decel
        ▼                      ▼
   ┌─────────┐  qos tag   ┌─────────┐  rule   ┌──────────────────────────────┐
   │  gói    │──────────► │   ECM   │────────►│ PPE: chuyển tiếp phần cứng,  │
   │ trên CPU│            │  (PCC)  │         │ ppehtb 1:10 / 20 / 30 / 40   │
   └─────────┘            └─────────┘         └──────────────┬───────────────┘
                                                              │ bộ đếm ~1 lần/s
                               conntrack acct ◄───────────────┘
```

Hai model chia việc như sau:

| | Model kernel | Model userspace |
|---|---|---|
| Chạy ở | `flowml_policy.ko`, workqueue | `flowml-off` |
| Đầu vào | 32 gói đầu của flow | 32 gói đầu + chuỗi bộ đếm theo thời gian + các flow khác của cùng máy |
| Đặc trưng | 34 (số nguyên) | 220 (float) |
| Model | Random Forest 30 cây, sâu 12 (`k5.blob`) | XGBoost 5 × 200 cây (`off5.fcm`) |
| Số lần xét mỗi flow | 1, ngay sau khi đủ 32 gói | Nhiều lần trong suốt đời flow |
| Vai trò | Quyết định ngay khi đủ tin | Quyết định khi kernel không đủ tin; sửa nhãn về sau |

## 4. Đường đi của gói và của một flow

### 4.1 Gói

```
gói vào → conntrack → định tuyến → [hook flowml: ghi ring, đặt skb->priority]
        → [hook ECM: classifier, PCC, tạo rule PPE] → qdisc cổng ra
```

Hook của flowml đứng ở `NF_INET_POST_ROUTING` (IPv4 và IPv6), ưu tiên `NF_IP_PRI_NAT_SRC + 1`, tức ngay trước hook của ECM. Nhờ vậy khi ECM nhìn gói thì `skb->priority` đã mang ưu tiên của nhãn. Hook chỉ xử lý gói chuyển tiếp (có `skb_iif`), chỉ TCP/UDP, và luôn trả `NF_ACCEPT`.

### 4.2 Flow

1. Gói đầu tiên qua hook: core tạo entry, state `CAPTURE`. PCC trả *deny* nên ECM không offload.
2. Mỗi gói được ghi vào ring (chiều, cỡ, khoảng cách tới gói trước). Trong lúc này gói mang ưu tiên mặc định 1:40.
3. Đủ 32 gói: entry sang `INFER`, xếp vào workqueue. Policy tính 34 đặc trưng và chạy Random Forest.
4. Nếu tỉ lệ phiếu của nhãn thắng ≥ `conf_thresh` và flow được thu từ gói đầu: kernel nhận nhãn (nguồn `kernel`), phát `EV_RING` kèm 32 gói cho daemon.
5. Nếu không: entry sang `WAIT_USER`, core phát `FALLBACK_REQ` (ring + đặc trưng + nhãn của kernel). `flowml-off` chạy XGBoost và trả `SET_CLASS` (nguồn `user`). Quá `user_timeout_ms` thì dùng nhãn của kernel (nguồn `timeout`).
6. Có nhãn: entry sang `SET_PRIO`. Hook ghi ưu tiên của nhãn lên `skb->priority`. Khi đã thấy gói ở cả hai chiều (hoặc hết `setprio_timeout_ms`), core gọi *permit*.
7. ECM tạo rule PPE với qos tag lấy từ `skb->priority`. Entry ở `OFFLOADED`; gói không còn lên CPU.
8. Mỗi nhịp đồng bộ (~1 s) `flowml-off` đọc bộ đếm của mọi flow. Tại các mốc tuổi định trước nó chạy lại XGBoost. Nhãn mới khác nhãn cũ thì gửi `SET_CLASS`; core gỡ rule PPE (decel), quay về `SET_PRIO` với ưu tiên mới rồi permit lại.
9. Conntrack huỷ kết nối: core nhận `IPCT_DESTROY`, phát `EV_DESTROY`, xoá entry.

## 5. flowml_core.ko

Nguồn: `kmod/core/flowml_core.c`. Core không biết gì về model; nó giữ flow, thu gói, điều khiển offload và ưu tiên, và nói chuyện với userspace.

### 5.1 Bảng flow

- Hai bảng băm (`rhashtable`) trỏ tới cùng entry:
  - `by_ct`: khoá là con trỏ `nf_conn`, dùng trong hook (tra từ `skb`).
  - `by_tk`: khoá là tuple trước NAT đã sắp thứ tự, dùng trong callback PCC và khi userspace trả lời.
- Core không giữ tham chiếu tới `nf_conn`. Mỗi entry lưu một giá trị kiểm tra (`chk`) để phát hiện trường hợp địa chỉ `nf_conn` được cấp lại cho kết nối khác (đếm ở `stale_entry`).
- Entry bị xoá khi nhận `IPCT_DESTROY`. Entry của kết nối chưa confirmed và im quá 30 s bị dọn trong `sync_work` (đếm ở `gc`).
- Mỗi entry có `fid` (số thứ tự flow) và `seq` (tăng sau mỗi lần xin nhãn); userspace phải gửi lại đúng `key + fid + seq`, nếu không câu trả lời bị từ chối là cũ (`-ESTALE`, đếm ở `stale_reply`).

### 5.2 Hook gói và ring

- Flow tới cổng thuộc `bypass_ports` (đang là 53) không được quản lý.
- Ở `CAPTURE` / `RECAPTURE`, mỗi gói thành một bản ghi 4 byte:

  ```
  bit 31      bit 30..20     bit 19..0
  dir (1)     size (11)      iat_us (20)
  ```

  `dir` = 1 là chiều lên (từ phía khởi tạo). `size` là độ dài L3, chặn ở 2047. `iat_us` là khoảng cách tới gói trước, chặn ở 1 048 575 µs.
- skb GSO được tách thành từng segment để ring giống với gói trên dây.
- Ring chứa tối đa 100 bản ghi (`FLOWML_MAX_PKTS`); số gói thu thật lấy từ model (32).
- Ở mọi state, hook đặt `skb->priority` = `prio_up` hoặc `prio_down` của entry theo chiều gói.

### 5.3 Điều khiển offload qua PCC

- Callback PCC (`pcc_decide`): trả *deny* cho mọi state trừ `OFFLOADED`. Kết nối không có entry hoặc đang ở chế độ bypass thì *permit*.
- Vì callback bị giới hạn 1 lần/giây, core chủ động gọi API của PCC từ workqueue:
  - *permit* khi vào `OFFLOADED`; lặp lại thêm vài nhịp (`REPERMIT` = 2) phòng khi ECM chưa nhận.
  - *deny* khi quay lại thu gói (`RECAPTURE`).
  - *decel* khi đổi ưu tiên của flow đã offload (tham số module `decel_on_setprio`).
- Đăng ký PCC với `this_module = NULL` có chủ ý, để gỡ được module mà không bị ECM giữ.

### 5.4 Áp nhãn (`apply_class`)

1. Nếu độ tin < `accept_thresh`: dùng lớp `Background` nếu model có, không thì dùng ưu tiên mặc định (đếm ở `below_accept`). Cấu hình đang chạy đặt `accept_thresh = 0` nên bước này tắt.
2. Lấy `prio_up` / `prio_down` của nhãn từ bảng lớp trong blob model.
3. Ưu tiên thay đổi → state `SET_PRIO` (+ decel nếu đang offload). Ưu tiên không đổi → vào thẳng `OFFLOADED` và permit.
4. Phát `EV_CLASSIFIED` cho nhóm monitor.

### 5.5 Hai work định kỳ và hàng đợi suy luận

| Work | Chu kỳ | Việc |
|---|---|---|
| `fast_work` | 20 ms | Hết hạn capture → suy luận với số gói đang có (nếu ≥ `min_pkts`); hết hạn `WAIT_USER` → nhãn kernel, nguồn `timeout`; `SET_PRIO` xong khi đã thấy hai chiều hoặc hết hạn → permit |
| `sync_work` | `sync_period_ms` (1000) | Ghi lịch sử bộ đếm mỗi flow (8 cửa sổ gần nhất); kiểm tra drift → `EV_DRIFT` + thu lại; dọn entry treo |
| hàng đợi suy luận | theo sự kiện, có thứ tự | `infer_one`: gọi policy trong process context, quyết định theo mục 6 |

Cơ chế drift của kernel (so byte và cỡ gói trung bình của cửa sổ hiện tại với trung vị các cửa sổ trước; lệch quá `drift_ratio` trong `drift_len` cửa sổ liên tiếp thì thu lại 32 gói) vẫn có trong mã nhưng bị tắt trong cấu hình đang chạy (`min_rate_bps = 4 000 000 000`). Việc xét lại do `flowml-off` làm bằng bộ đếm, không cần đưa flow về CPU.

### 5.6 Chế độ (`enable`)

| Giá trị | Ý nghĩa |
|---|---|
| 0 | Bypass: không tạo entry, PCC permit mọi thứ |
| 1 | Quản lý đầy đủ |
| 2 | Chỉ theo dõi: thu và gán nhãn nhưng không chặn offload |

Khi chưa có policy hoặc chưa nạp model, chế độ hiệu dụng là 0.

### 5.7 Quan sát

- debugfs: `/sys/kernel/debug/flowml/flows`, `/sys/kernel/debug/flowml/stats`.
- 31 bộ đếm (`enum flowml_cnt`): `flows_created`, `flows_destroyed`, `bypass`, `pkts_seen`, `pkts_captured`, `capture_done`, `infer`, `fallback_req`, `fallback_ok`, `fallback_timeout`, `fallback_nolistener`, `fallback_overflow`, `stale_reply`, `permit`, `setprio_timeout`, `drift`, `recapture`, `pcc_cb`, `pcc_cb_deny`, `gc`, `model_load`, `event_drop`, `below_accept`, `relabel`, `midflow`, …
- 5 histogram log2 về độ trễ: `capture`, `queue`, `infer`, `fallback` (khứ hồi userspace), `total`.
- Mỗi flow mang thời gian riêng: `cap_us`, `queue_us`, `infer_us`, `user_us`, `total_us`.

## 6. Máy trạng thái

```
            gói đầu
               │
               ▼
          ┌─────────┐  đủ 32 gói   ┌───────┐  đủ tin & thu từ đầu   ┌──────────┐
          │ CAPTURE ├─────────────►│ INFER ├───────────────────────►│ SET_PRIO │
          └─────────┘              └───┬───┘                        └────┬─────┘
                                       │ không đủ tin / thu giữa chừng   │ thấy 2 chiều
                                       ▼                                 │ hoặc timeout
                                 ┌───────────┐ SET_CLASS / timeout       ▼
                                 │ WAIT_USER ├────────► SET_PRIO   ┌───────────┐
                                 └───────────┘                     │ OFFLOADED │
                                                                   └──┬─────┬──┘
              ┌───────────┐          reclassify / drift               │     │
   INFER ◄────┤ RECAPTURE │◄──────────────────────────────────────────┘     │
   (luôn hỏi  └───────────┘                                                 │
   userspace)              SET_CLASS với nhãn có ưu tiên khác → SET_PRIO ◄──┘
```

| State | Gói đi đâu | PCC | Rời state khi | Sang |
|---|---|---|---|---|
| `NEW` | CPU | deny | Entry vừa tạo | `CAPTURE` |
| `CAPTURE` | CPU, ghi ring | deny | Đủ 32 gói (hoặc hết `capture_timeout_ms` nếu đặt) | `INFER` |
| `INFER` | CPU | deny | Kernel đủ tin và flow thu từ đầu | `SET_PRIO` |
| | | | Không đủ tin hoặc thu giữa chừng | `WAIT_USER` |
| `WAIT_USER` | CPU | deny | `SET_CLASS` khớp / hết `user_timeout_ms` | `SET_PRIO` |
| `SET_PRIO` | CPU, ưu tiên mới | deny | Thấy cả hai chiều / hết `setprio_timeout_ms` | `OFFLOADED` |
| `OFFLOADED` | PPE | permit | `SET_CLASS` với nhãn có ưu tiên khác | `SET_PRIO` |
| | | | `RECLASSIFY` (hoặc drift nếu bật) | `RECAPTURE` |
| `RECAPTURE` | CPU, ghi ring | deny | Đủ 32 gói | `INFER` |
| bất kỳ | | | `IPCT_DESTROY` | xoá entry |

Nguồn của nhãn (`src`):

| Nguồn | Khi nào |
|---|---|
| `none` | Chưa có nhãn |
| `kernel` | Model kernel đủ tin, flow thu từ gói đầu |
| `user` | Userspace trả `SET_CLASS` |
| `timeout` | Userspace không trả lời kịp; dùng nhãn kernel |
| `kernel_low` | Không có ai nghe nhóm `fallback`, hoặc số yêu cầu đang chờ vượt `max_pending_user`; dùng nhãn kernel dù kém tin |
| `default` | Không suy luận được; dùng ưu tiên mặc định |

Quy tắc "thu giữa chừng" (`midflow`): flow đã từng thu lại, hoặc bộ đếm conntrack cho thấy flow đã có nhiều hơn `n + 8` gói khi capture xong. Khi đó 32 gói không phải là 32 gói đầu, model kernel không được tin và flow luôn được chuyển cho userspace.

## 7. flowml_policy.ko và model kernel

Nguồn: `kmod/policy/flowml_policy.c`, `include/flowml_kapi.h`, `include/flowml_eval.h`, `include/flowml_off32.h`.

### 7.1 Giao diện core ↔ policy

Policy đăng ký với core một bảng hàm (`struct flowml_policy_ops`):

| Hàm | Ngữ cảnh | Việc |
|---|---|---|
| `validate(blob, len)` | process | Kiểm tra blob trước khi core nhận |
| `infer(model, ring, n, feats, &cls, &conf)` | process (workqueue) | Tính đặc trưng và chạy cây |
| `drift(hist, params)` | atomic | Xét lịch sử bộ đếm |

Tách policy khỏi core để đổi thuật toán mà không đụng tới phần giữ flow và điều khiển offload. Toàn bộ mã tính toán nằm trong header `flowml_eval.h`, dùng chung cho module kernel và công cụ userspace (`k32host`, `flowml-fbd`), nên lúc huấn luyện và lúc chạy cho cùng con số.

### 7.2 Đặc trưng

Mọi giá trị là số nguyên có dấu 64 bit, fixed-point 32 bit phần lẻ (`FLOWML_FP = 32`); không dùng dấu phẩy động trong kernel. Mỗi đặc trưng được mô tả trong blob bằng 4 byte `{op, qty, dir, arg}`:

- `op`: `MIN`, `MAX`, `MEAN`, `STD`, `PCTL`, `SKEW`, `KURT`, `COUNT`, `SUM`, `RAW`, `UP_RATIO`, `UP_BYTES_RATIO`, `RATE`, `OFF32`.
- `qty`: cỡ gói (`SIZE`) hoặc khoảng cách gói (`IAT`). `dir`: cả hai, lên, xuống.

Model đang chạy dùng 34 đặc trưng: số gói (`COUNT`) và 33 giá trị `OFF32`, tính một lần cho mỗi ring bằng `flowml_off32()`:

| Chỉ số | Nhóm | Nội dung |
|---|---|---|
| 0–16 | Cấu trúc hỏi–đáp | Số yêu cầu (gói lên > 120 B); số khối tải xuống > 2000 B; cỡ khối trung vị và lớn nhất; byte mỗi yêu cầu; trung bình, phương sai, trung vị cỡ yêu cầu; khoảng cách trung vị và lớn nhất giữa các yêu cầu; tỉ lệ ACK; byte mỗi segment xuống; tổng byte xuống; thời gian khối dài nhất; cỡ ba yêu cầu đầu |
| 17–32 | Thống kê gói | Số gói; thời gian tới gói xuống đầu tiên; tổng thời gian; tỉ số khoảng cuối / RTT; tỉ lệ gói lên; byte lên; byte xuống; gói xuống lớn nhất; số gói > 1200 B; vị trí và thời điểm gói lớn đầu tiên; khoảng cách trung vị và lớn nhất giữa các gói xuống; tốc độ 16 gói cuối; byte xuống trong 12 gói đầu; số gói kể từ gói lên gần nhất |

### 7.3 Suy luận

- Random Forest 30 cây, sâu tối đa 12. Mỗi lá chứa một hàng phiếu 0..255 cho từng nhãn.
- Duyệt cây: tại node trong, đi trái (node kế tiếp) khi `feature <= thr`, ngược lại nhảy tới `right`. Chỉ số con luôn lớn hơn chỉ số cha nên vòng lặp chắc chắn dừng; `validate` kiểm tra điều này cùng với mọi chỉ số trong blob.
- Cộng hàng phiếu của 30 lá; nhãn thắng là nhãn nhiều phiếu nhất; độ tin = phiếu của nhãn thắng / số cây, thang 0..255.
- `pol_infer` dùng vùng nháp tĩnh có mutex (hàng đợi suy luận chạy tuần tự).

### 7.4 Định dạng blob model

Little endian, mỗi phần căn 8 byte, tối đa 16 MiB.

| Phần | Nội dung |
|---|---|
| Header 48 B (`flowml_blob_hdr`) | `magic` 0x4c4d4c46 ("FLML"), `version` 1, `type` 1 (cây), `n_class`, `n_feat`, `n_pkts`, `model_ver`, `size_off`, `n_trees`, `n_nodes`, `n_leaves`, `total_len` |
| `feat[n_feat]` | `{op, qty, dir, arg}` |
| `cls[n_class]` | `name[12]`, `prio_up`, `prio_down` |
| `root[n_trees]` | Chỉ số node gốc của mỗi cây |
| `node[n_nodes]` | `thr` (s64), `right` (u32), `feat` (u8; 0xff = lá, khi đó `right` là chỉ số hàng lá) |
| `leaf[n_leaves][n_class]` | Phiếu 0..255 |

Blob mang cả bảng lớp và ưu tiên của từng lớp, nên đổi cách ánh xạ nhãn → hàng đợi chỉ cần nạp blob khác. Model đang chạy: `off5/k5.blob`, 477 561 B, `model_ver` 6, `n_pkts` 32.

Nạp model: `flowmlctl load` gửi blob theo từng đoạn 16 KiB (`LOAD_MODEL`); core ghép lại, gọi `validate`, rồi thay con trỏ model qua RCU. Flow đang chạy giữ nhãn cũ.

## 8. flowml-off: model userspace và xét lại theo bộ đếm

Nguồn: `off5/flowml-off.c`, `offfeat.h`, `offtap.h`, `model5.h`.

### 8.1 Nguồn dữ liệu

| Nguồn | Cho gì |
|---|---|
| `FALLBACK_REQ` (nhóm `fallback`) | 32 gói của flow mà kernel không tự quyết; phải trả lời |
| `EV_RING` (nhóm `fallback`) | 32 gói của flow kernel đã tự quyết; không cần trả lời, giữ lại cho các lần xét sau |
| `GET_FLOWS` (dump) | Danh sách flow, state, nhãn, bộ đếm byte/gói mỗi chiều |
| Conntrack netlink | Bộ đếm của một flow "lính canh" để biết lúc PPE vừa đồng bộ |

Daemon chỉ xử lý flow IPv4 có chiều lên trùng chiều khởi tạo.

### 8.2 Bắt nhịp đồng bộ của PPE

PPE đẩy bộ đếm về conntrack khoảng mỗi 1,055 s. Nếu đọc lệch nhịp, mỗi lần đọc sẽ lẫn hai kỳ. Daemon chọn một flow đang bận làm lính canh, hỏi bộ đếm của nó mỗi 50 ms quanh thời điểm dự kiến; ngay khi bộ đếm nhảy, daemon dump toàn bộ flow một lần. Mỗi flow nhờ vậy có một chuỗi mẫu `(t, pkts_up, bytes_up, pkts_down, bytes_down)` đều nhịp.

### 8.3 220 đặc trưng (`offfeat.h`)

| Nhóm | Nội dung |
|---|---|
| Chung | Tuổi flow, số nhịp đã thấy, log tổng byte/gói mỗi chiều và các tỉ lệ |
| Chuỗi bộ đếm | Trên toàn bộ / 5 nhịp / 15 nhịp gần nhất × 4 chuỗi (byte, gói mỗi chiều) × 9 thống kê, cùng 3 tỉ lệ |
| Đợt tải | Các nhịp tải xuống > 20 kB: số đợt, cỡ, khoảng cách |
| Nhịp có yêu cầu | Các nhịp có byte lên đáng kể |
| Hình dạng | Cỡ gói trung bình theo thời gian (`shape()`) |
| Cùng máy | Các flow khác của cùng client trong 30 s gần nhất |
| 32 gói đầu | 17 đặc trưng khối hỏi–đáp (`objs()`) + 16 đặc trưng gói (`pkts()`), chỉ số 187..219; đặt −1 khi flow bị thu giữa chừng |

Tám vị trí từng chứa cờ giao thức/cổng/dải địa chỉ luôn bằng 0; model không tách trên chúng.

### 8.4 Model và quyết định

- File `FCM5`: header (`nfeat`, `ntree`, `nnode`, `bias[2][5]`), mảng gốc, mảng node. Cây thứ *i* thuộc nhãn *i mod 5*.
- `predict5`: cộng giá trị lá theo nhãn, cộng độ lệch theo tuổi flow, softmax, chọn nhãn điểm cao nhất. Không có nhãn "không biết".

  | Tuổi flow | Độ lệch cộng vào log-xác suất |
  |---|---|
  | < 1,5 s | RTVideo +0,5; Voice +0,5 |
  | ≥ 1,5 s | Game +1,25 |

- Lần xét đầu (trả lời `FALLBACK_REQ`): luôn gửi `SET_CLASS`.
- Flow kernel đã tự quyết (`EV_RING`): nhãn kernel đứng yên cho tới lần xét định kỳ đầu tiên.
- Flow thu giữa chừng, đã có nhãn và chưa tới 15 kB: giữ nhãn cũ.

### 8.5 Xét lại định kỳ

- Chỉ xét flow đã chuyển hơn 15 kB.
- Mốc tuổi (giây): 0, 1, 2, 3, 5, 8, 12, 16, 20, 30, 45, 60, 90, 120, 180, 240, 300, 420, 600, sau đó mỗi 60 s.
- Tại mỗi mốc: tính 220 đặc trưng, chạy model, gửi `SET_CLASS` kèm độ tin. Nếu độ tin thấp hơn `accept_thresh` của kernel thì giữ nhãn hiện tại.
- Core nhận `SET_CLASS` cho flow đang `OFFLOADED`: cùng nhãn → chỉ cập nhật độ tin; khác nhãn → đếm `relabel`, gọi `apply_class` (mục 5.4), rule PPE được gỡ và tạo lại với ưu tiên mới.
- `-ESTALE` (flow vừa đổi `seq`): thử lại ở nhịp sau.
- Flow `OFFLOADED` mà daemon chưa từng thấy gói (daemon khởi động sau): gửi `RECLASSIFY` để core thu lại 32 gói, tối đa 16 flow mỗi nhịp.

### 8.6 Ghi dữ liệu huấn luyện

`-R FILE` / `-r FILE` ghi hàng đặc trưng của từng lần xét ra file (giới hạn 40 MB). Hàng ghi trên board có đúng định dạng model thấy lúc chạy và được đưa thẳng vào tập huấn luyện.

## 9. QoS: từ nhãn tới hàng đợi PPE

```
nhãn ──► bảng lớp trong blob ──► prio_up / prio_down (classid, vd 0x10010 = 1:10)
     ──► hook ghi skb->priority ──► ECM (ecm_classifier_dscp) chép sang qos tag của rule PPE
     ──► PPE xếp gói vào lớp ppehtb tương ứng trên eth0
```

`tools/qos_setup.sh up` dựng:

| Lớp | Ưu tiên | Nhãn | Cấu hình |
|---|---|---|---|
| 1:10 | 0 (cao nhất) | Voice, Game | rate 10 Mbit, ceil 1000 Mbit, `ppepfifo` limit 200 |
| 1:20 | 1 | RTVideo | như trên |
| 1:30 | 2 | VStream | như trên |
| 1:40 | 3 | Other, flow chưa có nhãn | như trên, lớp mặc định |

Script cũng tắt PAUSE của cổng PPE (`ssdk_sh port txfcstatus set 2 disable`), bật `ecm_classifier_dscp/enabled`, và gọi `ecm_db/defunct_all` để các kết nối đang chạy được tạo lại rule. `flowmlctl check up=DEV down=DEV` đối chiếu classid trong model với `tc class show`.

## 10. Giao diện netlink

Generic netlink, family `flowml`, version 1 (`include/flowml_uapi.h`). Hai nhóm multicast: `fallback` (cho daemon suy luận) và `monitor` (cho giám sát).

| Lệnh (userspace → kernel) | Thuộc tính | Việc |
|---|---|---|
| `GET_FLOWS` | dump, hoặc `A_FID` / `A_CT_ID` | Trả `struct flowml_flow_info` của mọi flow hoặc một flow |
| `GET_STATS` | | Trả `struct flowml_stats`: bộ đếm, histogram, bảng lớp, tham số, thông tin model |
| `SET_CLASS` | `A_KEY`, `A_FID`, `A_SEQ`, `A_CLS`, `A_CONF` | Trả lời fallback hoặc đổi nhãn flow đã offload |
| `LOAD_MODEL` | `A_MODEL_TOTAL`, `A_MODEL_OFF`, `A_MODEL_CHUNK` | Nạp blob theo đoạn; áp dụng khi `off + len == total` |
| `UNLOAD_MODEL` | | Bỏ model; chế độ hiệu dụng về bypass |
| `SET_PARAM` | `A_PARAMS` (cả struct) | Đổi tham số |
| `MON_ON` / `MON_OFF` | | Bật/tắt event cho nhóm `monitor` |
| `RECLASSIFY` | `A_FID` / `A_CT_ID` / không có = tất cả | Đưa flow về thu lại 32 gói |

| Event (kernel → userspace) | Nhóm | Thuộc tính |
|---|---|---|
| `EV_FALLBACK_REQ` | `fallback` | `A_FLOW`, `A_KEY`, `A_SEQ`, `A_RING`, `A_FEATS`, `A_DEADLINE_MS` |
| `EV_RING` | `fallback` | `A_FLOW`, `A_KEY`, `A_FID`, `A_SEQ`, `A_RING` |
| `EV_CLASSIFIED` | `monitor` | `A_FLOW` |
| `EV_DRIFT` | `monitor` | `A_FLOW` |
| `EV_DESTROY` | `monitor` | `A_FLOW` |

`struct flowml_flow_info` mang: `fid`, `ct_id`, state, nhãn và độ tin hiện tại, nguồn, nhãn và độ tin của riêng kernel (`k_cls`, `k_conf`), tuple gốc và tuple sau NAT, `prio_up/down`, `seq`, số gói đã thu, số lần thu lại, các mốc thời gian, bộ đếm byte/gói mỗi chiều, và 8 cửa sổ lịch sử.

Userspace dùng client netlink tối giản trong `user/nl.h` (board không có libnl).

## 11. Tham số

`struct flowml_params`, đổi bằng `flowmlctl set NAME=VALUE`. Cột "Đang chạy" là giá trị sau `off5/start.sh`.

| Tham số | Đang chạy | Ý nghĩa |
|---|---|---|
| `enable` | 1 | Chế độ (mục 5.6) |
| `n_pkts` | 0 → lấy từ model (32) | Số gói thu |
| `min_pkts` | 32 | Dưới mức này không suy luận |
| `capture_timeout_ms` | 0 | Không giới hạn thời gian thu |
| `conf_thresh` | 230 (`CONF=` khi chạy `start.sh`) | Kernel tự quyết khi độ tin ≥ ngưỡng; 256 = mọi flow hỏi userspace |
| `accept_thresh` | 0 | Nhãn kém tin hơn ngưỡng bị đưa về lớp mặc định; 0 = tắt |
| `user_timeout_ms` | 100 | Thời gian chờ `SET_CLASS` |
| `max_pending_user` | 256 | Số yêu cầu fallback chờ đồng thời |
| `setprio_timeout_ms` | 200 | Chờ thấy gói cả hai chiều trước khi permit |
| `sync_period_ms` | 1000 | Chu kỳ `sync_work` |
| `drift_ratio_x16`, `drift_len` | 48 (3×), 3 | Ngưỡng và độ dài của drift |
| `min_rate_bps` | 4 000 000 000 | Flow chậm hơn mức này không xét drift; giá trị này tắt drift |
| `min_recap_gap_ms`, `max_recap_concurrent` | 10 000, 64 | Giới hạn thu lại |
| `default_prio_up/down` | 1:40 | Ưu tiên khi chưa có nhãn |
| `infer_on_destroy` | 0 | Suy luận flow kết thúc trước khi đủ gói (chỉ để thống kê) |
| `bypass_ports` | 53 | Tối đa 8 cổng không quản lý |
| `mon_events` | 1 (`flowml-mon` bật bằng `MON_ON`; mặc định 0) | Phát event cho nhóm `monitor` |

Tham số module (lúc `insmod`): `decel_on_setprio`.

## 12. Công cụ userspace khác

### 12.1 flowmlctl (`user/flowmlctl.c`)

| Lệnh | Việc |
|---|---|
| `stats` | Số flow theo state / nhãn / nguồn, bộ đếm, p50/p99 độ trễ, bảng lớp, tham số |
| `flows [STATE]` | Liệt kê flow |
| `flow FID` | Một flow kèm 8 cửa sổ lịch sử |
| `load MODEL.blob` / `unload` | Nạp / bỏ model kernel |
| `set NAME=VALUE ...` | Tham số; nhận `1:10` cho classid, `90%` cho `conf_thresh`, `bypass_ports=53,123` |
| `mon on|off` | Event giám sát |
| `reclassify [FID]` | Thu lại một flow hoặc tất cả |
| `check up=DEV down=DEV` | Đối chiếu bảng lớp với `tc class show` |

### 12.2 flowml-mon và web (`user/flowml-mon.c`, `user/web/`)

- `flowml-mon --http 8088 --bind br-lan,eth0.1 [--interval MS] [--watch] [--log FILE]`.
- Dump `GET_STATS` định kỳ; chỉ dump `GET_FLOWS` khi có người đang xem (ngừng sau 10 s không ai hỏi). Giữ 512 event gần nhất từ nhóm `monitor`.
- Trang HTML nhúng sẵn trong binary (`web/index.html` → `web_page.h`, `web/debug.html` → `web_debug.h`).

| Endpoint | Nội dung |
|---|---|
| `/` , `/debug` | Trang chính, trang gỡ lỗi |
| `/api/stats` | Snapshot `flowml_stats` |
| `/api/flows?state=&cls=&q=&sort=&limit=&offset=` | Danh sách flow |
| `/api/flow?id=FID` | Một flow kèm lịch sử |
| `/api/events?since=N` | Event mới |
| `/api/set?accept_thresh_pct=0..100` | Đổi `accept_thresh`; chỉ nhận từ phía LAN |

Trang chính không hiện flow chưa đủ 32 gói (state `NEW`, `CAPTURE`, nguồn `none`) và có ô đếm số lần đổi nhãn sau offload.

### 12.3 flowml-fbd (`user/flowml-fbd.c`)

Daemon fallback đời trước: trả lời `FALLBACK_REQ` bằng một blob cây lớn hơn chạy cùng mã `flowml_eval.h`. Vẫn được build nhưng `start.sh` dùng `flowml-off` thay cho nó.

### 12.4 flowml_probe.ko (`kmod/probe`)

Module kiểm tra: với vài chục gói chuyển tiếp đầu tiên, đọc các trường phụ thuộc layout (`sk_buff`, `nf_conn`, phần mở rộng acct) bằng `copy_from_kernel_nofault()` và so với nội dung gói. Dùng trước khi nạp core lên một firmware mới.

## 13. Huấn luyện và xuất model

```
PCAP / phiên ghi trên board ──► FLOWS.txt ──► k32host (flowml_off32.h) ──► bảng 33 đặc trưng
                                                    └─► kdata.py ─► kfinal.py ─► k5.blob

hàng đặc trưng do flowml-off -R ghi trên board ─┐
bộ fil_relabeling, phiên pi42, nhãn người dùng ─┴─► common9.py ─► final14.py ─► off5.fcm
```

| | Kernel | Userspace |
|---|---|---|
| Script | `off5/kfinal.py` (bảng từ `off5/kdata.py`) | `off5/final14.py` (nền `off5/common9.py`) |
| Thuật toán | Random Forest: 30 cây, sâu 12, `min_samples_leaf` 15, `max_features` 0,35 | XGBoost đa lớp: 200 vòng × 5 nhãn |
| Đầu ra | `off5/k5.blob`; ngưỡng = ⌊thr · 2³²⌋ | `off5/off5.fcm` (`FCM5`), kèm `bias[2][5]` |
| Bản đóng băng | `frozen_k5.sha256` | `off5/off5s.fcm` + `frozen_off5s.sha256` (`off5.fcm` là cùng nội dung) |

Dữ liệu: bộ fil_relabeling; phiên thật ghi trên board; phiên tải và xem video từ pi42; cuộc gọi Google Meet (Voice); các lượt tải nhiều kết nối song song (`par_dl.py`, Other); các flow người dùng gán nhãn khi quan sát board (`off5/data/user_labels.tsv` — địa chỉ trong file chỉ để chọn hàng, model không thấy chúng).

Kiểm chứng tương đương: `off5/k32host FLOWS.txt 32 k5.blob` chạy đúng mã kernel trên máy build để so với sklearn; `off5/offreplay.c` phát lại log đã ghi theo đúng thứ tự thời gian qua mã tính đặc trưng của board (`offtap.h`, `offfeat.h`) để sinh hàng đặc trưng.

`tools/export_model.py` là bộ xuất blob tổng quát cho model sklearn dùng các đặc trưng thống kê (`len_*`, `iat_*`, …); model đang chạy được `kfinal.py` ghi trực tiếp.

## 14. Build, triển khai, khởi động và gỡ

Build chéo bằng `Makefile` gốc (toolchain `../base/toolchain`, cần cây kernel và header của ECM); kết quả ở `out/`: `flowml_core.ko`, `flowml_policy.ko`, `flowmlctl`, `flowml-mon`, `flowml-off`, `flowml-fbd`. Binary userspace link tĩnh.

Trên board mọi thứ nằm ở `/tmp/flowml/`.

`off5/start.sh` theo thứ tự:

1. `accel_delay_pkts = 0`.
2. `insmod flowml_core.ko`, `insmod flowml_policy.ko`.
3. `flowmlctl set conf_thresh=${CONF:-230} accept_thresh=0 min_rate_bps=4000000000`.
4. `flowmlctl load k5.blob`.
5. `flowml-off off5.fcm -v`.
6. `qos_setup.sh up`.
7. `flowml-mon --http 8088 --bind br-lan,eth0.1`.

`off5/stop.sh` làm ngược lại. `off5/guard.sh` tự chạy `stop.sh` nếu sau 180 s không thấy file `/tmp/flowml/ok`, để board tự hồi phục khi mất kết nối lúc thử.

Thứ tự trong core:

- Khởi tạo: workqueue → bảng flow → genetlink → notifier conntrack → hook netfilter → debugfs → đăng ký PCC sau cùng (ECM chỉ bắt đầu hỏi khi mọi thứ đã sẵn).
- Gỡ: huỷ đăng ký PCC trước tiên → hook → notifier → genetlink → dừng work → xoá mọi entry. Sau khi gỡ, ECM offload mọi kết nối như khi chưa có flowml.
- `flowml_policy` phải được gỡ trước `flowml_core`.

## 15. Hành vi khi một thành phần vắng mặt

| Tình huống | Hành vi |
|---|---|
| Chưa nạp policy hoặc model | Chế độ hiệu dụng 0: flow mới được offload ngay, không có nhãn |
| `flowml-off` không chạy | Không ai nghe nhóm `fallback` → mọi flow nhận nhãn kernel (`kernel` hoặc `kernel_low`), không có xét lại |
| `flowml-off` trả lời chậm | Sau `user_timeout_ms` dùng nhãn kernel (`timeout`); câu trả lời tới muộn bị từ chối |
| Quá nhiều yêu cầu chờ | Vượt `max_pending_user` → nhãn kernel (`kernel_low`) |
| `flowml-off` khởi động sau | Flow đã offload được `RECLASSIFY` dần, 16 flow mỗi nhịp |
| Flow kết thúc trước khi đủ 32 gói | Không có nhãn; đi lớp mặc định 1:40 trên CPU suốt đời flow |
| Flow chỉ có một chiều | Rời `SET_PRIO` sau `setprio_timeout_ms` |
| `flowml-mon` không chạy | Không ảnh hưởng tới phân loại |
| Gỡ module | Mọi kết nối trở lại offload bình thường |

## 16. Bố cục mã nguồn

| Đường dẫn | Nội dung |
|---|---|
| `include/flowml_uapi.h` | Định nghĩa chung kernel ↔ userspace: ring, state, tham số, bộ đếm, blob, netlink |
| `include/flowml_kapi.h` | Giao diện core ↔ policy |
| `include/flowml_eval.h`, `flowml_off32.h` | Kiểm tra blob, đặc trưng, duyệt cây, drift (số nguyên; dùng chung kernel và userspace) |
| `kmod/core/` | `flowml_core.ko` |
| `kmod/policy/` | `flowml_policy.ko` |
| `kmod/probe/` | `flowml_probe.ko` |
| `user/` | `flowmlctl`, `flowml-mon` (+ `web/`), `flowml-fbd`, `nl.h` |
| `off5/` | `flowml-off`, đặc trưng và model userspace, script huấn luyện, model, `start.sh` / `stop.sh` / `guard.sh` |
| `tools/` | `qos_setup.sh`, `export_model.py`, `dut_load.sh`, `env.sh` |
| `design/` | Tài liệu này; hình `flowml_design.svg/png` và script sinh hình `gen_flowml_design.py` |
| `PLAN.md` | Trạng thái đang chạy, kết quả đo, cách chạy trên board |
