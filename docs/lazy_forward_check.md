# Pruning và lưu trữ cho lazy DFS

Forward checking là bước đầu của pruning cho lazy mode. Bật bằng
`--forward-check on`; mặc định `off` để giữ baseline và tránh áp thêm chi phí
cho query dễ khớp. `eager` không nhận `--forward-check on`.

```sh
python3 run.py DATA.tcsr --query QUERY.graph --threads 4 --all \
  --forward-check on --output results/forward.csv
```

## Điều kiện cắt nhánh

Sau khi gán một đỉnh, kiểm tra các đỉnh chưa gán có ràng buộc cạnh với đỉnh đó.
Trong bài toán injective, kiểm tra thêm các đỉnh cùng nhãn vì tập đỉnh đã dùng
vừa thay đổi. Sau phép gán đầu tiên, kiểm tra tất cả đỉnh còn lại để phát hiện
cả những thành phần query chưa nối vào prefix.

Mỗi kiểm tra tạo tập ứng viên theo **phần prefix thực sự đã gán**: giao tập nhãn,
CSR đi ra/đi vào theo chiều cạnh, rồi tìm ít nhất một ứng viên thỏa bậc,
self-loop và chưa được sử dụng. Nếu không tồn tại ứng viên thì prefix không thể
mở rộng thành ánh xạ đầy đủ và được loại. Nếu có ứng viên, đây chỉ là điều kiện
cần; các đỉnh chưa gán vẫn có thể xung đột với nhau ở bước sau.

Trong API homomorphism, không áp dụng loại đỉnh đã dùng hoặc điều kiện bậc của
injective. Cơ chế giữ nguyên hỗ trợ cạnh có hướng, query rời rạc, successor
equivalence, task donation, giới hạn số kết quả và thời gian của lazy DFS.

## Cache và bộ nhớ

Mỗi worker có một `LazyCandidates` riêng cho lookahead, bên cạnh provider đang
phục vụ DFS. Nhờ đó, phép tính cho các đỉnh tương lai không ghi đè các view/buffer
DFS còn sống. Các binding chưa gán không được đọc và không tham gia cache key.
Cache key gồm nhãn, ID đỉnh data đã gán và chiều cạnh bắt buộc.

Chỉ cache **tập ứng viên cấu trúc**. Điều kiện đỉnh đã dùng được kiểm tra lại mỗi
lần; không cache kết luận thất bại phụ thuộc used set. Mỗi depth chỉ giữ kết quả
cache hiện tại, không tích lũy lịch sử mọi partial mapping. Provider bổ sung có
thể tăng RAM và số phép giao; cần benchmark trước khi chọn bật cho một workload.

## Số đo

JSON có `forward_check_enabled` và các trường summary:

| Trường | Ý nghĩa |
|---|---|
| `forward_checks` | Số đỉnh tương lai đã kiểm tra |
| `forward_pruned_prefixes` | Số prefix bị loại vì một đỉnh không còn ứng viên |
| `forward_candidate_visits` | Số ứng viên đã xét để tìm support |
| `forward_intersections` | Số phép giao thực hiện riêng cho lookahead |
| `forward_cache_hits` | Số lần dùng lại tập ứng viên lookahead |

Các counter tổng `candidate_intersections`, `candidate_computations`,
`candidate_cache_hits` và `peak_candidate_buffer_bytes` bao gồm cả DFS và
lookahead. `states` chỉ đếm các lần thử ứng viên trong DFS, không bao gồm
`forward_candidate_visits`. Giảm states không bảo đảm giảm thời gian.

CSV thống kê bổ sung các số đo tương ứng, thời gian liệt kê, số phép giao tổng,
cache hit và dung lượng bộ đệm ứng viên. Cache hit của eager bằng 0 vì chưa có
instrumentation tương đương; không diễn giải thành eager không tái sử dụng.

## Benchmark ablation

Build trước, rồi chạy trực tiếp binary để không tính chi phí build/chuyển đổi:

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j 4
python3 scripts/benchmark_lazy.py DATA.tcsr --query QUERY.graph \
  --threads 1 4 --repeat 3 --include-eager --output results/ablation.json
