# FlowML: phân loại sớm lưu lượng và đảm bảo QoS trên router OpenWrt

Mã nguồn, file cấu hình và tài liệu đi kèm đồ án tốt nghiệp *Nghiên cứu và triển khai hệ thống đảm bảo chất lượng dịch vụ mạng sử dụng học máy trên nền tảng OpenWrt* (Đại học Bách khoa Hà Nội, 2027).

Nền tảng thử nghiệm: board VNPT dùng SoC Qualcomm IPQ5332, OpenWrt, kernel 6.6.47 (aarch64), có bộ tăng tốc phần cứng PPE và trình quản lý kết nối ECM.

## Cấu trúc kho

| Thư mục | Nội dung |
|---|---|
| `flowml/kmod/` | Module kernel: `core` (móc netfilter, máy trạng thái luồng, điều khiển tăng tốc qua PCC), `policy` (mô hình Random Forest trong kernel), `probe` (module đo thử) |
| `flowml/include/` | Header dùng chung giữa kernel và không gian người dùng (`flowml_uapi.h`, `flowml_eval.h`, `flowml_off32.h`) |
| `flowml/off5/` | Daemon `flowml-off.c` (XGBoost, 220 đặc trưng) cùng các script huấn luyện, đánh giá và xuất mô hình |
| `flowml/user/` | Công cụ điều khiển `flowmlctl`, giám sát `flowml-mon`, `flowml-fbd` và trang web theo dõi |
| `flowml/tools/` | Xuất mô hình, kiểm tra kernel so với sklearn, cấu hình hàng đợi QoS, phát lại lưu lượng |
| `flowml/models/` | Mô hình đang chạy trên board: `k5.blob` (kernel) và `off5.fcm` (daemon) |
| `flowml/design/`, `flowml/PLAN.md` | Tài liệu thiết kế và kế hoạch triển khai |
| `flowml/logs/` | Log đo trên board |
| `board/` | Script chạy trên board: `start.sh`, `stop.sh`, `guard.sh`, `qos_setup.sh`, `cpu.sh` |
| `experiments/` | Script thí nghiệm Chương 5 (`exp1_qos`, `exp2_hybrid`) và bảng tổng hợp kết quả `results/*/summary.md` |
| `xdp-stage/` | Mã nguồn giai đoạn XDP/eBPF: khối kiểm tra luồng và trích xuất đặc trưng (RC1, v3), Random Forest chạy trong XDP, tác tử phân loại, bộ script triển khai lại |
| `docs/` | Mô tả dữ liệu huấn luyện (`DATA_SUMMARY.md`) |

## Biên dịch và chạy

Các module kernel cần cây mã nguồn kernel của firmware board và toolchain aarch64 tương ứng; đường dẫn được khai báo trong các `Makefile`. Trên board:

```sh
# chép module, daemon và mô hình vào /tmp/flowml rồi
sh /tmp/flowml/start.sh      # nạp module, cấu hình hàng đợi, chạy daemon
sh /tmp/flowml/stop.sh       # gỡ và trả board về trạng thái cũ
```

Các thay đổi trên board đều đặt trong `/tmp` (tmpfs) và có script gỡ đi kèm.

## Lưu ý

- Dữ liệu huấn luyện (bản thu PCAP, file nhãn, đặc trưng đã trích) thuộc phòng thí nghiệm và không nằm trong kho. Các script huấn luyện đọc dữ liệu theo đường dẫn tuyệt đối dạng `/home/user/vnpt/...`; cần chỉnh lại cho phù hợp.
- Thông tin truy cập phòng thí nghiệm đã được lược bỏ. Các script trong `experiments/env.sh` và `flowml/tools/env.sh` dùng `SSH_ASKPASS` với file trợ giúp không có trong kho; địa chỉ máy nhảy, LANforge và Raspberry Pi được thay bằng giá trị giữ chỗ dạng `<...>`.
- Kết quả thô của các lần đo không được đưa lên do dung lượng; mỗi thí nghiệm giữ `summary.md`, `summary.json` và `meta.txt`.
- File đã biên dịch (`.ko`, `.o`, chương trình cho board) và các phiên bản mô hình trung gian được lược bỏ; mô hình của giai đoạn XDP có thể sinh lại bằng `rf_export.py`.
