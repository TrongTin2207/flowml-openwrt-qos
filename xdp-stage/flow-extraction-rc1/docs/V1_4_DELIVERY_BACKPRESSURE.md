# Flow Extraction v1.4 — Window Delivery & Backpressure

**Phạm vi**: giữ nguyên XDP flow parsing/tracking/windowing đã PASS trên Pi (v1.3.2), sửa userspace exporter và bổ sung giám sát dung lượng hàng đợi. Không triển khai mô hình ML hoặc policy QoS. Chưa thử v1.4 trên kernel Raspberry Pi hoặc OpenWrt tại thời điểm đóng gói.

## 1. Vấn đề và cách xử lý

| Tình huống | v1.3.2 | v1.4 |
|---|---|---|
| Disk lỗi, CSV chưa ghi nhưng key đã bị xóa | Có thể mất window vĩnh viễn | `peek` -> ghi CSV -> `fflush` + `fsync` -> xóa map; lỗi ghi/sync giữ key |
| Process bị kill ngay sau khi ghi CSV nhưng trước khi xóa map | Không đảm bảo phục hồi | Dùng **at-least-once**: key có thể được phát lại; downstream phải dedup |
| CSV đã có dữ liệu trước khi khởi động lại exporter | `fopen(...,"w")` ghi đè file cũ | Chế độ append, chỉ tạo header khi file rỗng, so sánh header cũ với N |
| Tail bị ghi dở khi crash | CSV hỏng ở dòng cuối | Tự cắt phần đuôi thiếu newline trước khi append tiếp |
| Chạy hai exporter đồng thời cùng map | Có nguy cơ tranh chấp | Khóa độc quyền dựa trên BPF map ID và khóa file CSV |
| Hàng đợi BPF đầy | XDP dùng `BPF_NOEXIST`, tăng `windows_lost` | Giữ hành vi không ghi đè, thêm `queue_status` và cảnh báo threshold |
| Thứ tự window | Sort trong mỗi batch | Giữ sort từng batch; **không bảo đảm thứ tự toàn cục giữa batch** |

**Cảnh báo quan trọng**: Chương trình XDP không chặn packet để chờ exporter. Khi tốc độ sinh window vượt tốc độ tiêu thụ và map đầy, **window mới bị drop có đếm `windows_lost`**. Do đó bản này cung cấp *bounded queue, at-least-once delivery, observable drops*, không phải hệ thống không mất dữ liệu hoặc exactly-once.

## 2. Định danh phục hồi

Dùng khóa `(file/run_id, flow_id, subflow_idx)` trong CSV. `flow_id` là hash của canonical 5-tuple và thời điểm khởi đầu generation; hash không có bảo đảm tuyệt đối không collision. Cần chọn `--run-id` duy nhất cho từng lần chạy. Trên một flow, nếu map từng đầy, chỉ số window có thể nhảy (ví dụ `0,1,2,3,5` khi window 4 bị drop); downstream có thể nhận ra gap.

CSV append không tự lọc row duplicate nếu process chết sau fsync và trước map deletion: cần dedup ở pipeline nhận dữ liệu. Nếu yêu cầu *exactly-once end-to-end* thực sự thì cần transaction/journal bền vững và acknowledgement từ consumer; chưa có trong v1.4.

## 3. Biên dịch và kiểm thử trên Raspberry Pi

**Giải nén từ thư mục cha**, không giải nén bên trong `FlowExtraction_FastTrack_v1`:

```bash
cd ~/flow-check-build-repo
unzip -o ~/FlowExtraction_FastTrack_v1_4_DELIVERY.zip
cd FlowExtraction_FastTrack_v1
make host test
# XDP source không thay đổi chức năng; build lại nếu cần stress object
make bpf
bash tests/pi_smoke_v13.sh
bash tests/pi_smoke_v13.sh --timeout
bash tests/pi_backpressure_v14.sh
```

`pi_backpressure_v14.sh` **không attach interface**. Nó biên dịch cùng XDP source với `FLOW_PENDING_CAPACITY=4` trong **object thử nghiệm riêng**; phát 40 packet vào `bpftool prog run`, xác minh `windows_ready=4`, `windows_lost=1`, và queue đang đầy 4/4. Sau đó thử output `/dev/full` để chắc chắn map vẫn giữ nguyên; export 4 window, xác minh hàng đợi rỗng; tiếp tục phát 8 packet và append vào cùng CSV, kiểm tra index `[0,1,2,3,5]` (window 4 mất do đầy map). Lưu CSV và stats trong `build/flowpress14_*.{csv,txt}`. Script chỉ xóa pin của bài thử.

Unit tests host thêm: `test_delivery_commit` giả lập lỗi write/sync/delete và yêu cầu `sync` phải xảy ra trước `delete`, `test_export_csv_resume` kiểm tra header, phục hồi tail và reject khác N.

## 4. Sử dụng khi chạy liên tục

```bash
sudo ./build/export_windows --map /sys/fs/bpf/<TEST_MAPS>/flow_windows \
  --out /path/to/output/run_001.csv --n 64 --run-id run_001 --interval-ms 50

# Theo dõi số lượng window chờ xuất
sudo ./build/queue_status --map /sys/fs/bpf/<TEST_MAPS>/flow_windows --warn-percent 80

# Kiểm tra cửa sổ đã mất, không chỉ dựa vào map occupancy
sudo ./build/flow_status --map /sys/fs/bpf/<TEST_MAPS>/flow_stats
```

- Nếu `pressure_warning=1`, tăng tần suất exporter, giảm số flow cần quan sát, nâng dung lượng map có kiểm chứng, hoặc bổ sung tầng consumer nhanh hơn. Không có backpressure lên đường đi packet.
- Nếu `windows_lost>0`, đã có dữ liệu thiếu; đừng báo cáo pipeline hoàn toàn đầy đủ.
- `queue_status` là phép đếm snapshot; khi concurrent writer/reader, tỷ lệ có thể thay đổi trong lúc duyệt.
- Với `--once`, exporter cố drain đến khi không tìm thấy thêm window ở thời điểm đó. Nếu producer còn chạy liên tục, `--once` có thể chạy lâu; nên dừng producer trước phép snapshot.
- Không đổi `--n` khi append vào CSV có N khác; exporter sẽ reject header. Đặt một CSV/`run-id` mới cho mỗi lượt thử.

## 5. Giới hạn v1.4

1. **At-least-once, không exactly-once**; downstream dedup theo khóa mô tả trên.
2. Fsync/CSV append có chi phí I/O; batch size 64 được chọn để cân bằng thời gian đồng bộ và dung lượng backlog. Chưa benchmark trên Pi/OpenWrt.
3. Không có cơ chế GC trạng thái flow khi XDP đang attach; `flow_gc` vẫn chỉ hỗ trợ detached maintenance.
4. Không đảm bảo temporal global ordering giữa các batch; chỉ thứ tự trong batch.
5. Không bảo đảm writer và reader sẽ giữ được mọi window dưới overload kéo dài; map đầy sẽ có drop có đếm.
6. Chưa parity packet length/NAT với capture thực tế, chưa test OpenWrt; `packet_length` offline có thể khác IPv4 length của XDP.
