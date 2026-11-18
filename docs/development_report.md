# Báo cáo phát triển lazy subgraph matching

## Mục tiêu và phạm vi

Giữ nguyên bài toán: tìm mọi ánh xạ injective, non-induced, bảo toàn nhãn và
chiều cạnh của query trong data graph. Các tối ưu phải giữ nguyên tập kết quả
khi chạy đầy đủ. CLI mặc định lazy CSR, successor equivalence bật, các bộ
lọc mới tắt và scheduler shared. Cấu hình mới ưu tiên một worker, tự mmap CSR
nhị phân, incoming scan và ngân sách mảng làm việc 32 MiB.

## Các phần đã triển khai

| Thành phần | Thay đổi |
|---|---|
| Successor equivalence | Phân tích query một lần và chia sẻ plan bất biến giữa worker; nhóm đã chứng minh đối xứng hoàn toàn được loại prefix không chuẩn sớm hơn |
| Forward checking | Kiểm tra domain hợp lệ của những vai trò chưa gán bị ảnh hưởng |
| Failure cache | Lưu chứng cứ domain rỗng, key bao gồm các ràng buộc đã gán và used set liên quan; giới hạn số mục mỗi worker |
| Hall feasibility | Dùng matching hai phía phát hiện các vai trò chưa gán không có đủ đại diện khác nhau |
| Arc consistency | Kiểm tra hỗ trợ cạnh có hướng giữa các domain chưa gán; loại prefix khi suy ra domain rỗng |
| Work stealing | Deque riêng từng worker, lấy việc cục bộ theo LIFO và lấy việc của worker khác theo FIFO; vẫn có khóa chung |
| Mmap CSR | Ánh xạ read-only các mảng cạnh lớn, giữ kiểm tra CRC và endpoint theo khối |
| Benchmark | Ma trận bộ lọc × số luồng × scheduler × lưu trữ; lưu số đo thô và median, không báo speedup đầy đủ từ lần chạy có giới hạn |

Các phép kiểm tra mạnh có ngân sách công việc và quay về DFS bình thường khi
hết ngân sách. Kết luận thất bại do timeout hoặc ngắt kiểm tra không được cache.

## Kiểm chứng tính đúng

Toàn bộ 18 bài CTest đạt trong lần kiểm tra phát triển. Các phần mới được kiểm
tra bằng đối chiếu tập ánh xạ với vét cạn trên các graph nhỏ, gồm 60 ca ngẫu nhiên
có seed cố định và các ca xác định. Ma trận cấu hình có bật/tắt compression,
1/4 worker, thứ tự giao khác nhau, filter budget nhỏ, cache nhỏ, scheduler steal
và kết hợp mmap. Có kiểm thử riêng cho:

- Cạnh có hướng/hai chiều, self-loop, nhãn, query rời rạc và query rỗng.
- Giới hạn số kết quả, timeout, lỗi callback, hủy worker và drain kết quả.
- API homomorphism, để tránh áp nhầm injectivity hoặc Hall.
- Failure cache đổi used set thì không dùng nhầm chứng cứ cũ.
- Đổi binding không liên quan có thể tái sử dụng chứng cứ domain rỗng.
- Hall/arc phát hiện thất bại mà forward checking chưa phát hiện.
- Ngân sách nhỏ không cắt nhầm nhánh và không lưu thất bại chưa chứng minh.
- Memory/mmap trả cùng ánh xạ, giữ ID gốc và từ chối CSR bị hỏng.
- Một tác vụ donate thực sự được lấy từ deque của worker khác.

## Benchmark tổng hợp có thể tái lập

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j 4
ctest --test-dir build --output-on-failure
python3 scripts/benchmark_suite.py --output-dir results/my-development-suite --repeat 3
```

Suite có 5 ca, 6 variant bộ lọc, 2 số luồng (1/4), 2 scheduler, 2 cách lưu trữ,
3 lần lặp: **720 lần chạy đầy đủ**. Trong mỗi ca, số ánh xạ của các cấu hình
phải bằng nhau. So sánh số đếm trong suite không thay thế kiểm chứng toàn bộ
tập ánh xạ của bộ regression.

Bảng dưới ghi phép đo trước đợt cải tiến low-memory, dùng 1 worker, scheduler shared, storage memory, successor equivalence
bật. Số trạng thái DFS không bao gồm chi phí duyệt domain hoặc hỗ trợ cạnh của
bộ lọc; do đó phải đọc cùng số phép giao và thời gian trong báo cáo JSON.

| Ca | Ánh xạ | Baseline | Forward | Hall | Arc | Tất cả |
|---|---:|---:|---:|---:|---:|---:|
| Cycle3 tổng hợp | 45 | 279 | 279 | 279 | 195 | 195 |
| Sao 5 đỉnh | 5.040 | 1.761 | 1.761 | 1.761 | 1.761 | 1.761 |
| Clique 4 đỉnh | 1.680 | 512 | 512 | 512 | 512 | 512 |
| Thiếu đại diện riêng biệt | 0 | 9 | 7 | 1 | 7 | 1 |
| Thiếu hỗ trợ cạnh | 0 | 2 | 2 | 2 | 1 | 1 |

Kết quả cho thấy mỗi bộ lọc có trường hợp hữu ích; không có cơ sở bật tất cả
theo mặc định để khẳng định nhanh hơn. Trên sao/clique này, bộ lọc không giảm
states và có thể tăng công việc. Failure cache không có hit trong bộ suite này;
tính tái sử dụng và vô hiệu hóa của nó được kiểm tra riêng, chưa chứng minh
lợi ích hiệu năng cho dữ liệu thực.

Các report thô của lần chạy phát triển nằm trong
`results/development-suite-final/`, bắt đầu từ `index.json`. Đây là dữ liệu tổng
hợp nhỏ, không phải benchmark Pokec/LiveJournal; không suy ra tốc độ hoặc mức
giảm RAM trên mạng xã hội lớn từ bảng này.

## Giới hạn còn lại

Mmap chưa đưa mọi cấu trúc ra đĩa: offset/nhãn/ID và trạng thái worker vẫn chiếm
RAM; incoming CSR chỉ được dựng khi chọn incoming-mode memory; khởi tạo vẫn đọc toàn file để kiểm tra CRC. Định dạng hiện
tại sử dụng offset uint32. Chưa triển khai hybrid DFS/BFS, phân bố NUMA theo socket,
backjumping lazy hoặc toàn bộ FD/CD nguyên bản của TriFMatch. Các điều kiện Hall,
arc và cache ở đây cần được trình bày đúng tên, không coi là tái hiện đầy đủ
FiPE/MAVIS hoặc một đóng góp mới đã được xác nhận trong nghiên cứu.

[Cấu hình, ngữ nghĩa cache/budget và cách benchmark dữ liệu riêng](lazy_forward_check.md).

Bản cải tiến cho máy yếu và phép đo mới: [low_memory.md](low_memory.md).
