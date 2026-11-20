# Dữ liệu và query

## Đồ thị lớn

| Dữ liệu | Đỉnh | Cạnh có hướng | Tệp gốc |
|---|---:|---:|---|
| Pokec | 1.632.803 | 30.622.564 | `snap/soc-pokec-relationships.txt.gz` |
| LiveJournal1 | 4.847.571 | 68.993.773 | `snap/soc-LiveJournal1.txt.gz` |

Nguồn: https://snap.stanford.edu/data/soc-Pokec.html và
https://snap.stanford.edu/data/soc-LiveJournal1.html.
Thông tin tải nằm trong `snap/manifest.json`.

Mỗi dòng SNAP là cạnh có hướng `FromNodeId ToNodeId`. Các đỉnh có nhãn 0;
ID gốc được giữ trong kết quả. Đỉnh cô lập không có mặt trong edge list;
nếu cần biểu diễn, dùng định dạng `.graph`.

Mỗi tệp gốc đã có cache `.txt.gz.tcsr` và metadata `.tcsr.source.json`.
Giữ các tệp này để chạy nhanh và kiểm tra độ mới của cache. Có thể truyền
thẳng `.tcsr` vào `run.py`; không cần giải nén lại.

Tải lại khi cần:

```sh
python3 scripts/download_datasets.py all
```

Chuyển đổi riêng khi dữ liệu thay đổi:

```sh
python3 scripts/convert_graph.py datasets/snap/soc-pokec-relationships.txt.gz
```

## Query

[queries/motifs](queries/motifs/README.md) có **30 mẫu: 10 mẫu cho mỗi cỡ 3,
4 và 6 đỉnh**, kèm hình minh họa, manifest và file `.graph` dùng trực tiếp.
Tất cả có nhãn 0, không self-loop, liên thông yếu và không trùng đẳng cấu có
hướng trong từng cỡ. Bộ 3 đỉnh dùng hướng cạnh để tạo đủ 10 mẫu khác nhau.

Chạy từng mẫu riêng theo [hướng dẫn chính](../README.md). Kết quả mới chỉ được
tạo khi bạn chạy; repo không giữ kết quả hay dữ liệu benchmark cũ.
