# TriFMatch

## Máy ít RAM: cách chạy ưu tiên

```sh
python3 run.py --profile low-memory DATA.txt.gz --query QUERY.graph --all
```

Profile này chạy **một worker**, dùng CSR mmap, không dựng incoming CSR, ngân sách
mảng ứng viên/filter 16 MiB, buffer 128 hàng và giới hạn cấp phát heap 512 MiB.
SNAP được chuyển đổi bằng SQLite trên đĩa, không giữ toàn bộ danh sách cạnh trong
RAM. `--heap-limit-mb` có thể điều chỉnh; giới hạn này không phải trần RSS vì các
trang file mmap vẫn có thể nằm trong RAM. Bộ chuyển đổi cần thêm dung lượng đĩa.
[Thiết kế và phép đo dưới ngân sách tài nguyên](docs/low_memory.md).
Các bảng benchmark phía dưới là phép đo trước đợt cải tiến low-memory; phép đo
mới có 1 triệu đỉnh, 12 triệu cạnh và tìm hết 90 triệu ánh xạ trên một CPU.

## Chạy soc-Pokec / soc-LiveJournal1

Yêu cầu: C++17, CMake, Python 3.8+ và thư viện phát triển zlib
(trên Ubuntu: `sudo apt install build-essential cmake python3 zlib1g-dev`).

Tải hai bộ mạng xã hội có hướng từ Stanford SNAP (hỗ trợ tải tiếp và tải song song):

```sh
python3 scripts/download_datasets.py all
```

Chỉ cần chỉ định tệp muốn chạy. `run.py` tự build và dùng cache CSR nhị phân trước khi chạy.
Mặc định chỉ lưu thống kê vào một file CSV nhỏ, không xuất danh sách ánh xạ:

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz
python3 run.py datasets/snap/soc-LiveJournal1.txt.gz
```

Mặc định, chương trình tìm mẫu có hướng **0 → 1 → 2**, nhãn 0 cho cả ba đỉnh.
Đây là mẫu truy vấn chung để bắt đầu so sánh hai bộ; ý nghĩa query vẫn có thể
thay đổi bằng cách đưa mẫu riêng, không cần sửa hoặc biên dịch lại mã nguồn:

```sh
python3 run.py datasets/snap/soc-LiveJournal1.txt.gz \
  --query datasets/queries/cycle3.graph \
  --output results/livejournal_cycle3.csv
```

Chương trình đọc `.tcsr`, SNAP `.txt` / `.txt.gz` hoặc định dạng `.graph` bên dưới.
SNAP không có nhãn đỉnh nên mọi đỉnh có nhãn 0; query dùng nhãn khác sẽ không khớp.
Cạnh `u v` giữ nguyên chiều **u → v**. ID thưa hoặc bắt đầu từ 1 được ánh xạ nội bộ;
kết quả luôn trả lại **ID gốc**. Dòng trống và chú thích `#` được bỏ qua.

## Nạp nhanh bằng CSR nhị phân

`run.py` tự chuyển đổi dữ liệu text/gzip **một lần** thành `<tệp gốc>.tcsr`.
Những lần chạy sau tái sử dụng cache; khi tệp gốc thay đổi kích thước hoặc thời gian
sửa, cache được tạo lại. Hai bộ SNAP trong workspace đã được chuyển đổi sẵn.

Có thể chuyển đổi thủ công hoặc chạy trực tiếp tệp nhị phân:

```sh
python3 scripts/convert_graph.py datasets/snap/soc-pokec-relationships.txt.gz
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz.tcsr \
  --query datasets/queries/cycle3.graph
```

Script hỗ trợ `--output PATH.tcsr` và `--force` để chủ động tạo lại cache.
`python3 run.py FILE --no-binary-cache` đọc trực tiếp text/gzip để đối chiếu.
CSR giữ nguyên chiều cạnh, nhãn và ID gốc; đồng thời lưu sẵn chỉ mục nhãn/cạnh,
tránh dựng lại chúng sau mỗi lần nạp. Có CRC32 để phát hiện tệp hỏng.
[Chi tiết định dạng](docs/binary_csr.md).

Đo trên máy hiện tại sau khi chuyển đổi (cache hệ điều hành đã ấm):

