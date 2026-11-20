# Bộ 30 mẫu query: 3, 4 và 6 đỉnh

Mỗi cỡ có 10 mẫu liên thông yếu, không trùng nhau khi đổi tên đỉnh và giữ hướng cạnh.
Tất cả đỉnh có nhãn 0 để dùng với dữ liệu SNAP hiện tại; không có self-loop.

**Riêng 3 đỉnh chỉ có 2 hình liên thông vô hướng** (đường đi/sao hai cánh và tam giác).
Mười mẫu cỡ 3 khác nhau về hướng cạnh hoặc số cặp hai chiều, không phải mười hình vô hướng.

Matcher tìm ánh xạ injective, **non-induced**: dữ liệu được phép có thêm cạnh.
Vì vậy một vị trí trong đồ thị lớn có thể khớp nhiều mẫu; số ánh xạ cũng có thể đếm
cùng một tập đỉnh nhiều lần do đối xứng. Chu trình là các đỉnh rời nối thành vòng;
không có khái niệm đường tròn hình học riêng trong dữ liệu graph.

## 3 đỉnh

![10 mẫu 3 đỉnh](3/gallery.svg)

| Tệp query | Dạng | Cạnh có hướng |
|---|---|---:|
| [path](3/path.graph) | Đường đi một chiều | 2 |
| [star_out](3/star_out.graph) | Sao tỏa ra: một nguồn, hai đích | 2 |
| [star_in](3/star_in.graph) | Sao hội tụ: hai nguồn, một đích | 2 |
| [cycle](3/cycle.graph) | Tam giác tuần hoàn | 3 |
| [feed_forward](3/feed_forward.graph) | Tam giác truyền xuôi | 3 |
| [reciprocal_path](3/reciprocal_path.graph) | Đường đi với hai cặp cạnh hai chiều | 4 |
| [mutual_tail_out](3/mutual_tail_out.graph) | Cặp hai chiều có đuôi đi ra | 3 |
| [mutual_tail_in](3/mutual_tail_in.graph) | Cặp hai chiều có đuôi đi vào | 3 |
| [cycle_mutual](3/cycle_mutual.graph) | Tam giác tuần hoàn có một cạnh hai chiều | 4 |
| [clique_mutual](3/clique_mutual.graph) | Tam giác đầy đủ hai chiều | 6 |

## 4 đỉnh

![10 mẫu 4 đỉnh](4/gallery.svg)

| Tệp query | Dạng | Cạnh có hướng |
|---|---|---:|
| [path](4/path.graph) | Đường đi bốn đỉnh | 3 |
| [star_out](4/star_out.graph) | Sao ba cánh tỏa ra | 3 |
| [star_in](4/star_in.graph) | Sao ba cánh hội tụ | 3 |
| [cycle](4/cycle.graph) | Hình vuông tuần hoàn | 4 |
| [diamond](4/diamond.graph) | Hình thoi: hai nhánh cùng nguồn và đích | 4 |
| [tailed_triangle](4/tailed_triangle.graph) | Tam giác có đuôi | 4 |
| [square_diagonal](4/square_diagonal.graph) | Hình vuông có đường chéo | 5 |
| [clique_forward](4/clique_forward.graph) | Bốn đỉnh đầy đủ, các cạnh hướng từ ID nhỏ đến lớn | 6 |
| [cycle_mutual](4/cycle_mutual.graph) | Hình vuông với bốn cạnh hai chiều | 8 |
| [star_mixed](4/star_mixed.graph) | Sao hỗn hợp: một cạnh vào, hai cạnh ra | 3 |

## 6 đỉnh

![10 mẫu 6 đỉnh](6/gallery.svg)

| Tệp query | Dạng | Cạnh có hướng |
|---|---|---:|
| [path](6/path.graph) | Đường đi sáu đỉnh | 5 |
| [star_out](6/star_out.graph) | Sao năm cánh tỏa ra | 5 |
| [cycle](6/cycle.graph) | Lục giác tuần hoàn | 6 |
| [cycle_chord](6/cycle_chord.graph) | Lục giác có dây cung | 7 |
| [branched_tree](6/branched_tree.graph) | Cây phân nhánh hai tầng | 5 |
| [double_star](6/double_star.graph) | Hai tâm sao nối nhau | 5 |
| [triangle_tail](6/triangle_tail.graph) | Tam giác nối với đuôi ba cạnh | 6 |
| [two_triangles](6/two_triangles.graph) | Hai tam giác nối bằng một cạnh cầu | 7 |
| [ladder](6/ladder.graph) | Hình thang hai hàng, ba bậc | 7 |
| [bipartite](6/bipartite.graph) | Hai phía K3,3: ba nguồn nối tới ba đích | 9 |

## Chạy một mẫu trên đồ thị lớn

Từ thư mục gốc repo, ví dụ chạy lục giác đến khi tìm hết:

```sh
python3 run.py datasets/snap/soc-pokec-relationships.txt.gz.tcsr \
  --query datasets/queries/motifs/6/cycle.graph --all --heap-limit-mb 0
```

Chạy xong một mẫu rồi đổi đường dẫn `--query` để chạy mẫu tiếp theo.
Mỗi lượt tạo CSV riêng trong `results/`; `completed` xác nhận đã tìm hết.
Lệnh trên không giới hạn thời gian hoặc số ánh xạ và không đặt thêm giới hạn heap.
Có thể thay data bằng LiveJournal1. Thêm `--output-mode matches` để xuất JSON ánh xạ.

Tái tạo catalogue bằng:

```sh
python3 scripts/generate_query_catalog.py
```
