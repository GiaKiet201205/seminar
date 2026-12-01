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
  --forward-check on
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

## Đếm nhanh sao khi chỉ cần CSV

Lazy mode tự nhận diện sao phù hợp khi tìm hết ở chế độ summary. Chạy riêng
`star_in` 4 đỉnh, không giới hạn thời gian/số ánh xạ:

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz.tcsr \
  --query datasets/queries/motifs/4/star_in.graph \
  --all --heap-limit-mb 0 --star-count auto
```

Đổi query thành `datasets/queries/motifs/4/star_mixed.graph` để đếm sao hỗn hợp.
Không cần bật/tắt successor equivalence hoặc các bộ lọc để sử dụng nhánh này.
Terminal và CSV ghi `star_formula` khi áp dụng; `--star-count off` buộc dùng
DFS để đối chiếu. Tùy chọn mặc định là `auto`, nên lệnh cũ cũng được hưởng
nhánh đếm nhanh sau khi build lại.

Đây là số ánh xạ injective, non-induced chính xác, không phải số tập đỉnh.
Với cùng nhãn lá và đã loại chính tâm khỏi miền, gọi `a` là bậc vào, `b` là
bậc ra và `r` là số hàng xóm hai chiều của tâm:

- Sao vào ba lá cộng `a(a-1)(a-2)`.
- Sao một lá vào, hai lá ra cộng `(a-r)b(b-1) + r(b-1)(b-2)` khi đủ ứng viên.
  Phần thứ hai loại trường hợp lá vào bị chọn lại làm lá ra.

Code cũng xử lý sao một chiều nhiều lá, sao hai chiều và các sao hỗn hợp có
nhiều nhất một lá ở ít nhất một nhóm hướng (vào hoặc ra), kể cả khi có lá
hai chiều. Tất cả lá phải cùng nhãn; nhãn tâm có thể khác. Query có self-loop,
nhãn lá khác nhau hoặc cấu trúc ngoài phạm vi tự chuyển sang DFS.

Công thức chỉ dùng cho count-only injective không giới hạn. Xuất JSON ánh xạ,
homomorphism, `--num`/`--time-limit` hữu hạn hoặc eager mode vẫn dùng đường
liệt kê. Khi dùng công thức, không chạy DFS/AC/Hall/containment/failure cache
hay sinh lại hoán vị; các bộ đếm đó bằng 0. Việc đếm thực hiện bằng một luồng,
kể cả khi cấu hình nhiều worker. CSV/JSON bổ sung phương pháp đếm, số tâm,
số cạnh quét, số kiểm tra cạnh đối ứng và peak bộ đệm đếm sao.

Không dựng incoming CSR. Sao vào dùng một mảng bậc vào `uint32_t` O(V), khoảng
6,23 MiB với Pokec; sao ra đồng nhãn không cần mảng này. Sao hỗn hợp kiểm tra
cạnh đối ứng khi quét hàng outgoing. Tất cả tích/tổng đều kiểm tra tràn
`uint64_t` và báo `count_overflow` thay vì công bố số đếm bị cuộn.

## Đếm nhanh mẫu 4 đỉnh

Với summary injective không giới hạn, mẫu 4 đỉnh không còn chạy qua task queue
đa luồng. Thư viện sử dụng đường đếm 4 tầng duy nhất bằng giao CSR theo từng
ứng viên, và một nhánh chuyên biệt cho đường/cycle/diamond/tailed triangle/clique
đơn hướng. Các nhánh này vẫn chỉ kích hoạt khi không xuất ánh xạ, không dùng
homomorphism và không đặt giới hạn; `--star-count`/`--clique-count` tiếp tục giữ
ưu tiên công thức tương ứng.

Hai chu trình cũng có nhánh chuyên biệt: `4/cycle_mutual` chỉ duyệt hai hướng
một lần từ đỉnh nhỏ nhất, còn `6/cycle` ghép đường đi hai cạnh từ gốc với đường
đi ba cạnh quay về gốc bằng giao CSR, tránh DFS toàn bộ đường đi năm cạnh. Cả
hai chỉ kích hoạt cho summary injective không giới hạn và đồng nhãn; cấu hình
khác vẫn dùng đường đếm tổng quát.

## Đếm nhanh clique_mutual 3 đỉnh

Summary không giới hạn tự dùng `reciprocal_triangle` cho query ba đỉnh cùng
nhãn, đủ sáu cạnh có hướng và không có self-loop. Ví dụ trên LiveJournal1:

```sh
python3 run.py datasets/snap/soc-LiveJournal1.txt.gz.tcsr \
  --query datasets/queries/motifs/3/clique_mutual.graph \
  --all --heap-limit-mb 0 --clique-count auto
