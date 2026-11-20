# TriFMatch

Tìm và đếm ánh xạ đồ thị con có hướng. Repo giữ mã chạy, hai đồ thị SNAP và
30 mẫu query: 10 mẫu cho mỗi cỡ 3, 4 và 6 đỉnh.

## Yêu cầu

Linux, C++17, CMake, Python 3.8+ và thư viện phát triển zlib.
Trên Ubuntu, nếu chưa có các công cụ này:

```sh
sudo apt install build-essential cmake python3 zlib1g-dev
```

## Chạy một mẫu đến khi tìm hết

Từ thư mục dự án, chạy tam giác 3 đỉnh trên Pokec:

```sh
python3 run.py \
  datasets/snap/soc-pokec-relationships.txt.gz.tcsr \
  --query datasets/queries/motifs/3/cycle.graph \
  --all --heap-limit-mb 0 \
  --graph-storage mmap --incoming-mode scan \
  --threads 1 \
  --forward-check on --containment-check on \
  --arc-check on --failure-cache 1024
```

`run.py` tự build trước khi chạy. `--all` không giới hạn thời gian hoặc số
ánh xạ. `--heap-limit-mb 0` không đặt thêm giới hạn heap của chương trình;
giới hạn kế thừa từ hệ điều hành vẫn có hiệu lực. Không cần chọn profile.

Đợi một mẫu hoàn tất, rồi đổi đường dẫn sau `--query` để chạy mẫu tiếp theo:

| Mẫu | Query |
|---|---|
| Tam giác | `datasets/queries/motifs/3/cycle.graph` |
| Sao 4 đỉnh | `datasets/queries/motifs/4/star_out.graph` |
| Hình vuông | `datasets/queries/motifs/4/cycle.graph` |
| Hình thoi | `datasets/queries/motifs/4/diamond.graph` |
| Lục giác | `datasets/queries/motifs/6/cycle.graph` |
| Cây phân nhánh | `datasets/queries/motifs/6/branched_tree.graph` |

[Xem hình và danh sách đủ 30 mẫu](datasets/queries/motifs/README.md).
Để dùng LiveJournal1, thay data bằng
`datasets/snap/soc-LiveJournal1.txt.gz.tcsr`.

## Kết quả

Chương trình chỉ tạo `results/` khi bạn chạy tìm kiếm và dùng đường dẫn output
mặc định. Mỗi lượt chạy có một CSV riêng; Terminal in đường dẫn khi kết thúc.
Có thể chọn tên bằng `--output PATH`. File có sẵn không bị ghi đè.

CSV gồm:

- Data/query, số đỉnh/cạnh, cấu hình và ngân sách bộ nhớ.
- Tổng số ánh xạ, trạng thái và `Đã tìm hết`.
- Thời gian nạp, truy vấn, liệt kê, tiền xử lý, lập thứ tự và tổng thời gian.
- RAM cao nhất, states, các phép giao và lượt tái sử dụng ứng viên.
- Prefix bị miền rỗng, failure cache, AC, containment và Hall loại.
- Giá trị miền bị AC/containment loại, số nhóm tương đương, số biến DFS và
  số ánh xạ sinh lại; cache CSR, batch và task đa luồng.

`completed` và `Đã tìm hết: true` xác nhận đã tìm hết.
`--num` hoặc `--time-limit`, nếu bạn chủ động đặt, có thể tạo kết quả một phần
với trạng thái tương ứng và `Đã tìm hết: false`.

Muốn xuất tất cả ánh xạ cụ thể, thêm `--output-mode matches` vào lệnh trên.
Chế độ này xuất JSON thay CSV, gồm `query_vertex_ids`, `matches` và `summary`.
Mỗi hàng trong `matches` theo thứ tự `query_vertex_ids`, dùng ID gốc của data.