```

Script luân phiên thứ tự chạy, xuất các lần đo thô và median thời gian, states,
phép giao, cache, RAM đỉnh. Eager là baseline tuần tự tùy chọn. Speedup đối chiếu
lazy bật/tắt trên cùng số luồng và chỉ được tính cho những lần chạy đầy đủ,
không đặt giới hạn. Chạy thử có thể thêm `--num N` hoặc `--time-limit S`; report
sẽ không suy ra speedup đầy đủ từ những lần này. Script không tự build, tải dữ
liệu hoặc chuyển đổi CSR; cần cung cấp file đã chuẩn bị.

Script kiểm tra số đếm giữa các lần hoàn tất, không so sánh toàn bộ ánh xạ trên
graph lớn. Kiểm thử regression mới so sánh tập ánh xạ với vét cạn trên graph nhỏ,
bao gồm 1/4 worker, bật/tắt equivalence, cả hai thứ tự giao, cạnh hai chiều,
self-loop, nhãn, query rời rạc, giới hạn và API homomorphism.

Ca tổng hợp trong regression có hai nhánh cùng xuất phát từ một root, trong đó
vai trò ở nhánh thứ hai yêu cầu self-loop mà data không có. Baseline thử 441
trạng thái; lookahead loại ngay ở root và thử 1 trạng thái. Đây là ca chứng minh
pruning, không phải kết quả benchmark trên Pokec/LiveJournal.

## Failure cache theo domain

`--failure-cache N` cho phép lưu tối đa N chứng cứ domain rỗng mỗi worker; 0 tắt
cache. Cache key gồm đỉnh query đích, các binding kề đã gán, và tập ID đã dùng có
cùng nhãn với đỉnh đích. Nhờ đó, thay đổi used set liên quan không thể dùng nhầm
chứng cứ thất bại cũ. Các binding không ảnh hưởng domain không nằm trong key.
Chỉ lưu thất bại được chứng minh sau khi duyệt hết domain; không lưu timeout,
domain bị ngắt vì ngân sách, hoặc việc không tìm thấy kết quả do canonicalization.
Cache dùng các slot cố định theo ngân sách byte; va chạm thay mục cũ và luôn
so sánh đầy đủ key. N là số mục tối đa; số slot thực tế còn phụ thuộc ngân sách.

## Hall checking và arc consistency

`--hall-check on` dựng domain của các đỉnh chưa gán rồi tìm matching hai phía.
Nếu không thể chọn một đỉnh data khác nhau cho mỗi vai trò query thì prefix
không thể có ánh xạ injective. Kiểm tra này mạnh hơn kiểm tra từng domain không
rỗng, và được bỏ qua trong API homomorphism.

`--arc-check on` loại ứng viên không có hỗ trợ trong domain của vai trò kề chưa
gán. Mỗi hỗ trợ phải thỏa cả cạnh đi và cạnh đến bắt buộc, và khác đỉnh khi yêu
cầu injective. Lặp đến điểm cố định, domain rỗng hoặc hết ngân sách. Nếu bật cả
hai, Hall chạy sau arc consistency. Những domain rút gọn chỉ phục vụ chứng minh
thất bại trong lần kiểm tra, không ghi đè các view DFS đang sống.

`--filter-budget N` (mặc định 8192) giới hạn tổng số ứng viên domain đã xét,
cặp hỗ trợ và cạnh matching đã thử trong một lần kiểm tra mạnh. Hết ngân sách
thì cho DFS tiếp tục; không cắt bỏ nhánh vì giới hạn này. Ngân sách không bao
gồm chi phí tính giao tập trong `LazyCandidates::prepare`, không phải deadline
hay giới hạn tổng RAM. Với query lớn, dung lượng vector giữ lại qua các lần gọi
có thể vượt số giá trị domain của riêng một lần kiểm tra.

Failure cache, Hall hoặc arc có thể bật độc lập với `--forward-check`: chúng sẽ
khởi tạo provider kiểm tra tương ứng. Các counter `forward_*` lúc này đo chung
giai đoạn lookahead; các counter `failure_cache_*`, `hall_*`, `arc_*` cho biết
đóng góp từng cơ chế. High-water domain/cache cộng các high-water của worker,
không phải kích thước đồng thời của toàn tiến trình.

## Scheduler

`--scheduler shared` giữ hàng đợi MPMC cũ. `--scheduler steal` dùng deque riêng:
worker lấy tác vụ mới nhất của mình, hoặc lấy tác vụ cũ nhất của worker khác
khi cạn việc. Các deque hiện được bảo vệ bởi mutex chung; đây không phải
deque lock-free. Cả hai chế độ đều giới hạn tổng tác vụ đang chờ, chia root động,
donate khoảng ứng viên rời nhau và giữ nguyên điều kiện kết thúc toàn cục.
`stolen_tasks` đếm tác vụ lấy từ deque worker khác. `queue_wait_ns` là tổng thời
gian các lời gọi lấy việc, gồm chờ khóa/chờ tác vụ; không đồng nghĩa CPU idle.

## Mmap CSR

`--graph-storage auto` mặc định tự mmap CSR nhị phân trong lazy mode.
`--graph-storage mmap` ánh xạ read-only các mảng cạnh đi ra và topology yếu của
file `.tcsr`, dùng lại trực tiếp các lát CSR trong DFS. Wrapper `run.py` tự chuẩn
bị `.tcsr` như trước. Binary chạy trực tiếp phải nhận file CSR nhị phân hợp lệ.
Không áp dụng mmap cho eager. Không sửa, cắt ngắn hoặc thay nội dung file CSR
trong khi matcher đang dùng file đó.

CRC và endpoint vẫn được kiểm tra bằng đọc tuần tự theo khối trước khi tìm kiếm.
Offset, nhãn, ID gốc, reverse label index và trạng thái worker vẫn ở RAM. Mặc định `--incoming-mode scan` không dựng incoming CSR; `--incoming-mode memory`
cho phép dựng chỉ mục này trong RAM để đối chiếu. Vì vậy mmap giảm
nhu cầu cấp phát các mảng cạnh lớn nhưng không bảo đảm RSS hay thời gian tốt hơn,
và chưa phải bộ máy hoàn toàn ngoài RAM. Định dạng hiện tại vẫn giới hạn số cạnh
và kích thước topology theo offset uint32, mỗi giá trị phải nhỏ hơn 2^32-1.

## Chạy kết hợp và benchmark

```sh
python3 run.py DATA.tcsr --query QUERY.graph --all --threads 4 \
  --forward-check on --failure-cache 4096 --hall-check on --arc-check on \
  --filter-budget 8192 --scheduler steal --graph-storage mmap \
  --output results/combined.csv

