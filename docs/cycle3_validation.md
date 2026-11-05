# Kiểm chứng cycle3 có hướng trên soc-Pokec

Truy vấn là `0 → 1 → 2 → 0`, nhãn 0. Một kết quả là bộ ba **có thứ tự**
`(a,b,c)` với ba ID phân biệt và ba cạnh đúng chiều; các cạnh dư được phép tồn tại.

## Bộ đếm độc lập

`scripts/audit_cycle3.cpp` chỉ dùng thư viện chuẩn C++ và zlib, không include hay
liên kết Graph, CSR loader, planner hoặc matcher của TriFMatch. Nó:

1. Đọc gzip SNAP trực tiếp, đếm dòng cạnh, self-loop và cạnh trùng, tự sort/unique.
2. Giải mã riêng các ID và outgoing CSR của TCSR, đối chiếu **từng cạnh** sau khi
   đổi lại ID gốc, không dựa vào hash hay chỉ so sánh tổng số cạnh.
3. Tự xây danh sách cạnh đến/đi từ SNAP. Với mỗi cạnh `a → b`, `a < b`, giao
   `out[b]` với `in[a]`, chỉ lấy `c > a`. Vì đã bỏ self-loop khỏi phép đếm,
   ba ID phân biệt. Mỗi chu trình có hướng được đếm một lần tại đỉnh nhỏ nhất;
   nhân 3 để phục hồi ba phép quay tương ứng ba ánh xạ. Hai hướng trên cùng bộ
   ba được tính riêng nếu các cạnh cho phép.
4. Thực hiện phép đếm đó trên toàn graph và đồ thị con cảm sinh từ **100.000 ID
   gốc nhỏ nhất xuất hiện trong SNAP**, giữ cả chiều cạnh. SNAP không biểu diễn
   đỉnh cô lập; bỏ các đỉnh cô lập của đồ thị con không thay đổi số cycle3.

`tests/test_cycle3_audit.py` kiểm tra bộ đếm này bằng vét cạn các bộ ba có thứ tự
trên đồ thị nhỏ, gồm hai hướng chu trình, self-loop, cạnh trùng và cache sai nguồn.
Self-loop được giữ trong TCSR vì có query cần khớp self-loop; với cycle3 injective,
self-loop không được phép tạo kết quả giả. Cạnh trùng phải được khử khi nạp text.

## Kết quả đã đo

Báo cáo gộp: `results/validation-cycle3/pokec-validation.csv`. Mỗi cấu hình chạy
là một cột, mỗi thông số là một dòng, kèm đơn vị. Nhóm “Kiểm chứng độc lập”
lưu số đếm oracle và các kết luận đối chiếu; nhóm “SHA-256” giữ hash nguồn.
Các CSV/JSON validation lẻ đã được gộp vào file này. File kết quả cục bộ bị loại
khỏi Git bởi `.gitignore`.

Máy thử nghiệm dùng **Intel Core i5-12500H (4 P-core + 8 E-core, 16 luồng logic)**,
RAM hệ thống khoảng **23,2 GiB**. Báo cáo mô tả cấu hình cụ thể, không xếp loại
“máy cùi” hoặc suy luận nút thắt từ tên CPU.

Phép đo mới đặt CPU affinity kế thừa là **`0,2,4,6`**, tương ứng bốn lõi vật lý
P-core khác nhau theo `lscpu -e=CPU,CORE,SOCKET,MAXMHZ`, không lấy hai luồng SMT
cùng lõi. Cả cấu hình 1 và 4 worker dùng cùng mask này. Đây là giới hạn tập CPU
cho tiến trình và các thread kế thừa, **không ghim riêng từng worker vào một lõi**;
worker vẫn có thể di chuyển trong bốn CPU được phép. Tải nền/xung nhịp/nhiệt độ
chưa được cô lập. Các số đo cũ không ghim CPU được giữ trong bảng lịch sử của
tài liệu này; CSV gộp hiện chứa lần kiểm chứng mới với affinity cố định.