`filter_pruned_prefixes` là tổng prefix bị các bộ lọc loại.
`forward_pruned_prefixes` là tên cũ của cùng tổng, không cộng thêm vào tổng.
Bộ đếm thô mô tả hoạt động, không tự chứng minh hệ số tăng tốc.
`wall_seconds` chốt sau khi ghi/đóng file tạm, chưa gồm cập nhật ô thời gian,
công bố file, fsync và hủy graph.

Khi bắt được lỗi cấp phát hoặc tràn bộ đếm `uint64_t`, tiến trình trả mã khác 0,
báo `out_of_memory` hoặc `count_overflow`. Chương trình cố ghi
`<output>.error.json` với `complete: false`, `status`, `message` và
`result_published`; không ghi đè báo cáo lỗi cũ. File kết quả chỉ được công bố
sau khi ghi hoàn tất. OOM killer/SIGKILL không thể được bắt để ghi báo cáo lỗi.

## Ý nghĩa phép tìm kiếm

- Bảo toàn nhãn đỉnh và chiều của mọi cạnh query.
- Đơn ánh: các đỉnh query khác nhau ánh xạ tới các đỉnh data khác nhau.
- Non-induced: cho phép data có thêm cạnh.
- Hỗ trợ self-loop và query rời rạc; chưa hỗ trợ nhãn cạnh.
- Đếm ánh xạ, không phải tập đỉnh duy nhất: các hoán vị hợp lệ do đối xứng
  được tính là những ánh xạ khác nhau.
- Mọi đỉnh SNAP có nhãn 0. Các mẫu đi kèm cũng dùng nhãn 0.

## Bộ nhớ và tùy chọn

Mặc định một worker, lazy candidates, workspace 32 MiB. Binary CSR được mmap;
incoming mặc định dùng scan, không dựng thêm incoming CSR. Workspace là ngân
sách bộ đệm, không phải giới hạn số kết quả: khi thiếu workspace, chương trình
duyệt và kiểm tra ứng viên trực tiếp.

`--csr-buffer-mb N` bật LRU cho các hàng outgoing CSR mmap; mặc định 0. Hàng
đang được tham chiếu được pin; khi không thể thu hồi, dùng mmap trực tiếp.
`--arc-max-depth N` giới hạn độ sâu chạy AC, mặc định 3. Khi hết budget bộ lọc,
DFS tiếp tục đầy đủ. `--successor-equivalence on|off` điều khiển nén tương đương;
lớp twin đầy đủ được gộp thành biến tập và chỉ sinh hoán vị khi có nghiệm.

Labels, offsets và một số metadata vẫn chiếm RAM theo O(V). Ngân sách workspace,
buffer CSR hoặc heap không phải trần RSS của các trang mmap.
Profile `low-memory` là tùy chọn riêng, có đặt giới hạn heap mặc định 512 MiB;
lệnh tìm hết phía trên không dùng profile đó.

Xem các tùy chọn còn lại sau khi build:

```sh
./build/src/main.o --help
```

## Tệp và công cụ được giữ

| Đường dẫn | Mục đích |
|---|---|
| `src/`, `graph/`, `configuration/`, `utility/` | Matcher, lưu trữ graph và thư viện phụ thuộc |
| `run.py` | Build và chạy một query |
| `scripts/convert_graph.py` | Chuẩn bị/tái sử dụng cache CSR và metadata nguồn |
| `scripts/convert_graph_disk.py` | Chuyển SNAP sang CSR bằng SQLite trên đĩa |
| `scripts/resource_profile.py` | Các profile tài nguyên tùy chọn của `run.py` |
| `scripts/download_datasets.py` | Tải lại dữ liệu khi cần |
| `scripts/generate_query_catalog.py` | Tái tạo bộ 30 query và hình minh họa |
| `datasets/` | Hai graph lớn, cache CSR và các query |
| `build/` | Binary và sản phẩm build, tự tạo lại được |

Chi tiết dữ liệu và cache: [datasets/README.md](datasets/README.md).