python3 scripts/benchmark_lazy.py DATA.tcsr --query QUERY.graph \
  --threads 1 4 --repeat 3 --variants baseline forward failure hall arc all \
  --schedulers shared steal --graph-storages memory mmap \
  --output results/ablation-full.json

python3 scripts/benchmark_suite.py --output-dir results/new-suite --repeat 3
```

Các variant `failure`, `hall`, `arc` gồm forward checking và cơ chế tương ứng;
`all` bật cả bốn. Benchmark so với baseline cùng số luồng, scheduler và cách lưu
graph. Bộ suite sinh data/query nhỏ có seed cố định, tự chuyển CSR và lưu 5 ca:
cycle, sao, clique, xung đột Hall và thiếu hỗ trợ cạnh.

## Giới hạn nghiên cứu

Các cơ chế trên là pruning cho lazy được triển khai và kiểm chứng riêng, không
đồng nhất với toàn bộ thuật toán FD/CD của TriFMatch hoặc các bài FiPE/MAVIS.
Chưa có backjumping theo failing set trong lazy, suy diễn containment giữa các
trạng thái lịch sử, hybrid DFS/BFS hoặc tối ưu NUMA theo socket. Kết quả trên
graph nhỏ không thay thế benchmark hiệu năng trên dữ liệu SNAP lớn.

Cấu hình cho máy yếu, ngân sách mảng và fallback scan: [low_memory.md](low_memory.md).
