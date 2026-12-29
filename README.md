# Thi trắc nghiệm trực tuyến bằng TCP

Đồ án Lập trình mạng, gồm server C và client terminal chạy trên Linux/WSL Ubuntu, nay tích hợp thêm **giao diện web (HTTP + WebSocket)** ngay trong cùng tiến trình `server` trên cùng một cổng TCP. Người dùng có thể thi bằng trình duyệt web, bằng client terminal `./client`, hoặc **kết hợp cả hai trong cùng phòng thi**. Server giữ đề, đáp án đúng, đồng hồ và quyền của chủ phòng. Client chỉ gửi lựa chọn, không gửi điểm hoặc thời gian tự tính.

## Chạy trên Windows bằng WSL

Dùng Ubuntu 22.04 trở lên (glibc có `closefrom`, libxcrypt hỗ trợ yescrypt). Trong terminal **Ubuntu/WSL**, nếu chưa có công cụ:

```bash
sudo apt update
sudo apt install build-essential libsqlite3-dev libcrypt-dev python3
```

1. Mở terminal WSL đầu tiên. Biên dịch rồi khởi động **một server** trong thư mục có `questions.tsv`:

   ```bash
   cd /mnt/d/LTMMT/Project/quiz
   make
   ./server 5500
   ```

2. Mở **giao diện web** trên trình duyệt (Chrome/Edge trên Windows kết nối trực tiếp vào WSL localhost):

   ```
   http://127.0.0.1:5500
   ```

   Và/hoặc trong **mỗi** terminal WSL khác, mở client terminal như cũ (dùng chung cổng `5500` và cùng phòng thi với trình duyệt):

   ```bash
   cd /mnt/d/LTMMT/Project/quiz
   ./client 127.0.0.1 5500
   ```

3. Gõ `REGISTER an` rồi nhập mật khẩu demo ở lời nhắc riêng. Gõ `LOGIN an` và nhập lại mật khẩu. Client thứ hai dùng tên khác, chẳng hạn `binh`. Tên từ 1–32 ký tự ASCII chữ, số hoặc `_`; mật khẩu từ 8–72 ký tự ASCII in được, không chứa khoảng trắng. Không dùng mật khẩu thật. Mỗi tài khoản chỉ đăng nhập ở một socket tại một thời điểm.

4. Dừng client bằng `QUIT`; dừng server bằng Ctrl+C ở terminal server. Mặc định server chỉ nghe loopback. Để demo giữa hai máy Linux trên LAN **tin cậy**, dùng `./server 5500 <IPv4-LAN-của-server>` và cho client kết nối tới IP đó. Không mở cổng ra Internet: giao thức chưa có TLS.

## Demo đối chiếu yêu cầu

| Bước | Client An | Client Bình | Dấu hiệu cần thấy |
|---|---|---|---|
| Luyện tập | `PRACTICE 3 60`, `ANSWER 1 B`, `SUBMIT` | | Đề riêng có 3 câu, tối đa 60 giây. `RESULT x 3` xuất hiện ngay khi nộp, hoặc tự xuất hiện lúc hết giờ. |
| Lập phòng | `CREATE 3 30` | `LIST`, rồi `JOIN <id>` | ID lấy từ `OK CREATE <id>`. Trạng thái ban đầu là `WAITING`. Chủ phòng cũng dự thi. |
| Phát đề | `START` | Không nhập gì | Cả hai nhận `EVENT BEGIN` và cùng một bộ `QUESTION`. `LIST` hiện `RUNNING`; người ngoài không thể vào. |
| Nộp sớm / hết giờ | `ANSWER 1 B`, `SUBMIT` | `ANSWER 1 A`, không nộp | An không sửa được bài sau khi nộp. Hết 30 giây, **mỗi người** nhận số đúng riêng, kể cả Bình. Câu bỏ trống tính sai. |
| Tra cứu | `RESULTS <id>` | `LIST` | Phòng `FINISHED`. Kết quả phòng đã kết thúc và tài khoản vẫn còn sau khi khởi động lại server trong cùng thư mục. |

Đổi `ANSWER <số câu> <A/B/C/D>` để sửa đáp án trước khi nộp. `LEAVE` chỉ dùng ở phòng chờ: thành viên rời phòng, còn chủ phòng rời sẽ hủy phòng và báo cho các thành viên. Nếu mất kết nối, đăng nhập lại bằng cùng tài khoản khi **server chưa restart** để tiếp tục. Đề được gửi lại nếu còn giờ; lựa chọn đã gửi vẫn còn. Không gửi đáp án đúng xuống client. Trong lúc thi, `RESULTS` chưa trả điểm, kể cả khi tất cả đã nộp sớm.

## Các kỹ thuật môn học nằm ở đâu?