| Phép kiểm tra | Toàn bộ Pokec | Đồ thị con 100.000 đỉnh |
|---|---:|---:|
| Cạnh có hướng duy nhất | 30.622.564 | 1.768.515 |
| Ánh xạ theo bộ đếm độc lập | 79.611.987 | 4.678.470 |
| TriFMatch, SNAP, 1 luồng | 79.611.987 | 4.678.470 |
| TriFMatch, TCSR, 1 luồng | 79.611.987 | 4.678.470 |
| TriFMatch, TCSR, 4 luồng | 79.611.987 | 4.678.470 |
| TriFMatch, SNAP, 4 luồng | — | 4.678.470 |
| States, lazy, 1 và 4 luồng | 111.792.693 | 6.545.236 |

SNAP Pokec có **0 self-loop và 0 cạnh trùng**. TCSR cũng có 0 self-loop,
0 cạnh trùng và tập cạnh/ID gốc khớp chính xác với SNAP.

Trên đồ thị con, kiểm tra **từng ánh xạ** ở cả 1 và 4 luồng: ba ID phân biệt,
ba cạnh có thật trong SNAP, không trùng. Mã hóa bộ ba thành số nguyên theo cơ số
`max_original_id + 1` là đơn ánh, không phải fingerprint có xác suất va chạm.
Các tập ánh xạ từ SNAP/TCSR ở cả 1 và 4 luồng khớp hoàn toàn. Mỗi tập hợp lệ,
không trùng và có số phần tử bằng bộ đếm độc lập nên không thiếu ánh xạ trên
đồ thị con.

**Đã bổ sung so sánh chính xác toàn bộ tập ánh xạ trên toàn Pokec**, không chỉ
tổng số. Bộ đếm độc lập sinh toàn bộ bộ ba có thứ tự từ SNAP và các phép quay,
sort theo `(a,b,c)` và xác nhận oracle không có phần tử trùng. TriFMatch xuất
JSON đầy đủ từ TCSR với 1 luồng và 4 luồng, mỗi file có **79.611.987 hàng ánh xạ**.
Bộ audit C++ đọc từng hàng, sort và so sánh **multiset bằng từng phần tử** với
oracle cho cả hai file. Cả hai khớp chính xác: không có ánh xạ sai, trùng hoặc
thiếu. Đây không phải đối chiếu hash/fingerprint. Hai JSON lớn đã được xóa sau
khi kiểm tra; chỉ giữ kết luận và thống kê trong CSV gộp. Số đo lịch sử trước
bổ sung này chỉ đối chiếu tổng số trên toàn graph.

## Cơ chế xuất kết quả và phạm vi thời gian

Các cột thống kê toàn bộ và đồ thị con trong CSV được chạy ở chế độ **summary**:
chương trình vẫn liệt kê và đếm từng ánh xạ, nhưng **không ghi từng ánh xạ ra đĩa**.
Với toàn Pokec: tìm được 79.611.987 ánh xạ, số ánh xạ ghi ra đĩa là **0**.
CSV chỉ chứa thông số tổng hợp, không có 79.611.987 dòng kết quả.

`query_seconds = 5,28173849` của lần TCSR 4 luồng ban đầu gồm lập thứ tự query,
chuẩn bị worker/incoming CSR, DFS, đồng bộ và đếm. Nó **không bao gồm nạp graph**
hay ghi/đóng/công bố CSV thống kê cuối cùng; `ResultFile::finish` được gọi sau khi
`match` đã kết thúc. Vì không ghi ánh xạ ở chế độ này, không thể dùng số đo đó
để suy ra tốc độ ghi SSD hoặc số dòng output mỗi giây.