| Dữ liệu | Nạp `.txt.gz` | Nạp `.tcsr` | Tăng tốc bước nạp |
|---|---:|---:|---:|
| Pokec | 11,86 giây | 0,52 giây | 22,8× |
| LiveJournal1 | 23,75 giây | 1,12 giây | 21,2× |

Đây là thời gian **nạp**, chưa gồm tiền xử lý query, liệt kê và ghi JSON. Mỗi phép
đo đã đối chiếu 1.000 ánh xạ giữa text/CSR; các hàng kết quả giống nhau hoàn toàn.
[Chi tiết phép đo](results/csr-benchmark/1793453173587844042/summary.json).
Tốc độ nạp thực tế còn phụ thuộc ổ đĩa và cache hệ điều hành.

## Nén query bằng successor equivalency

`SUCCESSOR_EQUIVALENT_SET = 1` được bật mặc định trong `configuration/config.h`.
Bản có hướng kiểm tra **cả chiều đi và chiều đến** của các cạnh tới phần query
chưa khớp. Các nhánh tương đương dùng một đại diện hợp lệ; khi có kết quả, chương
trình sinh lại từng hoán vị thỏa các cạnh ở phần đã khớp, kể cả self-loop, và xuất
đủ từng ánh xạ. Cách này không cần giữ toàn bộ kết quả hay chỉ nhân số đếm.

`SUCCESSOR_EQUIVALENCE_MAX_GROUP_SIZE = 8` giới hạn kích thước mỗi nhóm nén,
không giới hạn số kết quả hay thời gian chạy. Query rời rạc/một đỉnh vẫn dùng
backtracking trực tiếp. Có thể bật/tắt khi chạy để so sánh:

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz \
  --query datasets/queries/cycle3.graph --successor-equivalence on
```

Thay `on` bằng `off` để đối chiếu. Khi bật `--output-mode matches`, JSON ghi trạng thái bật/tắt cùng các trường
`equivalence_groups`, `equivalence_pruned_prefixes`, `equivalence_expanded_matches`
trong summary. Với `cycle3` có hướng, các vai trò có hướng khác nhau nên có **0
nhóm tương đương**. Với query hình sao trong kiểm thử, số trạng thái giảm từ
**3.545 xuống 1.025**, vẫn xuất đủ 1.680 ánh xạ khác nhau.

Mức **149×** trong [bài báo TriFMatch](https://link.springer.com/article/10.1007/s10115-025-02608-x)
là mức tốt nhất của TriFMatch so với các phương pháp khác trong các thí nghiệm,
không phải hệ số tăng tốc cố định của riêng tùy chọn nén. Hiệu quả phụ thuộc query;
việc xuất từng ánh xạ vẫn phải ghi đủ các hàng JSON.

## Giảm RAM: ứng viên cục bộ trong DFS

Mặc định mới là `--candidate-mode lazy`: dùng trực tiếp CSR, tính ứng viên khi DFS
đến đỉnh cần khớp, giao tập nhỏ nhất trước và dừng ngay khi rỗng. Các tập có cùng
nhãn và cùng ràng buộc có hướng trên các đỉnh đã gán được tái sử dụng. Tập chỉ là
một lát CSR thì được tham chiếu trực tiếp, không sao chép. Kiểm tra đỉnh đã dùng
vẫn thực hiện riêng để giữ đúng mọi ánh xạ injective.

Chế độ này bỏ các bảng quan hệ/trie theo query và không giữ chỉ mục cặp nhãn/cạnh
trong RAM. Chỉ mục cạnh trong tệp nhị phân vẫn được đọc kiểm tra CRC theo khối.
Các cache `.tcsr` hiện có tiếp tục dùng được. Successor equivalency vẫn bật.

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz \
  --query datasets/queries/cycle3.graph
```

Đối chiếu bằng `--candidate-mode eager` để dùng đường xử lý TriFMatch cũ với bảng
quan hệ, trie và các bộ lọc tương ứng. Trong chế độ lazy, có thể so sánh thứ tự
giao bằng `--intersection-order size` (mặc định) và `--intersection-order query`.
Tính khả thi/tốc độ tùy query; lazy không sử dụng toàn bộ cơ chế cắt tỉa của eager.

Đo trên máy hiện tại với một worker, cùng CSR và query `cycle3`, mỗi lần xuất 1.000 ánh xạ:

