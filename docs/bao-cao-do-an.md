# Báo cáo đồ án Lập trình mạng

**Đề tài:** Xây dựng ứng dụng thi trắc nghiệm trực tuyến  
**Công nghệ:** C, TCP/IPv4, POSIX, SQLite.  
**Môi trường:** Linux hoặc Ubuntu trên Windows Subsystem for Linux (WSL).

## 1. Mục tiêu và phạm vi

Ứng dụng cho phép thí sinh luyện tập cá nhân hoặc thi chung trong một phòng. Mỗi thí sinh dùng một client dòng lệnh. Server quản lý tài khoản, trạng thái phòng, đề thi, thời hạn và điểm số. Phạm vi là demo trên máy cục bộ hoặc mạng nội bộ tin cậy, không phải dịch vụ thi công khai trên Internet.

[Sơ đồ kiến trúc tương tác](../.archify/architecture-thi-trac-nghiem-20261215/kien-truc-thi.html) · [Hướng dẫn chạy và demo](../README.md)

## 2. Nghiệp vụ

| Nghiệp vụ | Thao tác | Quy tắc và kết quả |
|---|---|---|
| Đăng ký, đăng nhập | `REGISTER`, `LOGIN` | Tên tài khoản phải hợp lệ và không trùng. Mật khẩu nhập ẩn trên terminal. Server lưu giá trị băm có salt. Đăng ký không tự đăng nhập. Mỗi tài khoản chỉ có một phiên trực tuyến. |
| Luyện tập | `PRACTICE <số câu> <giây>` | Server chọn đề riêng, bắt đầu tính giờ ngay và gửi câu hỏi. Thí sinh gửi lựa chọn qua `ANSWER`. Nộp sớm hoặc hết giờ đều nhận số câu đúng. Không lưu lịch sử luyện tập. |
| Tạo, liệt kê và tham gia phòng | `CREATE`, `LIST`, `JOIN <id>` | Người tạo cấu hình số câu và số giây, đồng thời là chủ phòng và thí sinh. Phòng mới ở trạng thái chờ. Chỉ tham gia được trước khi bắt đầu. Mỗi tài khoản chỉ ở một phòng hoặc một bài luyện tập tại một thời điểm. |
| Bắt đầu thi, trả lời và nộp | `START`, `ANSWER <số câu> <A/B/C/D>`, `SUBMIT` | Chỉ chủ phòng được bắt đầu. Mọi thành viên nhận cùng đề. Có thể đổi đáp án trước hạn nếu chưa nộp. Nộp sớm khóa bài cá nhân nhưng không kết thúc phòng. |
| Hết giờ và xem kết quả | Server tự chấm; client dùng `RESULTS <id>` | Server chấm cả bài chưa nộp. Câu bỏ trống tính sai. Server lưu điểm cả phòng, gửi số câu đúng riêng cho từng người đang trực tuyến, và cho phép tài khoản đã đăng nhập tra cứu phòng đã kết thúc. |

Vòng đời phòng: **Chưa bắt đầu (`WAITING`)**, **Đang diễn ra (`RUNNING`)**, **Đã kết thúc (`FINISHED`)**. Trong phòng chờ, `LEAVE` cho phép thành viên rời phòng. Nếu chủ phòng rời, server hủy phòng và thông báo cho thành viên. Khi mất kết nối, thí sinh có thể đăng nhập lại để tiếp tục nếu server vẫn chạy và chưa hết giờ. Bài đã nộp vẫn bị khóa sau khi kết nối lại.

## 3. Kiến trúc và dữ liệu

| Thành phần | Trách nhiệm |
|---|---|
| [`client.c`](../client.c) | Đọc lệnh và nhập mật khẩu ẩn. Nhận và hiển thị phản hồi, đề, điểm từ server. |
| [`server.c`](../server.c) | Nhận kết nối, tách thông điệp, kiểm tra đăng nhập, điều phối nghiệp vụ và xếp hàng gửi. |
| [`auth.c`](../auth.c) | Tiến trình con băm hoặc kiểm tra mật khẩu. Trả kết quả về tiến trình cha qua `socketpair()`. |
| [`game.c`](../game.c) | Nạp ngân hàng câu hỏi, quản lý bài luyện và phòng thi, tính hạn, phát đề và chấm bài. |
| [`store.c`](../store.c) | Tạo và đọc SQLite. Lưu tài khoản, phòng hoàn tất và điểm thí sinh. |

**Ngân hàng câu hỏi.** [`questions.tsv`](../questions.tsv) nằm phía server. Mỗi dòng có sáu cột phân tách bằng Tab: câu hỏi, lựa chọn A, B, C, D và chữ cái đáp án đúng. Server nạp file khi khởi động. Khi bắt đầu một lượt, server chọn đủ số câu không lặp. Client nhận câu hỏi và các lựa chọn, không nhận đáp án đúng.

**Dữ liệu đang thi.** Phòng chờ, thứ tự câu hỏi, lựa chọn của từng người, cờ nộp bài và hạn thi nằm trong bộ nhớ của server. Server đối chiếu từng lựa chọn với đáp án đúng theo thứ tự đề đã phát. Không khôi phục trạng thái thi sau khi tắt server.

