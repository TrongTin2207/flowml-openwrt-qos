# off5: 5 lớp trong flowml, không cần gói sau offload (2026-12-17)

- Kernel (`flowml_core`) giữ 32 gói đầu, gửi lên `flowml-off`; sau đó flow được offload, `flowml-off` đọc bộ đếm PPE qua conntrack mỗi ~1,05 s và đổi nhãn bằng SET_CLASS khi flow đang OFFLOADED (counter `relabel`).
- Model đang dùng: `off5j.fcm` (final14.py = final11 + tải nhiều kết nối song song từ pi `par_dl.py`/`par_rows.py` = Other + các flow user gán nhãn trực tiếp trong `data/user_labels.tsv`: Discord video = RTVideo, Meet voice trên .113 = Voice). Daemon `-R FILE` ghi đặc trưng mọi flow (kể cả 443), `-r` bỏ 80/443. Bản trước: `off5g.fcm` (final11.py; thêm cuộc gọi Google Meet của user = Voice; không cổng/giao thức/dải IP; flow bắt giữa chừng: 33 đặc trưng gói đầu = -1) (XGBoost 5 x 200 cây, 220 đặc trưng). Model kernel: `k5.blob` (xem dưới). Thiết kế đầy đủ: `../PLAN.md`.
- Dữ liệu: fil_relabeling + phiên thật trên board + game TCP giả lập (`aug_tcp.py`) + kết nối giữ nhịp / đường hầm làm Other.
- Không có luật cứng: nhãn chỉ do model quyết định (yêu cầu của user 2026-12-17).
- Nhãn fil_relabeling coi mọi flow TCP trong file game là Other; game TCP chỉ có dữ liệu giả lập.
- Chạy trên board: `/tmp/flowml/start.sh`, gỡ: `/tmp/flowml/stop.sh`.- Thứ tự dựng: prep_fil.py, offreplay, cv5.py, final5.py, hold.py, aug_tcp.py, aug_cv.py, final6.py. Chấm: score_rows.py (đặc trưng ghi bằng -r), score_demo.py (phiên trình duyệt).

## Tách kernel / userspace (2026-12-18)
- Kernel (`flowml_policy`): model `k5.blob` (RandomForest 30 cây, kfinal.py) trên 33 đặc trưng số nguyên của 32 gói đầu (`include/flowml_off32.h`, op `FLOWML_OP_OFF32`). Tự gán nhãn khi tỷ lệ phiếu >= 230/255 (`conf_thresh=230`), và gửi 32 gói cho daemon bằng `FLOWML_EV_RING`.
- Không đủ tin, hoặc flow bị bắt giữa chừng (counter `midflow`): hỏi userspace như cũ.
- Userspace (`flowml-off`, `off5g.fcm`): xét lại mọi flow từ nhịp PPE đầu tiên, đổi nhãn bằng SET_CLASS.
- Quay về kiểu cũ (mọi flow hỏi userspace): `CONF=256 sh start.sh`.- Kiểm tra: cvk.py / cvk2.py (so với XGBoost ở lần xét đầu, theo ứng dụng chưa học), kcheck.py (C của kernel = sklearn), score_split.py (phiên thật).