**Các số đo cũ** có `wall_seconds` chốt trước `finish`, không bao gồm hoàn tất
file. **Mã mới** giữ riêng `wall_before_finish_seconds` (CSV: “Thời gian trước
khi hoàn tất file”), còn `wall_seconds` (CSV: “Tổng thời gian chạy”) được chốt
**sau khi `finish()` đã ghi, đóng và công bố file**. Giá trị này được cập nhật
vào ô dành sẵn trong cùng file; không ghi lại danh sách ánh xạ. `wall_seconds`
không gồm chính thao tác cập nhật ô thời gian sau đó, `fsync`, hủy graph hay
thời gian build/chuyển cache của wrapper. Đây không phải thời gian chạy toàn bộ
tiến trình đến lúc thoát. Phạm vi được lưu rõ trong CSV/JSON.

Riêng bước kiểm chứng tập ánh xạ dùng **matches**: đồ thị con ghi 4.678.470 hàng
cho mỗi cấu hình SNAP/TCSR, 1/4 luồng; `--full-set` còn ghi 79.611.987 hàng
trên toàn graph cho mỗi cấu hình TCSR 1/4 luồng. Đây là các lần chạy riêng,
không phải các cột thống kê summary hoặc các lần đo độ ổn định. Từng file được
đọc và kiểm tra trước khi xóa. `query_seconds` trong chế độ matches có
bao gồm định dạng/ghi batch qua callback trong lúc tìm kiếm, nhưng không gồm
header trước `match`, đóng JSON/công bố file sau `match`, và không đảm bảo dữ
liệu đã được flush xuống thiết bị lưu trữ vật lý (`fsync` không được gọi).

## Độ ổn định và diễn giải tăng tốc

Script hỗ trợ `--repeats N` (mặc định 5; 0 để bỏ qua): chạy một lần đầy đủ làm
ấm không đưa vào thống kê, sau đó chạy N tiến trình mới tuần tự, cùng query,
cache TCSR, 4 luồng và chế độ summary. Mỗi lần kiểm tra lại số ánh xạ và trạng
thái hoàn tất. CSV gộp lưu từng `query_seconds`, trung bình, độ lệch chuẩn **mẫu**,
CV = độ lệch chuẩn / trung bình × 100%, min/max, CPU và RAM hệ thống.

Các số đo **lịch sử chưa ghim CPU** trên Intel Core i5-12500H:

| Lần đo | query_seconds |
|---|---:|
| 1 | 4,92735601 |
| 2 | 4,86906672 |
| 3 | 4,79794864 |
| 4 | 4,83704620 |
| 5 | 4,96202161 |

Trung bình **4,878687836 giây**; độ lệch chuẩn mẫu **0,066442679 giây**;
**CV = 1,361896509%**. Tất cả đều hoàn tất với **79.611.987 ánh xạ** và
**111.792.693 states**, ghi ra đĩa 0 ánh xạ. Số liệu từng lần và cấu hình đo
được giữ ở bảng trên để phân biệt với số đo mới đã giới hạn affinity.

Đã đo lại với mask **`0,2,4,6`** và một warmup đầy đủ không tính thống kê:

| Lần đo có affinity | query_seconds |
|---|---:|
| 1 | 4,98709914 |
| 2 | 4,93586796 |
| 3 | 4,93369810 |
| 4 | 4,80190248 |
| 5 | 4,85467558 |

Trung bình **4,902648652 giây**, độ lệch chuẩn mẫu **0,073570854 giây**,
**CV = 1,500634850%**. Tất cả có **79.611.987 ánh xạ**, **111.792.693 states**,
ghi 0 ánh xạ ra đĩa trong các lần đo summary. Nhóm “Độ ổn định 4 luồng” trong
CSV hiện là nhóm số đo có mask cố định này.

Cặp chạy TCSR summary mới, cùng mask, có `query_seconds` lần lượt
**13,4483893 giây** (1 worker) và **4,72639598 giây** (4 worker), tăng tốc khoảng
**2,85×**. Đây vẫn là một cặp lần chạy, không phải tỷ lệ giữa hai trung bình
đo lặp, và không thay thế cho profiling nguyên nhân tăng tốc.

