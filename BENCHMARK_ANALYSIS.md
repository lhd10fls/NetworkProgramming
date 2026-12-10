# Đối chiếu tiêu chí sau khi sửa giao thức

Tài liệu này thay mô tả phiên bản giao thức cũ. Chạy build-windows.ps1 và tests/test_integration.py để kiểm chứng bản hiện tại. Điểm thực tế do giảng viên quyết định.

| Tiêu chí Excel | Triển khai hiện tại |
|---|---|
| Xử lý truyền dòng (1) | net.c đọc đến CRLF, hỗ trợ UTF-8, quoting, ROW; không có length prefix |
| Socket server (2) | server.c: một pthread/client, khóa gửi, SQLite chung |
| Đăng ký và quản lý tài khoản (2) | REGISTER/LOGIN/LOGOUT; PBKDF2. Đã bỏ đổi mật khẩu theo yêu cầu mới, cần xác nhận phạm vi tiêu chí với giảng viên |
| Đăng nhập và phiên (2) | Một phiên/tài khoản trên server; giải phóng khi logout/disconnect |
| Kiểm soát quyền (1) | Chỉ chủ phòng START; chỉ thành viên làm bài; bài cá nhân chỉ chủ sở hữu |
| Luyện tập (1) | CREATE/QUESTIONS/ANSWER/SUBMIT/STATUS với phạm vi PRACTICE |
| Tạo phòng (2) | CREATE ROOM; chọn và cố định đề SQLite |
| Danh sách phòng (1) | LIST ROOMS, phản hồi 121 |
| Tham gia phòng (2) | JOIN ROOM chỉ khi WAITING, tối đa 32 người |
| Bắt đầu (1) | START ROOM; AWAIT ROOM nhận 125 đề |
| Nộp bài (3) | SUBMIT ROOM trả 127; hết giờ tự chấm và gửi 210 |
| Kết quả phòng (1) | RESULTS ROOM trả 129 khi FINISHED |
| Log (1) | Hàm log_event trong server.c ghi bảng logs của SQLite và ghi nối tiếp file logs/server.log qua log_file_event; có thời gian, user_id, event, detail và mutex bảo vệ file |

## Thay đổi cần biết

net.c có codec chuyển chuỗi trường nội bộ thành giao thức văn bản và ngược lại. Các chuỗi cũ dùng | trong server.c/client.c không phải dữ liệu truyền qua TCP. Phản hồi trên mạng dùng nhóm lỗi 400/401/403/404/409/500 thống nhất, theo sau là lý do; thành công 110–134, sự kiện 210. AWAIT là hành động; WAITING/RUNNING/FINISHED là trạng thái.

Đã bỏ ADDQ và CHPASS ở dispatch và menu. Ngân hàng câu hỏi chuẩn bị qua seed_questions.c. Mã lỗi lỗi SQLite có thể còn được gộp thành mã xung đột trong một số nhánh kế thừa, ví dụ lỗi INSERT tài khoản được báo USER_EXISTS; không nên hiểu mọi lỗi cơ sở dữ liệu đều trả 500 DB.

## Kiểm chứng

Bộ kiểm thử gửi trực tiếp thông điệp CRLF dạng văn bản, kiểm tra phân mảnh, gộp nhiều dòng, login, quyền, vòng đời phòng, sửa đáp án, nộp, tự chấm khi hết giờ, practice dùng lệnh chung và UI client thật với tiếng Việt. Database test tạm; không thay ngân hàng/tài khoản thực.

## Giới hạn

Chưa TLS hoặc giới hạn thử mật khẩu; PBKDF2 vẫn chạy dưới khóa SQLite chung. AWAIT dùng thăm dò 100 ms, một server không chia sẻ registry phiên với server khác. Cấu trúc SQLite và question.db được giữ tương thích.

## Tài khoản thống nhất và tương thích database

Ứng dụng đã bỏ vai trò admin/student và EXAM_ADMIN_CODE khỏi đăng ký, đăng nhập, menu và kiểm tra quyền. REGISTER chỉ nhận username password, LOGIN trả 111 không có tham số role. Quyền phụ thuộc người tạo phòng, thành viên phòng hoặc chủ bài cá nhân. Cột users.role được giữ như dữ liệu tương thích với database cũ; tài khoản mới ghi giá trị legacy student để đáp ứng ràng buộc cũ, không dùng cột này để phân quyền. Tài khoản admin cũ vẫn đăng nhập được như mọi tài khoản. Không xóa hoặc ghi đè question.db.

## Các ca hồi quy được bổ sung

- test_text_protocol: vòng đời phòng, UI thật thi/luyện tập, tiếng Việt, nhiều lệnh gộp một lần gửi, tự chấm phòng, điểm luyện tập chính xác.
- test_sessions_results_restart: chặn login trùng, giải phóng phiên khi đóng AWAIT, khôi phục chính xác từng lựa chọn, đối chiếu toàn bộ trường đề với SQLite để bảo đảm không có trường correct, hash PBKDF2, nhiều thành viên, bảng điểm theo điểm, dữ liệu sau restart và tương thích tài khoản admin cũ.
- test_quoting_escape_and_validation: khoảng trắng, tiếng Việt, dấu ngoặc kép, backslash được round-trip; chuỗi thiếu ngoặc/escape sai nhận 400; dữ liệu không hợp lệ, sai mật khẩu, không đủ câu, phòng chưa có người, tự chấm luyện tập.
- test_activity_log_file: nhiều client ghi log, dữ liệu log còn sau restart, không chứa mật khẩu và vẫn lưu bảng logs.
- test_client_messages_and_default_port: server và client không truyền tham số dùng cổng 5500; menu, lỗi, xác nhận tạo phòng, bảng phòng, bảng điểm và kết quả luyện tập hiển thị tiếng Anh; không in chuỗi phản hồi nội bộ; cột tên phòng tiếng Việt được căn với tiêu đề.
- test_fifty_question_bank_and_upgrade: ngân hàng đủ 50 câu không trùng; nhận đề 50 câu và chấm 50/50; luyện tập 50 câu; nâng đúng bộ mẫu 20 câu lên 50 mà giữ ID, tài khoản và tham chiếu bài thi; restart không thêm trùng; ngân hàng tự chỉnh được giữ nguyên.
- test_practice_wait_then_expire: hủy nộp vẫn ở trong bài, lấy điểm tự chấm trước khi về menu.
- test_practice_select_and_change_answers: chọn câu không theo thứ tự, đổi đáp án sai sang đúng, kiểm tra lựa chọn hiện tại, dữ liệu không hợp lệ, Enter giữ lựa chọn, làm mới và hủy nộp; xác minh điểm và lựa chọn cuối cùng trong SQLite; chặn sửa sau nộp.

Đây là kiểm thử tích hợp trên socket thật. Không suy ra chất lượng từ số dòng test; các kiểm tra so sánh trực tiếp dữ liệu và trạng thái kỳ vọng.
