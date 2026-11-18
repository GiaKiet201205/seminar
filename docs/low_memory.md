# Tìm đồ thị con trên máy ít tài nguyên

## Cách chạy ưu tiên

```sh
python3 run.py --profile low-memory DATA.txt.gz --query QUERY.graph --all \
  --heap-limit-mb 512 --workspace-mb 16 --output results/low-memory.csv
```

Không cần CPU nhiều lõi. Profile dùng một worker, buffer 128 hàng, graph mmap và
incoming scan. Chế độ summary chỉ đếm, không tạo hàng ánh xạ trong bộ đệm. Các bộ lọc mạnh vẫn tắt nếu không chủ động bật; chúng có thể tăng
chi phí trên những query dễ khớp. Build mặc định một compiler job;
`--build-jobs N` thay đổi riêng mức song song khi biên dịch.

Không dùng profile thì CLI cũng mặc định một worker, buffer 256 hàng,
`--graph-storage auto`, incoming scan, ngân sách mảng làm việc 32 MiB.
`auto` mmap file CSR nhị phân trong lazy mode, còn text được đọc theo cách cũ.
Wrapper `run.py` chuẩn bị/tái sử dụng CSR trước khi gọi matcher.

## 1. Không dựng incoming CSR

`--incoming-mode scan` dùng weak CSR có sẵn làm tập bao của các đỉnh đi vào.
Từng ứng viên được kiểm tra lại bằng cạnh có hướng trước khi gán hoặc dùng làm
support cho bộ lọc. Nếu đỉnh cha có self-loop, dùng label slice làm tập bao để
không bỏ sót trường hợp homomorphism tái sử dụng đỉnh cha; weak CSR không chứa
self-loop. Injectivity và self-loop của đỉnh query vẫn được kiểm tra riêng.

Chế độ này không cấp phát incoming offset/adjacency. Đổi bằng
`--incoming-mode memory` để dựng incoming CSR đầy đủ khi có RAM và muốn đối chiếu
tốc độ. Cả hai chế độ phải cho cùng tập ánh xạ khi tìm hết.

## 2. Ngân sách bộ đệm và fallback không mất kết quả

`--workspace-mb N` chia tổng ngân sách mảng làm việc cho các worker và hai provider
DFS/lookahead khi bật pruning. Mỗi provider có hạn mức cố định theo depth cho
các vector giao tập. Nếu phép giao cần bộ đệm lớn hơn hạn mức, provider trả một
lát CSR/label nhỏ nhất làm tập bao và kiểm tra ràng buộc từng ứng viên khi duyệt.
`--workspace-mb 0` cho phép tìm kiếm mà không cấp phát vector kết quả giao tập.

Quyết định fallback được xác định từ operands và hạn mức cố định, không phụ
thuộc lịch sử cấp phát của worker. Chia sẻ view ancestor bị tắt trong đường có
ngân sách, để task donate luôn tái tạo cùng dãy ứng viên và cùng khoảng chỉ số.
Đây là yêu cầu đúng của song song hóa, không chỉ là lựa chọn hiệu năng.

Lookahead có phần ngân sách riêng cho domain và failure cache. Các vector domain
được giải phóng giữa các lần kiểm tra, tránh tích lũy capacity theo nhiều depth.
Failure cache dùng các slot cố định và key đầy đủ; va chạm hash thay mục cũ,
không bao giờ dùng hash đơn thuần làm bằng chứng thất bại. Số slot thực tế có thể
nhỏ hơn `--failure-cache N` nếu ngân sách byte không đủ.

Ngân sách này áp dụng cho các mảng ứng viên/domain/cache, không bao gồm graph,
metadata query, bộ đệm output, allocator và cấu trúc tạm của matching Hall.
`candidate_scan_fallbacks` cho biết số lần đã chuyển sang duyệt tập bao.
`peak_candidate_buffer_bytes` chỉ đo các vector giao tập, không phải tổng RSS.

## 3. Giới hạn cấp phát và số đo bộ nhớ

`--heap-limit-mb N` dùng Linux `RLIMIT_DATA`, giữ nguyên giới hạn kế thừa nếu nó
chặt hơn. Giá trị 0 không đặt giới hạn mới. Profile low-memory mặc định 512 MiB;
có thể thay đổi theo máy. Khi cấp phát thất bại, matcher trả mã lỗi và không công
bố file kết quả hoàn tất; không bỏ nhánh hay báo số đếm một phần thành kết quả đủ.

Giới hạn này áp dụng cho heap/anonymous allocation, **không phải trần RSS**.
Các trang file mmap có thể làm RSS vượt giới hạn heap; page cache của hệ điều
hành cũng tiêu thụ RAM. Chưa có giới hạn cgroup cho tổng RAM của mọi tiến trình.

CSV/JSON bổ sung:

- Dung lượng mảng graph sở hữu trong RAM, không gồm các mảng cạnh mmap.
- Dung lượng incoming CSR, bằng 0 khi dùng scan.
- Bộ đệm ứng viên, bộ nhớ failure cache và số lần fallback.
- Giới hạn heap thực tế, số worker và RSS đỉnh toàn tiến trình.