CV dưới 5% chỉ cho thấy thời gian khá ổn định trong nhóm phép đo đó, **không
chứng minh không có race condition**. CV lớn hơn cũng không xác định nguyên
nhân là work-stealing hay false sharing: tải nền, lịch CPU, nhiệt độ và xung
nhịp đều có thể tác động. Số đo lịch sử không ghim CPU; số đo mới dùng mask
`0,2,4,6`, nhưng vẫn chưa ghim riêng từng worker hoặc kiểm soát tải nền.
Kiểm tra tính đúng đắn dựa trên đối chiếu oracle và tập ánh xạ, không dựa vào CV.

Mức tăng tốc ban đầu là `13,7319755 / 5,28173849 ≈ 2,60×`, so sánh riêng
`query_seconds` của TCSR 1 và 4 luồng ở chế độ summary. Chưa phải tỷ lệ từ trung
bình nhiều lần chạy cả hai cấu hình và không phải tốc độ xuất toàn bộ JSON.
Cách diễn đạt phù hợp cho báo cáo:

> Trên máy thử nghiệm, cấu hình 4 luồng đạt mức tăng tốc khoảng 2,6× so với
> 1 luồng trong phép đo truy vấn chỉ lưu thống kê. Mức tăng tốc dưới tuyến tính
> có thể chịu ảnh hưởng của truy cập bộ nhớ và chi phí đồng bộ; chưa có số đo
> băng thông hoặc profiling để xác định nút thắt chính.

Không khẳng định memory-bound, false sharing hoặc “máy cấu hình thấp” chỉ từ
hệ số 2,6×. Muốn quy nguyên nhân cần đo băng thông, cache miss, tải từng worker
và có baseline 1/4 luồng lặp lại trong cùng điều kiện.

## Ý nghĩa states

Trong lazy, mỗi worker tăng states ngay trước khi kiểm tra một ứng viên ở một
mức DFS, trước kiểm tra đỉnh đã dùng, degree, self-loop và canonical equivalence.
Cuối lần chạy cộng bộ đếm của các worker. Các tập ứng viên đã được ràng buộc
bằng phép giao CSR trước bước này; chi phí giao, dựng incoming CSR và chuẩn bị
query không thể hiện đầy đủ qua states. Prefix của tác vụ được chia không được
tính là lần thử mới chỉ vì tác vụ đổi worker.

Với Pokec cycle3, `states/matches = 111792693 / 79611987 ≈ 1,40421935`.
Đây không phải tỷ lệ cắt tỉa và không đủ để kết luận “cắt tỉa tuyệt vời”. Cần
so sánh cùng graph, query, định nghĩa bộ đếm, cấu hình và đo thời gian để đánh
giá. Đường eager có vị trí tăng bộ đếm khác, không so sánh trực tiếp với lazy.
Chưa thể đối chiếu các con số 1.035/1.125 nếu chưa xác nhận cùng graph, query,
cấu hình và định nghĩa bộ đếm.

## Đối chiếu SNAP