**Dữ liệu bền vững.** SQLite tự tạo `quiz.db` trong thư mục làm việc của server. Không cần chạy dịch vụ cơ sở dữ liệu riêng.

| Bảng | Nội dung |
|---|---|
| `users` | Tên tài khoản làm khóa chính và giá trị băm mật khẩu. |
| `rooms` | Mã phòng đã kết thúc, tên chủ phòng, số câu, thời lượng và số thành viên. |
| `scores` | Mã phòng, vị trí thí sinh trong danh sách, tên và số câu đúng. Mã phòng tham chiếu `rooms`. |

Bản ghi phòng và toàn bộ điểm đi cùng một giao dịch SQLite. Nếu lưu thất bại, server giữ bài trong bộ nhớ và thử lại; không công bố phòng đã hoàn tất trước khi ghi thành công. Database không lưu đề đã phát, đáp án từng câu của thí sinh hoặc điểm luyện tập.

## 4. Kỹ thuật lập trình mạng

| Kỹ thuật | Cách sử dụng và lý do |
|---|---|
| **TCP và đóng khung theo LF** | TCP là luồng byte, không đảm bảo ranh giới mỗi lần gửi. Hai phía dùng ký tự xuống dòng LF làm ranh giới. Server giữ mảnh lệnh nhận dở, xử lý nhiều lệnh nhận gộp và từ chối dòng sai định dạng hoặc quá dài. |
| **Tiến trình con với `fork()`** | Băm yescrypt tốn CPU nên được xử lý bên ngoài vòng lặp phục vụ thi. Chỉ tiến trình cha ghi SQLite và quản lý phòng. Socket cục bộ truyền kết quả xác thực, và số tiến trình xác thực đồng thời được giới hạn. Kế thừa mô hình tiến trình của HW4 và HW6. |
| **Đa luồng với `pthread`** | Client dùng luồng chính đọc bàn phím và luồng riêng nhận thông báo TCP. Vì vậy, thí sinh nhận đề và điểm ngay cả khi không gõ lệnh. Tiếp nối bài đa luồng HW5 và HW6. |
| **Ghép kênh I/O với `poll()`** | Server theo dõi socket lắng nghe, socket client và kênh kết quả từ tiến trình con trong một vòng lặp. Thời gian chờ lấy theo hạn gần nhất, dựa trên `CLOCK_MONOTONIC`. Phòng vẫn hết hạn nếu không có lưu lượng mạng. Mô hình kế thừa `select()` ở HW7 và `poll()` ở HW8. |
| **I/O nâng cao với socket không chặn và `writev()`** | Mỗi client có hàng đợi gửi hữu hạn. Khi dữ liệu quấn qua cuối bộ đệm vòng, `writev()` có thể gửi cả hai vùng trong một lần gọi. Server chỉ bỏ số byte đã ghi và chờ lượt `POLLOUT` sau nếu chưa gửi hết. Tiếp nối xử lý ghi từng phần ở HW8. |

Các câu SQL sử dụng câu lệnh chuẩn bị trước và bind tham số. Server xác thực quyền chủ phòng, thời hạn và chỉ số câu hỏi trước khi cho thay đổi bài thi. Mật khẩu băm có salt ở nơi lưu, nhưng giao thức TCP chưa có TLS. Không dùng mật khẩu thật khi demo.

## 5. Kiểm thử và trình diễn

Bộ kiểm thử [`test_quiz.py`](../test_quiz.py) dùng TCP loopback và một thư mục dữ liệu tạm. Hai ca đã chạy đạt trên Ubuntu 24.04 trong WSL ở lượt kiểm thử trước. Bộ test kiểm tra lệnh chia/gộp, luyện tập nộp sớm và hết giờ, quyền bắt đầu, cấm vào muộn, phát cùng đề, khóa bài nộp sớm và điểm còn sau khi server khởi động lại. Bộ test gọi server trực tiếp qua socket, chưa kiểm tra thao tác gõ lệnh trên client terminal. Lượt đó biên dịch client còn một cảnh báo trong bộ xử lý tín hiệu.

**Kịch bản trình diễn đề xuất:**

1. Mở một server và hai client. Đăng ký, đăng nhập bằng hai tài khoản khác nhau.
2. Client An chạy `CREATE 3 30`. Client Bình dùng `LIST` và `JOIN <id>`.
3. An chạy `START`. Bình không nhập lệnh nhưng vẫn nhận đề giống An.
4. An gửi đáp án rồi `SUBMIT`. Bình trả lời nhưng không nộp. Hết giờ, cả hai nhận điểm riêng.
5. Chạy `RESULTS <id>` để kiểm tra điểm đã lưu. Có thể khởi động lại sau khi phòng kết thúc và tra cứu lần nữa.

## 6. Đánh giá phạm vi

Đồ án minh họa cách nhiều client cùng thi trên TCP trong khi server nắm quyền quyết định thời gian và điểm. Giao diện dòng lệnh đủ để trình bày luồng mạng. Hệ thống không cung cấp giao diện web, mã hóa đường truyền, khôi phục phòng đang thi sau sự cố, hoặc phân trang lịch sử phòng.