| Dữ liệu | RAM đỉnh eager | RAM đỉnh lazy | Mức giảm |
|---|---:|---:|---:|
| Pokec | 2.256 MiB | 459 MiB | 4,91× |
| LiveJournal1 | 4.805 MiB | 1.007 MiB | 4,77× |

Đây là **RSS đỉnh của tiến trình**, không phải riêng dung lượng các tập ứng viên.
Mỗi lần đều nạp toàn bộ data graph; phép đo có giới hạn 1.000 kết quả để đối chiếu
RAM, không đại diện thời gian tìm hết. Mặc định thực tế vẫn không giới hạn thời
gian/số kết quả. Thứ tự DFS khác nhau có thể xuất những nhóm 1.000 kết quả đầu khác
nhau. Bộ kiểm thử nhỏ so sánh toàn bộ ánh xạ với eager và vét cạn; các cạnh của
kết quả trên dữ liệu thật được đối chiếu với tệp SNAP gốc.
[Chi tiết phép đo](results/lazy-benchmark/1793455804131054974/summary.json).
Mức giảm chủ yếu đến từ bỏ bảng quan hệ/trie và giữ ít chỉ mục; không quy toàn bộ
mức giảm này cho riêng thứ tự phép giao.

Ở chế độ `--output-mode matches`, JSON có `candidate_mode`, `intersection_order`, `edge_index_in_memory` và các số đo
RAM/cache trong summary. [Thiết kế, nguồn MESM/LIGHT và giới hạn áp dụng](docs/lazy_candidates.md).

## Song song theo root và cân bằng tải động

Lazy mode có **forward checking, failure cache, kiểm tra Hall và arc consistency**
tùy chọn. Có thể chọn scheduler `steal` dùng deque riêng từng worker, hoặc lưu các
mảng cạnh lớn bằng mmap của `.tcsr`. Mỗi tính năng có công tắc và thống kê riêng
để benchmark; mặc định giữ baseline cũ. Đây là các điều kiện cắt tỉa được triển
khai cho lazy, chưa phải toàn bộ FD/CD nguyên bản của TriFMatch.
[Thiết kế và cách chạy](docs/lazy_forward_check.md),
[báo cáo triển khai và kiểm chứng](docs/development_report.md).

Chế độ `lazy` mặc định dùng **một worker** để tiết kiệm tài nguyên. Chỉ dùng
`--threads auto` hoặc nhiều worker khi chủ động muốn tăng song song.
CSR được chia sẻ; từng worker có cache DFS và bộ
đệm riêng. Hàng đợi MPMC toàn cục cấp các nhóm root nhỏ. Khi gặp nhánh lớn, worker
tách phần chưa duyệt thành tác vụ con để worker khác nhận, kể cả khi chỉ có một
root hợp lệ.

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz \
  --query datasets/queries/cycle3.graph --threads 16
```

Các tùy chọn:

- `--threads N|auto`: số worker; dùng `1` để chạy đối chiếu tuần tự.
- `--split-threshold N`: tách khoảng ứng viên còn lớn, mặc định 256, tối thiểu 2.
- `--result-buffer-rows N`: số hàng trong bộ đệm riêng mỗi worker, mặc định 256.

Khi bật `--output-mode matches`, mỗi worker định dạng một lô JSON ngoài khóa, rồi khóa ngắn để ghi lô vào **cùng
một tệp kết quả**. Tệp vẫn được công bố khi đóng JSON xong, không cần merge nhiều
tệp lớn. Thứ tự các hàng có thể khác giữa các lần chạy. Khi chạy không giới hạn,
tập ánh xạ phải giống chạy một worker; với giới hạn hữu hạn, tập con đầu tiên có
thể khác. Mặc định số kết quả và thời gian vẫn không giới hạn.

`eager` vẫn chạy một luồng. RAM của cache/bộ đệm riêng tăng theo số worker; có thể
chọn `--threads 4` hoặc `8` để cân đối. Các trường `active_workers`, `tasks_split`,
`peak_queued_tasks`, `result_batches` trong JSON cho biết mức hoạt động thực tế.
[Thiết kế, cách dừng và kiểm thử](docs/parallel_dfs.md).

Đo thử `cycle3`, **2 triệu kết quả mỗi lần**, buffer 4096 hàng, cache hệ điều hành
ấm; thời gian dưới đây chỉ gồm liệt kê và ghi theo lô, chưa gồm nạp/chuẩn bị:

| Dữ liệu | 1 worker | 8 worker | 16 worker |
|---|---:|---:|---:|
| Pokec | 0,482 giây | 0,102 giây | 0,075 giây |
| LiveJournal1 | 0,442 giây | 0,078 giây | 0,062 giây |

Tất cả worker đều nhận việc trong các phép đo 8/16 luồng. Đây là thử nghiệm có giới
hạn, các worker có thể duyệt những vùng khác nhau, không phải cam kết tăng tốc cho
một lần chạy hết. Nạp CSR, chuẩn bị chỉ mục và tốc độ ổ đĩa vẫn ảnh hưởng tổng thời
gian. [Chi tiết phép đo](results/parallel-benchmark/1793460633719117122/summary.json).

## Tệp kết quả

Mặc định mỗi lần chạy chỉ tạo **một file CSV thống kê**, không ghi từng ánh xạ.
File có ba cột **Thông số – Giá trị – Đơn vị**, mỗi thông số một dòng,
thường dưới vài KB, nhỏ hơn 100 MB
kể cả khi có hàng chục triệu kết quả. Đổi từ JSON sang CSV đơn thuần không đủ
để giảm dung lượng; chế độ này bỏ toàn bộ danh sách `matches`.

Chạy Pokec đến hết và lưu thống kê:

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz \
  --query datasets/queries/cycle3.graph \
  --all --threads 4 --output results/pokec-summary.csv
```