| Bài đã học | Trong đồ án | Vì sao dùng ở đây? |
|---|---|---|
| `HW4/bai1/server.c` và `HW6/bai2/server.c`: `fork()` | `auth.c`: tiến trình con băm hoặc kiểm tra mật khẩu qua `socketpair()` | Hàm băm tốn CPU không chặn vòng lặp phòng thi. Tối đa bốn worker. Chỉ tiến trình cha ghi SQLite hoặc thay đổi phòng, không phải đồng bộ điểm giữa các process. |
| `HW5/bai1/server.c`, `HW6/bai1/server.c`: `pthread_create()` | `client.c`: luồng nhận dữ liệu riêng, luồng chính đọc bàn phím | Bình vẫn nhận đề và kết quả ngay cả khi đang đứng ở lời nhắc. Pipe đánh thức luồng nhập khi server đóng kết nối. |
| `20235694_HW7/HW7/Bai2/server.c`: ghép kênh bằng `select()`; `20235694_HW8/bai1/server.c`: `poll()` | `server.c`: `poll()` theo dõi listener, socket thí sinh và kênh trả kết quả của worker | Các phòng dùng chung một vòng lặp. Timeout lấy theo hạn gần nhất của đồng hồ monotonic, không cần client gửi lệnh kiểm tra hết giờ. |
| `20235694_HW8/bai1/server.c`: socket không chặn, `writev()` và số byte đã gửi | `server.c`, `web.c`: hàng đợi vòng theo socket; `writev()` gửi hai phần khi dữ liệu quấn cuối bộ đệm; nhận diện tự động TCP thuần / HTTP tĩnh / WebSocket RFC 6455 trên cùng cổng | TCP có thể đọc gộp, đọc thiếu hoặc chỉ ghi một phần. Server phục vụ cả client terminal lẫn trình duyệt web trong cùng vòng lặp `poll()` không chặn. |

`game.c` quản lý vòng đời phòng, chọn câu không lặp và chấm điểm. `store.c` dùng câu lệnh SQLite có bind tham số; điểm của cả phòng được ghi trong cùng một transaction. Tài khoản lưu dạng băm yescrypt có salt do libxcrypt sinh. Không sao chép cách lưu mật khẩu rõ trong một số bài tập cũ.

## Giao thức và giới hạn

Mỗi thông điệp là một dòng kết thúc bằng LF. Lệnh trên dây viết hoa bằng ASCII. Riêng `REGISTER` và `LOGIN`, client ghép tên với mật khẩu nhập ẩn thành một yêu cầu. Chỉ hai lệnh này và `QUIT` dùng được trước khi đăng nhập.

- Yêu cầu: `REGISTER user pass`, `LOGIN user pass`, `PRACTICE count seconds`, `CREATE count seconds`, `LIST`, `JOIN id`, `START`, `ANSWER index choice`, `SUBMIT`, `RESULTS id`, `LEAVE`, `QUIT`.
- Phản hồi: `OK <lệnh> ...` hoặc `ERR <lý_do> ...`. `LIST` liệt kê `ROOM id trạng_thái chủ_phòng số_câu giây số_người`, kết bằng `OK LIST`. `RESULTS` liệt kê `SCORE tên số_đúng tổng`, kết bằng `OK RESULTS`. Người đã đăng nhập được xem điểm các phòng công khai đã kết thúc.
- Server chủ động gửi `EVENT BEGIN count seconds_remaining`, các dòng `QUESTION index nội_dung | A: ... | B: ... | C: ... | D: ...`, và `RESULT số_đúng tổng`. Đánh số câu từ 1. `EVENT RESUME` báo trạng thái khi đăng nhập lại.
- Ngân hàng mẫu có 12 câu về lập trình mạng. Mỗi dòng TSV gồm câu hỏi, bốn lựa chọn và một đáp án A–D. Thêm câu ở máy server trước khi chạy. Nhận tối đa 128 câu trong ngân hàng; mỗi đề 1–32 câu nhưng không vượt số câu hiện có; thời gian 1–7200 giây. Tối đa 64 kết nối, 64 phòng/bài luyện đang hoạt động và 32 người/phòng.
- **Phạm vi dữ liệu:** tài khoản và điểm phòng đã kết thúc lưu vào `quiz.db`; phòng chờ, bài đang làm và kết quả luyện tập không khôi phục sau khi tắt server. Khi một client mất mạng đúng lúc công bố điểm thi, đăng nhập lại rồi dùng `RESULTS <id>`. Chỉ chạy một server cho một thư mục dữ liệu. Hàng đợi ra giới hạn 64 KiB/socket; client quá chậm hoặc danh sách lịch sử quá lớn có thể bị ngắt. Chưa phân trang lịch sử.

## Kiểm thử đã viết

Từ WSL, trong thư mục đồ án:

```bash
make test
```

Bộ kiểm thử gồm `test_quiz.py` (giao thức TCP thuần, tách/gộp gói, phòng thi, lưu trữ sau restart) và `test_web.py` (phục vụ HTTP tĩnh, bắt tay WebSocket RFC 6455, chặn cross-origin, và kiểm thử tương tác chéo giữa WebSocket + TCP trong cùng phòng thi). Cả hai đều chạy trên thư mục tạm, không đụng `quiz.db` đang demo.
