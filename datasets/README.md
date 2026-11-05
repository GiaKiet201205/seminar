# Dữ liệu đang sử dụng

Thư mục này chỉ giữ hai data graph thực nghiệm là mạng xã hội có hướng từ Stanford SNAP:

| Bộ dữ liệu | Đỉnh | Cạnh có hướng | Tệp đầu vào |
|---|---:|---:|---|
| soc-Pokec | 1.632.803 | 30.622.564 | `snap/soc-pokec-relationships.txt.gz` |
| soc-LiveJournal1 | 4.847.571 | 68.993.773 | `snap/soc-LiveJournal1.txt.gz` |

Nguồn: https://snap.stanford.edu/data/soc-Pokec.html và
https://snap.stanford.edu/data/soc-LiveJournal1.html.
URL tải và thông số tham chiếu có trong `snap/manifest.json`.

Tải cả hai từ thư mục gốc dự án:

```sh
python3 scripts/download_datasets.py all
```

Hoặc tải riêng bằng `pokec` / `livejournal`. Script giữ nguyên `.txt.gz`;
chương trình đọc trực tiếp, không cần giải nén hoặc chuyển sang `.graph`.
Script tải song song các phần, tiếp tục phần đã tải khi chạy lại, và kiểm tra
gzip trước khi đổi tên tệp tải xong; tệp `.part` chưa hoàn tất
không phải dữ liệu dùng để chạy. Tệp đã tồn tại sẽ được bỏ qua.
Pokec dùng **relationships**, không dùng tệp profiles.

SNAP dùng mỗi dòng `FromNodeId ToNodeId`, có thể có dòng chú thích bắt đầu bằng `#`.
Mỗi dòng là một cạnh có hướng; chương trình giữ ID gốc trong kết quả và gán nhãn
0 cho mọi đỉnh vì danh sách cạnh không có nhãn. Chỉ các đỉnh xuất hiện trong cạnh
được nạp; đỉnh cô lập phải dùng định dạng `.graph` nếu cần biểu diễn.

`queries/` có các mẫu nhãn 0: `path3.graph`, `cycle3.graph`, `cycle4.graph`,
`cycle6.graph`, `reciprocal.graph`.
Nếu không chỉ định `--query`, chương trình dùng đường đi `0 -> 1 -> 2`.

Các query của tám bộ dữ liệu cũ đã được xóa vì không dùng trong thực nghiệm.
Các mẫu trong `queries/` dùng chung cho cả Pokec và LiveJournal1, không phải
các bộ dữ liệu bổ sung.

## So sánh ba kích thước query

Giữ cùng dạng chu trình có hướng, nhãn 0 và yêu cầu các đỉnh phân biệt:

| Mức | Query | Đỉnh | Cạnh | Hình dạng |
|---|---|---:|---:|---|
| Nhỏ / baseline hiện tại | `cycle3.graph` | 3 | 3 | `0 → 1 → 2 → 0` |
| Vừa | `cycle4.graph` | 4 | 4 | `0 → 1 → 2 → 3 → 0` |
| Lớn trong bộ so sánh này | `cycle6.graph` | 6 | 6 | `0 → 1 → 2 → 3 → 4 → 5 → 0` |

Chạy tuần tự trên toàn Pokec, cùng profile RAM 8 GB / 4 lõi, chỉ lưu thống kê:

```sh
for size in 3 4 6; do
  python3 run.py --profile 8gb-4core \
    datasets/snap/soc-pokec-relationships.txt.gz \
    --query "datasets/queries/cycle${size}.graph" --all || break
done
```

Mỗi lần tạo CSV riêng trong `results/`, có đường dẫn query để phân biệt.
So sánh `Thời gian truy vấn`, `Tổng số ánh xạ`, `Số trạng thái DFS (states)` và
`RAM cao nhất`. Đây là ba mức kích thước tương đối, không phải phân loại độ khó
chung. Không sửa `cycle3.graph` để giữ baseline và quy trình validation cũ.

Cycle4/cycle6 có thể có rất nhiều ánh xạ và chạy lâu hơn nhiều; tiết kiệm RAM
không đảm bảo thời gian ngắn. Muốn thăm dò trước, thay `--all` bằng
`--time-limit 60` cho cả ba. Lần dừng vì hết thời gian chưa tìm hết; số ánh xạ
khi đó chỉ là phần đã tìm được và không dùng như tổng số kết quả đầy đủ.
Muốn báo cáo thời gian ổn định, chạy làm ấm và đo lặp từng query trong cùng
điều kiện. Các số validation cycle3 không xác nhận tính đúng của cycle4/cycle6
trên toàn Pokec.

Chạy bằng `python3 run.py FILE` tự tạo/tái sử dụng cache CSR `FILE.tcsr`.
Có thể chuyển đổi riêng bằng `python3 scripts/convert_graph.py FILE`. Cache lưu
cả ID gốc và các chỉ mục; `FILE.tcsr.source.json` dùng để kiểm tra độ mới của
cache so với tệp gốc. Hai bộ SNAP đã có cache được tạo và kiểm thử trong workspace.
Giữ cả dữ liệu gốc, cache `.tcsr` và metadata `.tcsr.source.json` để chạy nhanh
và kiểm tra khi nguồn thay đổi. Kết quả thực nghiệm mặc định là CSV thống kê
nhỏ trong `results/`, tách biệt với dữ liệu đầu vào.