CSV lưu đường dẫn data/query, số đỉnh/cạnh, chế độ ứng viên, số luồng, giới hạn,
trạng thái, đã tìm hết hay chưa, tổng số ánh xạ, thời gian nạp/chạy và RAM đỉnh.
Tên thông số và đơn vị hiển thị bằng tiếng Việt. Tổng số ánh xạ là số ánh xạ
injective, không phải số nhóm đỉnh duy nhất.
Chương trình vẫn tìm và đếm kết quả; chế độ này chỉ bỏ xuất các ánh xạ ra đĩa.

Mặc định không giới hạn số kết quả hay thời gian. `--all` yêu cầu tìm hết và báo
lỗi nếu dùng kèm giới hạn hữu hạn. Có thể bỏ `--all` và dùng `--num N` hoặc
`--time-limit S` để chạy thử; khi dừng do giới hạn, CSV ghi “Đã tìm hết” là `false`,
“Trạng thái” là `count_limit_reached` hoặc `time_limit_reached`, số đếm chỉ là phần đã tìm.
`--num MAX` và `--time-limit MAX` tắt giới hạn tương ứng; 0 là giới hạn 0.
Giới hạn thời gian áp dụng cho bước liệt kê, sau khi nạp và chuẩn bị graph.

Không chỉ định `--output` thì tên file tự sinh trong `results/` có đuôi `.csv`.
File đã tồn tại không bị ghi đè. Khi chạy, chương trình mở file `.csv.part`;
khi xong sẽ công bố thành `.csv`. Chọn tên khác để lưu lần chạy tiếp theo.
Tùy chọn `--output-mode summary` chỉ định tường minh chế độ CSV mặc định.
CSV ghi rõ chế độ chỉ thống kê, số ánh xạ ghi ra đĩa là 0 và phạm vi thời gian.
`query_seconds` gồm chuẩn bị query và liệt kê/đếm, không gồm nạp graph hay ghi
CSV cuối. `wall_seconds` mới gồm bước đóng/công bố file trong `finish()`,
không gồm cập nhật chính ô thời gian hoặc `fsync`; mốc trước finish được giữ riêng.
Không dùng số ánh xạ chia thời gian query để suy ra tốc độ ghi đĩa.

CSV còn có “Số trạng thái DFS (states)” và “Tỷ lệ states/matches”. Trong chế độ
lazy, states đếm số lần thử ứng viên ở tất cả các mức DFS, cộng trên mọi worker;
không đếm chi phí giao tập, chuẩn bị chỉ mục hoặc riêng số lần gọi DFS.
Tỷ lệ này không đủ để kết luận hiệu quả cắt tỉa; với 0 ánh xạ, CSV quy ước tỷ lệ 0.
Xem [kiểm chứng cycle3 độc lập](docs/cycle3_validation.md) để tái lập kiểm tra
SNAP/TCSR, so sánh 1/4 luồng và tập ánh xạ đầy đủ trên đồ thị con 100.000 đỉnh.