[Trang Pokec của SNAP](https://snap.stanford.edu/data/soc-Pokec.html) công bố
**32.557.458 triangles**. [Định nghĩa thống kê SNAP](https://snap.stanford.edu/data/index.html)
coi graph là **vô hướng** khi tính số này. Không so sánh trực tiếp với ánh xạ
cycle3 có hướng. Kết quả 79.611.987 chia 3 là **26.537.329 chu trình có hướng
nếu gộp các phép quay**, vẫn có thể có hai hướng trên cùng một bộ ba đỉnh.
Một tam giác vô hướng có thể cho 0, 3 hoặc 6 ánh xạ cycle3, tùy chiều cạnh.
Do đó tỷ lệ `79611987 / 32557458` không đo độ chính xác của matcher.

## Chạy lại

### Chạy truy vấn trên máy RAM 8 GB, CPU 4 nhân/4 luồng

```sh
python3 run.py --profile 8gb-4core \
  datasets/snap/soc-pokec-relationships.txt.gz \
  --query datasets/queries/cycle3.graph --all
```

Profile Linux này dùng cache TCSR, lazy CSR, mặc định 4 worker trên tối đa
4 lõi vật lý khác nhau và chỉ lưu thống kê. Không đặt giới hạn số kết quả hay
thời gian. Build dùng 2 job; sau build, chuyển cache và truy vấn kế thừa giới hạn
không gian địa chỉ ảo 6 GiB mỗi tiến trình (hoặc giới hạn hiện có thấp hơn).
Đây không phải giới hạn RAM tổng của hệ thống. Không chạy đồng thời các tác vụ
validation nặng để suy ra mức RAM của riêng truy vấn.

Lệnh này chạy toàn graph, không thực hiện bước xuất/sort toàn bộ tập ánh xạ
của `--full-set`. Script `validate_cycle3.py` vẫn là quy trình kiểm chứng riêng;
profile không áp dụng cho script đó. Số liệu lịch sử phía trên chưa được đo
với profile mới. Giới hạn CPU/RAM trên máy hiện tại không mô phỏng tốc độ CPU cũ.

Đã chạy lại Pokec cycle3 với profile này trên máy i5-12500H hiện tại, mask
`0,2,4,6`, 4 worker, giới hạn không gian địa chỉ 6 GiB: hoàn tất, **79.611.987
ánh xạ**, **111.792.693 states**, RAM đỉnh **459,434 MiB**, query **6,24404 giây**,
wall đến sau finish **7,89144 giây**. Chỉ đo một lần, không xuất ánh xạ và không
lặp lại phép so sánh toàn bộ tập ánh xạ với oracle trong lần này. Số đếm và states
khớp validation trước. File thống kê riêng:
`results/soc-pokec-relationships.txt.gz.tcsr_1793848131260687_66.csv`.
Đây là bằng chứng truy vấn này chạy trong giới hạn tài nguyên đã đặt, chưa phải
phép đo trên máy vật lý RAM 8 GB hoặc cam kết cho query/dataset khác.

Từ thư mục gốc dự án:

```sh
cmake -S . -B build
cmake --build build -j 4
ctest --test-dir build --output-on-failure
python3 scripts/validate_cycle3.py --dataset pokec --vertices 100000 \
  --cpus 0,2,4,6 --full-set --repeats 5
```

Script tạo thư mục kết quả riêng trong `results/validation-cycle3/`. Chỉ giữ
**một CSV gộp cho mỗi bộ dữ liệu**, gồm thống kê chạy và kiểm chứng độc lập.
Graph con, báo cáo trung gian và danh sách ánh xạ dùng để kiểm chứng nằm trong
thư mục tạm và bị xóa sau khi kiểm tra. Cần đủ dung lượng tạm
và RAM để so sánh tập ánh xạ trên graph con. Thời gian đo trong quy trình này
phục vụ kiểm chứng, không phải benchmark nhiều lần chạy có kiểm soát tải máy.
`--dataset livejournal` hoặc `--dataset all` dùng cùng quy trình cho dữ liệu còn
lại; số liệu trong bảng trên chỉ xác nhận Pokec.
`--repeats 5` đo 5 lần sau một warmup; `--repeats 0` bỏ phần đo độ ổn định.
`--cpus` phải là các CPU được phép dùng trên máy thực tế; kiểm tra topology
trước khi chọn mask trên máy khác. `--full-set` cần dung lượng tạm cho hai JSON
đầy đủ và RAM để sort/so sánh hai mảng bộ ba, sau đó xóa các file ánh xạ lớn.
Bỏ `--full-set` thì chỉ đối chiếu số lượng trên toàn graph, không được ghi nhận
là đã so sánh tập ánh xạ đầy đủ.