```

Thuật toán định hướng theo `(bậc weak, ID)` để mỗi tam giác chỉ có một gốc.
Chỉ xét hàng xóm hai chiều đứng sau gốc, giao các hàng outgoing để tìm cạnh
còn lại, kiểm tra hướng đối ứng và cộng 6 cho mỗi bộ ba không thứ tự. Không
thử tổ hợp ba đỉnh từ miền toàn graph, không dựng incoming CSR hoặc chỉ mục
mutual-edge cho toàn graph. Bộ đệm hàng xóm dùng quota `--workspace-mb`; khi
quota bằng 0 hoặc hàng vượt quota, dùng giao streaming không bộ đệm thay vì
quay về thử tổ hợp toàn miền.

CSV ghi `Phương pháp đếm = reciprocal_triangle`, số bộ ba không thứ tự,
số phép giao, probe đối ứng, fallback và peak bộ đệm. DFS/SE/bộ lọc không chạy
trong nhánh này. Đếm dùng một luồng và kiểm tra tràn `uint64_t`.
`--clique-count off` buộc trở về DFS để đối chiếu. JSON từng ánh xạ,
homomorphism, giới hạn hữu hạn, query có nhãn khác nhau hoặc self-loop vẫn
đi theo DFS. Nhánh này chưa mở rộng cho clique nhiều hơn ba đỉnh.

Nếu có lượt chạy cũ, nó không tự nhận code mới; cần dừng lượt đó và chạy lại.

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

Từ `pruning_metrics_version = 2`, các nguyên nhân loại prefix tách biệt:

```text
filter_pruned_prefixes = forward_pruned_prefixes + failure_cache_hits
                      + arc_pruned_prefixes + containment_pruned_prefixes
                      + hall_pruned_prefixes