Nếu cần lưu từng ánh xạ, chủ động bật **`--output-mode matches`**:

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz \
  --query datasets/queries/cycle3.graph \
  --output-mode matches --all --threads 4 --output results/pokec-matches.json
```

Chế độ `matches` ghi chung tất cả worker vào một file JSON, gồm metadata,
`query_vertex_ids`, mảng `matches` và `summary`. Ví dụ `query_vertex_ids: [0,1,2]`
và hàng `[101,205,309]` nghĩa là `0 ↦ 101`, `1 ↦ 205`, `2 ↦ 309`.
Chế độ này có thể tạo file nhiều GB; giới hạn dưới 100 MB chỉ áp dụng cho CSV
thống kê, không áp dụng cho danh sách đầy đủ. Khi tìm hết, summary ghi
`status: "completed"`, `complete: true`. Các file `*-smoke.json` cũ chỉ là
những lần chạy thử có giới hạn, không phải kết quả đầy đủ.

Build và chạy trực tiếp nếu không cần wrapper:

```sh
cmake -S . -B build
cmake --build build -j 4
./build/src/main.o datasets/snap/soc-pokec-relationships.txt.gz
ctest --test-dir build --output-on-failure
```

Nguồn dữ liệu: [Pokec](https://snap.stanford.edu/data/soc-Pokec.html) và
[LiveJournal1](https://snap.stanford.edu/data/soc-LiveJournal1.html).
Chỉ giữ hai bộ dữ liệu thực nghiệm này cùng ba query mẫu dùng chung;
các query của tám bộ dữ liệu cũ đã được xóa. Xem `datasets/README.md`.

## Input
Both data and query graphs are **directed**, vertex-labeled graphs. Matching
preserves vertex labels and every query arc's direction. The CLI counts injective,
non-induced matches: distinct query vertices map to distinct data vertices; extra
data arcs are allowed.

The header is `t N M`, where M is the number of directed arcs. Vertex records are
`v VertexID LabelID Degree`, with IDs from 0 through N-1. The degree field is kept
for file compatibility; adjacency and degrees are computed from the arc records.
Each `e u v` means **u -> v only**. Add `e v u` explicitly to require both directions.
Duplicate arcs are collapsed. Self-loops are supported.

For example, this query requires 0 -> 1 and 1 -> 2:

```text
t 3 2
v 0 0 1
v 1 1 1
v 2 2 0
e 0 1
e 1 2
```

To represent undirected edges, generate inputs containing both directions for
every edge, and update M accordingly (for both data and query).

Internally, core/nucleus decomposition, planning, and neighbor-label filters use
the simple weak topology (incoming union outgoing, excluding self-loops).
Candidate relations enforce the required arc direction(s) before joins and trie
encoding. The undirected complete-containment substitution rule is disabled;
exclusion containment and failing-set pruning remain available. Disconnected and
single-vertex queries use direct backtracking because the nucleus planner requires
a connected topology with an edge; this fallback can be slower for large queries.

Compressed graph I/O stores directed CSR: the degree file contains outgoing
degrees and the adjacency file contains exactly M destinations. Old compressed
undirected files with 2*M entries must be converted again from text.

Run directed regression checks after building:

```sh
python3 tests/test_directed.py build/src/main.o
```

## Configuration
You can configure the enumeration process by adjusting the following macros in 'configuration/config.h'

| Macro | Description |
| :-----------------------------------------------: | :-------------: |
|SUCCESSOR_EQUIVALENT_SET| enable directed successor-equivalence compression (default 1)|
|SUCCESSOR_EQUIVALENCE_MAX_GROUP_SIZE| maximum vertices per compressed group (default 8)|
|FAILING_SET_PRUNING| enable the filtering technique FAILING SET PRUNING  |
|PROACTIVE_CANDIDATE_COMPUTING| enable the proactive candidate computing if disabled the whole algorithm is |
|CD_FILTERING | enable the containment-driven filtering |
|FD_FILTERING | enable the failure-driven filtering |
|PRINT_RESULT| print the results in details, the i-th element printed is the data vertex matching the i-th vertex of the order | 
|PRINT_MEM_INFO| print the peak memory |
|PRINT_LEAF_STATE | print the number of states being filtered |