Ước lượng mảng graph không bao gồm mọi object/hash table/allocator, không thay
thế RSS. Offset, nhãn, ID gốc và reverse label index vẫn được giữ trong RAM;
nhu cầu này tăng theo số đỉnh. Định dạng CSR vẫn dùng offset uint32.

## 4. Chuẩn bị SNAP bằng bộ chuyển đổi trên đĩa

Profile low-memory dùng `scripts/convert_graph_disk.py` cho SNAP text/gzip.
SQLite lưu đỉnh/cạnh và sắp xếp trên đĩa, cache database 8 MiB, batch nhập 10.000
cạnh, buffer ghi tối đa khoảng 64 KiB. Dòng chú thích/trống được bỏ qua, cạnh
trùng được gộp, chiều cạnh/self-loop và ID gốc được giữ nguyên. ID nội bộ được
gán theo thứ tự ID gốc; khác thứ tự nội bộ của converter cũ không đổi ý nghĩa
ánh xạ xuất ra ngoài.

```sh
python3 scripts/convert_graph_disk.py DATA.txt.gz DATA.tcsr --heap-limit-mb 512
```

Định dạng `.tcsr` và CRC không đổi, dùng được với cả memory/eager/mmap. Bộ chuyển
đổi không ghi đè output; lỗi sẽ dọn file tạm của nó. Cần thêm dung lượng đĩa cho
SQLite, các bước sắp xếp và CSR. Thời gian chuẩn bị có thể lâu hơn converter RAM.

Phiên bản này chỉ nhận SNAP pairs không nhãn, ID nguyên không âm nhỏ hơn 2^63.
Labeled `.graph` phải được chuyển CSR trước bằng converter cũ; profile không
âm thầm dùng converter RAM cho labeled data. Giới hạn heap được áp dụng cả cho
bộ chuyển đổi SNAP và matcher của profile. Giới hạn không bao gồm quá trình build.

## 5. Kiểm chứng dưới giới hạn tài nguyên

Tái lập phép đo lớn:

```sh
python3 scripts/validate_low_memory.py --output-dir results/my-low-memory \
  --vertices 1000000 --low-heap-mb 64 --baseline-heap-mb 256
```

Đồ thị tổng hợp có **1.000.000 đỉnh, 12.000.000 cạnh có hướng**. Mỗi đỉnh nối
đến các đỉnh cách nó ±1..±6 trên vòng. Query là cycle3 có hướng. Với N > 18,
số ánh xạ chính xác là N nhân số bộ bước a,b,c khác 0 trong [-6,6] thỏa a+b+c=0:
**90.000.000 ánh xạ**. Đây là oracle từ cấu trúc đồ thị, không chỉ đối chiếu số
đếm giữa hai phiên bản cùng thuật toán.

Tất cả tiến trình đo được pin vào một CPU. RSS lấy từ `wait4` của từng tiến trình;
thời gian truy vấn không gồm chuyển đổi hay nạp graph. Kết quả một lần chạy:

| Cấu hình | Trần heap | Mảng graph sở hữu | Incoming CSR | RSS đỉnh | Thời gian query | Kết quả |
|---|---:|---:|---:|---:|---:|---|
| Memory + incoming đầy đủ | 256 MiB | 164,0 MiB | 49,6 MiB | 173,8 MiB | 3,29 s | Đủ 90 triệu |
| Mmap + incoming scan | 64 MiB | 22,9 MiB | 0 | 120,5 MiB | 3,76 s | Đủ 90 triệu |
| Mmap + scan + workspace 0 | 64 MiB | 22,9 MiB | 0 | 120,5 MiB | 4,18 s | Đủ 90 triệu |
| Memory + incoming, heap chặt | 64 MiB | — | — | — | — | Lỗi cấp phát, không công bố kết quả |

Mảng graph sở hữu đã bao gồm incoming, không cộng hai cột này thành tổng.
Workspace 0 có 12 triệu lần fallback và 0 byte vector kết quả giao tập. Chuyển
đổi 12 triệu cạnh bằng SQLite hoàn tất dưới trần heap 64 MiB, RSS đỉnh khoảng
39,7 MiB. Các số này cho thấy đánh đổi RAM/thời gian, không phải cam kết tốc độ
trên mọi máy yếu. Pin một CPU không mô phỏng xung nhịp, ổ đĩa hay cache của máy khác.

Report và log: `results/low-memory-million/report-final.json`. Phép đo nhỏ hơn
100.000 đỉnh/1,2 triệu cạnh nằm ở `results/low-memory-validation/report.json`.
Đây chưa phải phép đo trên Pokec/LiveJournal. Không suy ra khả năng xử lý mọi
đồ thị hàng tỷ cạnh hoặc tổng RAM hệ thống từ các ca tổng hợp này.

## 6. Kiểm thử

19 bài CTest đạt, bao gồm đối chiếu với vét cạn khi workspace bằng 0, incoming
scan/memory, cả hai thứ tự giao, nhiều worker và task donation, bộ lọc mạnh,
homomorphism có self-loop, chuyển đổi SNAP trên đĩa, ID thưa, CRC, profile công
khai và lỗi heap không xuất kết quả giả. Các phép đo lớn ở trên tìm đến hết,
không dùng giới hạn số kết quả hoặc thời gian.