```

`forward_pruned_prefixes` chỉ đếm miền ứng viên rỗng, bằng
`empty_domain_pruned_prefixes`. Ở bản metric 1, trường forward là alias của
**tổng đã gồm AC**; không được cộng AC thêm lần nữa vào báo cáo cũ.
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

Mặc định một worker, lazy candidates, workspace 32 MiB. Failure cache và các
bộ lọc mạnh mặc định tắt. Với cycle3, nên bắt đầu từ lệnh trên (forward checking)
rồi đối chiếu từng tùy chọn; không mặc định bật mọi bộ lọc cho mọi query. Binary CSR được mmap;
incoming mặc định dùng scan, không dựng thêm incoming CSR. Workspace là ngân
sách bộ đệm, không phải giới hạn số kết quả: khi thiếu workspace, chương trình
duyệt và kiểm tra ứng viên trực tiếp.

`--csr-buffer-mb N` bật LRU cho các hàng outgoing CSR mmap; mặc định 0. Hàng
đang được tham chiếu được pin; khi không thể thu hồi, dùng mmap trực tiếp.
`--arc-max-depth N` giới hạn độ sâu chạy AC, mặc định 3. AC được bỏ qua khi
suffix không còn cạnh giữa các vai trò chưa gán. Containment chỉ xét vai trò
có ít nhất hai hàng xóm chưa gán cùng nhãn, nơi điều kiện distinct-value có
thể bổ sung cho support từng cạnh. Cycle3 không có suffix như vậy sau gán
đỉnh đầu: bật containment vẫn ghi cấu hình `on`, nhưng số kiểm tra thực tế
bằng 0 và số prefix bỏ qua được ghi riêng. Khi hết budget bộ lọc,
DFS tiếp tục đầy đủ. `--successor-equivalence on|off` điều khiển nén tương đương;
lớp twin đầy đủ được gộp thành biến tập và chỉ sinh hoán vị khi có nghiệm.

`--failure-cache N` đặt số slot tối đa mỗi worker trong quota byte của filter.
Số slot thực cấp phát, occupancy, lookup, miss, hit, thay thế và số worker tự
ngừng cache được xuất riêng. Chính sách mặc định `--failure-policy adaptive`
quan sát ít nhất `max(8192, 2 * số slot thực)` lookup; nếu chưa có hit và đã
lưu ít nhất `min(64, số slot)` failure, worker ngừng cache và giải phóng mảng
cache. Điều này chỉ bỏ một tối ưu hóa, DFS vẫn tìm đầy đủ. Dùng
`--failure-policy fixed` để giữ cache suốt lượt chạy khi cần đối chiếu.
Tăng dung lượng không bảo đảm tăng hit nếu các khóa prefix không lặp lại.

Forward existence dừng khi tìm thấy support đầu tiên, trừ khi chỉ còn một
biến và miền vừa quota bộ nhớ/budget: khi đó lọc đầy đủ một lần, không chạy
AC/containment vô ích, và tái dùng bộ đệm qua các prefix. Trong đường một
luồng, DFS nhận trực tiếp miền đã lọc từ forward/AC, tránh tính lại phép giao.
Đa luồng vẫn dùng membership trên view gốc để giữ nguyên chỉ số task donate.
Không đủ quota thì fallback đầy đủ, không bỏ ứng viên chưa xét.

`forward_to_dfs_handoffs` đếm lần chuyển miền; `forward_domain_values_reused`
đếm giá trị chuyển giao (không bảo đảm tất cả được duyệt nếu có giới hạn).
`candidate_domain_reuse_rate` tính `(cache hits + handoffs) / (cache lookups +
handoffs)`, tách biệt tỷ lệ hit cache theo thời gian. Bộ đệm tái dùng biến cuối
có quota và có số đo peak riêng; không phải global LRU mới.

Cache ứng viên giữ **một kết quả gần nhất mỗi depth, mỗi provider DFS/forward**,
không phải global LRU. Khóa phụ thuộc nhãn và các đỉnh đã gán có ràng buộc cạnh.
Với cycle3, khóa sâu thay đổi theo từng cặp đỉnh data; tỷ lệ hit thấp có thể là
đặc tính workload. CSV có hit/miss theo depth và tách DFS khỏi forward; JSON
có `candidate_cache_by_depth`, gồm cả frame, states và binding hợp lệ theo
depth. `states` đếm ứng viên sau membership miền đã lọc, trước các kiểm tra
ràng buộc/canonical còn lại; nó không phải số prefix hợp lệ. Đổi vị trí lọc
có thể đổi states mà không tăng số frame thực sự mở rộng. `forward_candidate_visits`
đếm lượt quét lookahead, không đếm số giá trị phân biệt và không đổi định
nghĩa giữa đường existence và materialize. Các miền không bị prefix mới ảnh
hưởng được bỏ qua theo cùng quy tắc forward cũ và có counter riêng. Tỷ lệ hit được tính trên `hit + miss`, không
phải số states. Chia sẻ view ancestor vẫn tắt với workspace hữu hạn để giữ
thứ tự candidate nhất quán khi chia task.

`RAM cao nhất` / `peak_rss_bytes` là high-water RSS **toàn tiến trình, gồm
các trang mmap resident**. `Ước lượng mảng graph cấp phát (không gồm mmap)`
chỉ ước lượng payload mảng, không phải tổng RAM hay một thành phần có thể
cộng thẳng với các peak khác. Snapshot sau khi worker kết thúc tách RSS hiện
tại thành anonymous, file-backed và shared-memory (`/proc/self/status`),
và đo RSS/PSS riêng của VMA graph mmap (`/proc/self/smaps`). PSS phân bổ theo
mức chia sẻ; không cộng PSS thêm vào RSS. Nếu không đọc được `/proc`, chỉ số
snapshot ghi `unavailable` / JSON `null`.

Snapshot cuối không phải phân rã của peak RSS trước đó; bộ nhớ worker có thể
đã được giải phóng. Bộ đệm ứng viên cao nhất và peak failure cache cộng các
peak riêng từng worker, không bảo đảm xảy ra đồng thời. Ngân sách workspace
là hạn mức, không phải số byte đã cấp phát. File mmap bao gồm outgoing CSR,
weak topology và các vùng chỉ mục khác; kích thước toàn file không phải RSS.
Page cache hệ thống cũng không đồng nghĩa RSS của mapping trong tiến trình.

Labels, offsets và một số metadata vẫn chiếm RAM theo O(V). Ngân sách workspace,
buffer CSR hoặc heap không phải trần RSS của các trang mmap. Bật buffer LRU
có thể tăng RAM do giữ thêm bản sao trong heap; nó không tự giảm hoặc đặt trần
RSS graph mmap. Muốn trần vùng làm việc file-backed cần cơ chế windowed I/O/
`pread` và quản lý page residency riêng, chưa có trong đường mmap hiện tại.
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
