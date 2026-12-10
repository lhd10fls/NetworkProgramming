# Đặc tả giao thức ứng dụng thi trắc nghiệm trực tuyến

Tài liệu mô tả giao thức đang được cài đặt trong `net.c`, `server.c` và `client.c`: cấu trúc thông điệp, điều kiện thực hiện lệnh, dữ liệu phản hồi, mã lỗi và toàn bộ luồng thi/luyện tập. Hướng dẫn biên dịch, chạy chương trình và ghi log nằm trong [README.md](README.md).

## 1. Phạm vi và mô hình giao tiếp

Đây là **giao thức tầng ứng dụng do project thiết kế, chạy trên TCP/IPv4**. TCP cung cấp luồng byte có thứ tự; ứng dụng dùng dòng văn bản để xác định ranh giới và ý nghĩa thông điệp. Giao thức hỗ trợ đăng ký, đăng nhập, thi theo phòng và luyện tập cá nhân.

| Thành phần | Trách nhiệm |
|---|---|
| Client | Nhận thao tác người dùng; gửi request; nhận response/sự kiện và hiển thị |
| Server | Xác thực, kiểm tra quyền và trạng thái, chọn đề, quyết định thời hạn, lưu đáp án và chấm điểm |
| SQLite phía server | Lưu tài khoản, ngân hàng câu hỏi, phòng, bài làm và kết quả |

Hai chế độ dùng chung các hành động `CREATE`, `QUESTIONS`, `ANSWER`, `SUBMIT`, `STATUS`. Phạm vi `ROOM` hoặc `PRACTICE` xác định lượt làm bài và quy tắc áp dụng. Dùng chung ngân hàng không có nghĩa dùng chung lựa chọn hoặc kết quả giữa các lượt làm.

### 1.1. Phân biệt dữ liệu mạng, dữ liệu nội bộ và giao diện

| Lớp | Ví dụ khi không tìm thấy phòng qua JOIN |
|---|---|
| Thông điệp server gửi trên mạng | `404 ROOM_NOT_FOUND\r\n` |
| Chuỗi nội bộ sau khi client giải mã | `ERR\|ROOM_NOT_FOUND` |
| Nội dung client hiển thị | `Notice: The room is not found.` |

Chỉ dòng thứ nhất là định dạng giao thức trên socket. Dấu `|` dùng nội bộ để tách trường; câu tiếng Anh là cách client trình bày cho người dùng, không phải một trường bổ sung của response.

## 2. Kết nối, mã hóa và đóng khung

| Thuộc tính | Quy định hiện tại |
|---|---|
| Vận chuyển | TCP/IPv4, kết nối được giữ qua nhiều request |
| Cổng mặc định | `5500`; có thể chỉ định cổng khác khi chạy |
| Mã hóa nội dung | UTF-8; giới hạn độ dài tính theo byte |
| Kết thúc thông điệp | CRLF: hai byte `0D 0A` |
| Giới hạn bộ nhận | Tối đa 65.536 byte nội dung trước CRLF |
| Định danh phiên | Phiên đăng nhập gắn với socket; không có token trong mỗi request |
| Registry kết nối server | Tối đa 256 kết nối được theo dõi trong một tiến trình; vượt giới hạn bị đóng, không có mã lỗi riêng |

Trong các khối ví dụ, ký hiệu `\r\n` biểu diễn hai byte CRLF thực tế, không phải bốn ký tự được gõ lên mạng. Các nhãn `C:`, `S:`, `C_OWNER:` và `C_STUDENT:` chỉ xác định bên gửi trong tài liệu, không thuộc thông điệp.

### 2.1. Ranh giới thông điệp

- Một request, response hoặc sự kiện là **một dòng CRLF**. Một response nhiều bản ghi vẫn chỉ có một CRLF cuối cùng.
- Một lần gửi có thể bị chia thành nhiều phần khi nhận. `recv_frame()` đọc tiếp đến CRLF rồi mới giải mã thông điệp.
- Nhiều dòng trong một lần gửi được đọc thành nhiều thông điệp riêng, không ghép thành một yêu cầu.
- Thiếu CRLF làm bộ nhận tiếp tục chờ; chưa có timeout nhận tổng quát.
- Dòng vượt giới hạn, chứa byte NUL, LF đơn hoặc CR không đi cùng LF khiến kết nối bị đóng; không bảo đảm có response lỗi.
- Bộ gửi cũng có giới hạn bộ đệm; ngoặc kép và escape làm tăng kích thước. Không suy ra rằng mọi chuỗi nội bộ dài 65.536 byte đều mã hóa và gửi được. Nếu tạo/gửi khung thất bại, kết nối có thể đóng.

### 2.2. Thứ tự request, response và sự kiện

Client chuẩn gửi một request và chờ response chính trước khi gửi request tiếp theo. Server xử lý các request trên cùng kết nối lần lượt; các client khác nhau có luồng xử lý riêng. Giao thức không có request ID, nên client chuẩn không ghép nhiều yêu cầu đang chờ bằng ID.

Sự kiện `210` có thể xuất hiện trước hoặc sau response chính. Client phải nhận diện sự kiện riêng; nhận `210` không hoàn tất request đang chờ. Không có bảo đảm thứ tự phản hồi giữa hai kết nối TCP khác nhau.

## 3. Cú pháp và từ điển dữ liệu

### 3.1. Cấu trúc chung

```text
Request:  ACTION [SCOPE] [PARAMETERS...]\r\n
Response: CODE [DATA...]\r\n
Error:    ERROR_CODE REASON\r\n
Event:    210 room_name correct total\r\n
```

Các tiền tố `Request:`, `Response:`, `Error:`, `Event:`, dấu ngoặc vuông và dấu ba chấm là ký hiệu mô tả, không gửi thật. Tên lệnh/phạm vi dùng chữ HOA. `LIST ROOMS` hỏi danh sách phòng; `ROOM` trong các lệnh khác chỉ một phòng cụ thể.

Các mã ba chữ số là quy ước của ứng dụng, **không phải đang sử dụng HTTP**. Trong tài liệu, tên tham số như `room_name` là vị trí cần điền giá trị, không phải từ khóa phải gửi nguyên văn.

### 3.2. Tách trường, ngoặc kép và escape

- Dùng một dấu cách ASCII giữa các trường; không dùng TAB, dấu cách thừa cuối dòng hoặc nhiều dấu cách để căn cột trong thông điệp.
- Tham số đơn giản có thể không có ngoặc kép. Chuỗi có dấu cách phải đặt trong ngoặc kép; chuỗi rỗng biểu diễn bằng `""`.
- Trong dữ liệu, `\"` biểu diễn dấu ngoặc kép và `\\` biểu diễn backslash.
- Client chuẩn đặt tham số trong ngoặc kép khi mã hóa. Server đặt các trường dữ liệu trong ngoặc kép; mã số, lý do lỗi và từ khóa cấu trúc `ROW` không có ngoặc kép.
- Tham số request phải nằm trên một dòng, không chứa `|`, CR, LF hoặc ký tự điều khiển. `"ROW"` có ngoặc kép có thể là dữ liệu; `ROW` không có ngoặc kép là từ khóa cấu trúc dành cho response nhiều bản ghi, không dùng thay tham số request.

```text
JOIN ROOM PhongA\r\n
JOIN ROOM "PhongA"\r\n
JOIN ROOM "Phong hoc 1"\r\n
JOIN ROOM "Phong \"A\""\r\n
```

Hai dòng đầu tương đương. Dòng cuối tham chiếu tên phòng `Phong "A"`. Không cho phép trường rỗng khi đăng ký tên/mật khẩu hoặc tạo tên phòng; chuỗi rỗng trong đề được dùng cho lựa chọn chưa lưu. Hành vi decoder với đầu vào ngoài quy ước được ghi riêng ở mục 12.

### 3.3. Các trường dữ liệu

| Trường | Ý nghĩa và giới hạn |
|---|---|
| `username` | Tên tài khoản khi đăng ký: 1–32 byte UTF-8, duy nhất trong database |
| `password` | Mật khẩu khi đăng ký: 1–128 byte; client áp dụng cùng giới hạn khi nhập đăng nhập |
| `room_name` | Tên phòng khi tạo: 1–48 byte UTF-8, duy nhất trong database |
| `owner` | Username của người tạo phòng |
| `state` | Trạng thái phòng: `WAITING`, `RUNNING`, `FINISHED` |
| `practice_id` | ID lượt luyện tập do server cấp; tham số gửi lên phải trong khoảng 1–1.000.000.000 |
| `count` | Số câu yêu cầu: số nguyên 1–50, không vượt số câu có trong ngân hàng |
| `duration` | Thời lượng làm bài: số nguyên 10–86.400 giây |
| `end_at` | Unix timestamp theo giây của hạn cuối; không phải số giây còn lại |
| `pos` | Vị trí câu trong đề, bắt đầu từ 1; phải thuộc bài và không vượt 50; không phải ID câu trong ngân hàng |
| `text` | Nội dung câu hỏi |
| `option_a` … `option_d` | Nội dung bốn phương án, tương ứng nhãn A, B, C, D |
| `choice` | Nhãn người thi gửi: một ký tự `A`, `B`, `C` hoặc `D` |
| `selected` | Nhãn lựa chọn đã lưu của người hỏi hoặc `""` nếu chưa trả lời |
| `correct` | Số câu đúng trong response điểm; không phải ký tự đáp án đúng |
| `total` | Tổng số câu trong bài; điểm không tự quy đổi sang thang 10 |
| `automatic` | `0`: nộp sớm; `1`: server tự nộp khi hết giờ |

Các giá trị số được biểu diễn bằng văn bản thập phân, thường có ngoặc kép trong response. Lệnh trên socket nhận lựa chọn chữ HOA; client chuyển lựa chọn chữ thường thành chữ HOA trước khi gửi.

Tên tài khoản/phòng phân biệt hoa và thường theo so sánh SQLite mặc định. Không tự cắt khoảng trắng trong tên hoặc chuẩn hóa Unicode; hai cách biểu diễn Unicode khác nhau có thể được coi là khác tên. Một ký tự tiếng Việt có thể chiếm nhiều byte.

Ngân hàng mẫu có 50 câu. Một lượt làm không lặp câu để bù số lượng; ngân hàng tùy chỉnh thiếu câu gây `409 NOT_ENOUGH_QUESTIONS`. Khâu xử lý request giới hạn 16 trường nội bộ sau giải mã, tính cả ACTION và SCOPE.

## 4. Phiên đăng nhập, quyền và trạng thái

### 4.1. Vòng đời phiên

```text
Kết nối TCP → Chưa đăng nhập
Chưa đăng nhập + REGISTER thành công → Vẫn chưa đăng nhập
Chưa đăng nhập + LOGIN thành công → Đã đăng nhập
Đã đăng nhập + LOGOUT thành công → Chưa đăng nhập, TCP vẫn mở
Đóng/mất socket → Phiên được giải phóng khi server phát hiện
```

Những tên tình trạng trên dùng để giải thích, không phải trường trạng thái tài khoản được gửi trên mạng. Server lấy danh tính từ phiên của kết nối, không nhận user_id tự khai trong các lệnh làm bài. Mỗi tài khoản có tối đa một phiên đang hoạt động trên **một tiến trình server**.

REGISTER và LOGIN chỉ dùng khi kết nối chưa xác thực. LOGOUT cùng toàn bộ lệnh nghiệp vụ yêu cầu đăng nhập. Tài khoản được lưu lâu dài; phiên nằm trong bộ nhớ. Khởi động lại server làm mất phiên, nhưng không xóa dữ liệu SQLite.

### 4.2. Quyền truy cập

Mọi tài khoản có cùng quyền cơ bản. Quyền được xác định theo quan hệ sở hữu/thành viên, không theo vai trò admin.

| Hành động | Quyền cần có |
|---|---|
| CREATE ROOM, CREATE PRACTICE, LIST ROOMS | Tài khoản đã đăng nhập |
| JOIN ROOM | Đã đăng nhập và đáp ứng điều kiện tham gia phòng |
| START ROOM | Người tạo phòng |
| AWAIT/QUESTIONS/ANSWER/SUBMIT/STATUS ROOM | Thành viên đã JOIN phòng |
| RESULTS ROOM | Chủ phòng hoặc thành viên |
| QUESTIONS/ANSWER/SUBMIT/STATUS PRACTICE | Người sở hữu lượt luyện tập |

Chủ phòng không tự động là thí sinh; phải JOIN nếu muốn có tư cách thành viên. Một thành viên không phải chủ phòng vẫn bị từ chối START. Người ngắt kết nối vẫn giữ bản ghi thành viên; giới hạn 32 tính theo số tài khoản đã ghi danh, không chỉ số người đang online.

### 4.3. Trạng thái phòng và tình trạng bài cá nhân

| Trạng thái phòng | Khi có trạng thái | Hành vi chính |
|---|---|---|
| WAITING | CREATE ROOM thành công | Cho JOIN; chưa tính giờ; chủ phòng có thể START khi đã có thành viên |
| RUNNING | START ROOM thành công | Thành viên lấy đề, lưu/đổi đáp án và nộp nếu còn hạn, chưa nộp |
| FINISHED | Mọi thành viên có kết quả hoặc server xử lý hết hạn | Không nhận đáp án mới; cho người có quyền xem bảng điểm |

```text
CREATE ROOM → WAITING → START ROOM → RUNNING → FINISHED
                                               ↑
                          Tất cả đã nộp hoặc hết thời gian
```

Một người đã nộp có điểm và không được sửa đáp án, nhưng phòng có thể vẫn RUNNING vì người khác chưa nộp. `AWAIT` là hành động chờ, không phải trạng thái; `WAITING` là trạng thái.

Luyện tập không có phòng WAITING: tạo bài là bắt đầu tính giờ. Bài chưa có điểm được STATUS báo RUNNING; bài đã chấm được trả điểm `133`. Không có mã trạng thái luyện tập FINISHED riêng trên socket.

## 5. Request: danh mục và điều kiện xử lý

Các bảng dưới liệt kê toàn bộ request hiện có. Mã thành công được giải thích ở mục 6; lỗi được tách riêng ở mục 8. Các dữ liệu trả về trong bảng là ký hiệu trường, chưa thêm ngoặc kép của thông điệp thực tế.

### 5.1. Tài khoản

| Request | Server thực hiện | Thành công |
|---|---|---|
| `REGISTER username password` | Kiểm tra, băm mật khẩu bằng PBKDF2 và lưu tài khoản; không tự đăng nhập | `110` |
| `LOGIN username password` | Xác minh mật khẩu, kiểm tra phiên trùng và xác thực kết nối | `111` |
| `LOGOUT` | Giải phóng phiên trên kết nối; không xóa tài khoản hay đóng TCP | `112` |

### 5.2. Phòng thi

| Request | Điều kiện và tác dụng | Thành công |
|---|---|---|
| `CREATE ROOM room_name count duration` | Tên chưa tồn tại, đủ câu; tạo phòng WAITING và cố định bộ đề; chưa tính giờ | `120` |
| `LIST ROOMS` | Lấy tối đa 100 phòng mới nhất; không phải danh sách thành viên hay bài luyện tập | `121` và bản ghi phòng |
| `JOIN ROOM room_name` | Chỉ khi WAITING; thêm thành viên nếu chưa có và chưa đủ 32 người. Thành viên cũ JOIN lại vẫn thành công khi phòng còn WAITING | `122` |
| `START ROOM room_name` | Chủ phòng; có ít nhất một người đã JOIN; phòng WAITING. Đặt thời gian và chuyển RUNNING | `123` |
| `AWAIT ROOM room_name` | Thành viên; giữ chờ khi WAITING khoảng tối đa 30 giây; khi thay đổi thì trả kết quả tương ứng | `124`, `125` hoặc `130` |
| `QUESTIONS ROOM room_name` | Thành viên; trả trạng thái/đề ngay, không giữ chờ. RUNNING trả toàn bộ đề | `124`, `125` hoặc `130` |
| `ANSWER ROOM room_name pos choice` | Thành viên, phòng RUNNING, còn hạn và chưa nộp; thêm hoặc thay lựa chọn | `126` |
| `SUBMIT ROOM room_name` | Thành viên; trả điểm cũ nếu đã chấm, hoặc chấm sớm khi bài còn mở | `127 correct total` |
| `STATUS ROOM room_name` | Thành viên; có điểm thì trả điểm; chưa có điểm thì trả trạng thái và hạn giờ | `127 correct total` hoặc `128 state end_at` |
| `RESULTS ROOM room_name` | Chủ phòng/thành viên; chỉ khi FINISHED. Trả bảng điểm, sắp số đúng giảm dần rồi username | `129` và bản ghi kết quả |

START chỉ xác nhận bắt đầu cho chủ phòng; đề không nằm trong response `123`. Người thi nhận đề qua AWAIT hoặc QUESTIONS. SUBMIT không gửi lại toàn bộ đáp án: server chấm các lựa chọn đã lưu từ ANSWER.

### 5.3. Luyện tập cá nhân

| Request | Điều kiện và tác dụng | Thành công |
|---|---|---|
| `CREATE PRACTICE count duration` | Đủ câu; tạo lượt cá nhân, cố định bộ câu và bắt đầu tính giờ ngay | `131 practice_id end_at count` |
| `QUESTIONS PRACTICE practice_id pos` | Chủ bài, còn hạn và chưa chấm; lấy một câu | `132 pos text option_a option_b option_c option_d` |
| `ANSWER PRACTICE practice_id pos choice` | Chủ bài, còn hạn và chưa chấm; thêm hoặc thay lựa chọn | `126` |
| `SUBMIT PRACTICE practice_id` | Chủ bài; chấm sớm hoặc trả điểm đã lưu | `133 correct total` |
| `STATUS PRACTICE practice_id` | Chủ bài; có điểm thì trả điểm, chưa có điểm thì trả RUNNING và hạn giờ | `133 correct total` hoặc `134 RUNNING end_at` |

Không có JOIN, START hoặc AWAIT cho PRACTICE. ID xác định một lượt luyện tập, không phải ID câu hỏi. Một tài khoản có thể tạo nhiều lượt độc lập; server kiểm tra chủ sở hữu khi thao tác từng lượt.

## 6. Response thành công và bản ghi dữ liệu

### 6.1. Danh sách mã thành công

| Mã | Dữ liệu sau mã | Khi trả về |
|---|---|---|
| `110` | Không có | REGISTER thành công; chưa đăng nhập |
| `111` | Không có | LOGIN thành công; không có tham số vai trò |
| `112` | Không có | LOGOUT thành công |
| `120` | Không có | CREATE ROOM thành công, phòng WAITING |
| `121` | Không hoặc nhiều ROW phòng | LIST ROOMS; danh sách rỗng chỉ gửi `121` |
| `122` | Không có | JOIN thành công hoặc xác nhận lại thành viên khi WAITING |
| `123` | Không có | START thành công |
| `124` | Không có | Phòng vẫn WAITING; với AWAIT, client có thể gửi AWAIT mới |
| `125` | `room_name end_at count` và các ROW câu hỏi | AWAIT/QUESTIONS hỏi phòng RUNNING |
| `126` | Không có | ANSWER lưu lựa chọn thành công ở cả hai chế độ |
| `127` | `correct total` | SUBMIT/STATUS ROOM trả điểm cá nhân |
| `128` | `state end_at` | STATUS ROOM khi chưa có kết quả; chưa START thì `end_at` là `0` |
| `129` | Không hoặc nhiều ROW kết quả | RESULTS ROOM khi FINISHED |
| `130` | `correct total` | AWAIT/QUESTIONS hỏi phòng FINISHED và người hỏi có kết quả |
| `131` | `practice_id end_at count` | Tạo lượt luyện tập thành công |
| `132` | `pos text option_a option_b option_c option_d` | Lấy một câu luyện tập |
| `133` | `correct total` | SUBMIT/STATUS PRACTICE trả điểm |
| `134` | `RUNNING end_at` | STATUS PRACTICE khi chưa có điểm |

`127`, `130`, `133` cùng chứa số đúng/tổng câu nhưng thuộc ngữ cảnh khác nhau. `126` chỉ xác nhận lưu một lựa chọn, không có nghĩa đã nộp hoặc hoàn thành bài. STATUS ROOM có thể trả `127` trong khi phòng vẫn RUNNING nếu riêng người hỏi đã nộp.

### 6.2. Cấu trúc ROW

`ROW` không có ngoặc kép đánh dấu bắt đầu bản ghi trong response. Nhãn `"R"` hoặc `"Q"` sau ROW là trường dữ liệu. Ý nghĩa của nhãn R được xác định bởi mã response, không chỉ bởi chữ R.

| Response | Một bản ghi gồm các trường theo thứ tự |
|---|---|
| `121` | `ROW "R" room_name state count duration owner` |
| `125` | `ROW "Q" pos text option_a option_b option_c option_d selected` |
| `129` | `ROW "R" username correct total automatic` |

Response `125` có phần đầu cho cả đề, theo sau là các bản ghi câu; `count` cho biết số câu kỳ vọng, `pos` đi từ 1 theo thứ tự đề. LIST/RESULTS không có trường đếm riêng; hết dòng CRLF là hết response. Mỗi ROW chỉ đánh dấu bản ghi, không tạo một dòng TCP mới.

**Chỉ bản ghi Q của `125` có trường `selected`. Response `132` không có ROW, nhãn Q hay selected trên mạng.** Nếu selected là B thì đó là lựa chọn của người thi, không chứng minh B đúng. Cột đáp án đúng `questions.correct` không được đưa vào đề của cả hai chế độ.

### 6.3. Ví dụ response thực tế

Danh sách phòng:

```text
121 ROW "R" "PhongA" "WAITING" "2" "180" "owner"\r\n
```

Đề hai câu, người hỏi chưa trả lời câu nào:

```text
125 "PhongA" "1795000000" "2" ROW "Q" "1" "2 + 3 bằng bao nhiêu?" "4" "5" "6" "7" "" ROW "Q" "2" "10 - 4 bằng bao nhiêu?" "4" "5" "6" "7" ""\r\n
```

Điểm cá nhân và bảng điểm:

```text
127 "1" "2"\r\n
129 ROW "R" "alice" "1" "2" "0" ROW "R" "bob" "0" "2" "1"\r\n
```

Tạo luyện tập và lấy một câu:

```text
131 "15" "1795000000" "2"\r\n
132 "1" "2 + 3 bằng bao nhiêu?" "4" "5" "6" "7"\r\n
133 "1" "2"\r\n
```

Các timestamp, ID và bộ đề trong ví dụ chỉ minh họa, không phải giá trị cố định của một lần chạy. Lựa chọn câu được server cố định khi tạo lượt làm; các client trong cùng phòng nhận cùng bộ đề đó.

## 7. Sự kiện server gửi chủ động

| Mã | Dữ liệu | Khi phát sinh |
|---|---|---|
| `210` | `room_name correct total` | Server tự chấm thành viên chưa nộp khi phòng hết giờ và gửi tới kết nối đang hoạt động của người đó |

```text
210 "PhongA" "1" "2"\r\n
```

`receiver_thread()` xử lý `210` riêng rồi tiếp tục chờ response chính. Ví dụ thứ tự hợp lệ khi request tới sát lúc hết giờ:

```text
C: STATUS ROOM "PhongA"\r\n
S: 210 "PhongA" "1" "2"\r\n
S: 127 "1" "2"\r\n
```

`127` mới là response hoàn tất STATUS ở ví dụ này. Không bảo đảm mọi lần hết giờ đều có thứ tự trên. Giao thức không có ACK ứng dụng cho sự kiện và không cam kết phát lại sau ngắt kết nối. Điểm đã lưu được lấy bằng STATUS sau khi đăng nhập lại.

Luyện tập không phát `210` riêng. Server tự chấm và lưu, client dùng STATUS/SUBMIT PRACTICE để lấy `133`. Người đã nộp sớm không bị tự chấm lại để thay điểm.

## 8. Response lỗi

### 8.1. Nhóm mã lỗi

```text
ERROR_CODE REASON\r\n
```

| Mã | Nhóm lỗi |
|---|---|
| `400` | Sai cú pháp, tham số hoặc lệnh không được hỗ trợ |
| `401` | Chưa xác thực hoặc xác thực thất bại |
| `403` | Không có quyền thao tác đối tượng |
| `404` | Không tìm được đối tượng trong nhánh xử lý tương ứng |
| `409` | Xung đột hoặc không đáp ứng trạng thái/điều kiện nghiệp vụ |
| `500` | Thao tác xử lý phía server được kiểm tra và báo thất bại |

REASON phân biệt trường hợp cụ thể trong cùng nhóm. Ví dụ `409 ROOM_FULL` và `409 EXAM_CLOSED` không bị lẫn nếu client đọc toàn bộ response.

### 8.2. Danh sách lý do lỗi

| Response | Điều kiện trả về |
|---|---|
| `400 BAD_REQUEST` | Sai số trường, tham số không hợp lệ ở nhánh có kiểm tra, quoting không hợp lệ; REGISTER/LOGIN trên kết nối đã xác thực |
| `400 TOO_MANY_FIELDS` | Sau giải mã có quá 16 trường nội bộ, tính cả ACTION và SCOPE |
| `400 UNKNOWN_COMMAND` | Sau xác thực, không có lệnh tương ứng được bộ giải mã/dispatch nhận diện |
| `401 LOGIN_REQUIRED` | Yêu cầu nghiệp vụ trên kết nối chưa đăng nhập; lệnh không nhận diện trước xác thực cũng có thể nhận mã này |
| `401 CREDENTIALS` | Không có username hoặc mật khẩu không khớp |
| `403 FORBIDDEN` | START bởi người không phải chủ phòng, kể cả thành viên; RESULTS bởi người không phải chủ phòng/thành viên |
| `403 NOT_PARTICIPANT` | AWAIT/QUESTIONS/ANSWER/SUBMIT/STATUS ROOM bởi người chưa thuộc phòng; ANSWER/SUBMIT/STATUS cũng có thể dùng mã này nếu phòng không tồn tại |
| `404 ROOM_NOT_FOUND` | JOIN/START/AWAIT/QUESTIONS/RESULTS không tìm thấy phòng |
| `404 PRACTICE_NOT_FOUND` | SUBMIT/STATUS không tìm thấy bài luyện tập thuộc người gửi |
| `409 USER_EXISTS` | Đăng ký tên tài khoản đã tồn tại; xem giới hạn lỗi SQLite ở mục 12 |
| `409 ROOM_EXISTS` | Tạo tên phòng đã tồn tại; xem giới hạn lỗi SQLite ở mục 12 |
| `409 ALREADY_LOGGED_IN` | Tài khoản có phiên đang hoạt động trên kết nối khác |
| `409 NOT_ENOUGH_QUESTIONS` | count trong 1–50 nhưng ngân hàng không đủ câu cho CREATE |
| `409 ROOM_NOT_WAITING` | JOIN/START khi phòng đã RUNNING hoặc FINISHED |
| `409 ROOM_FULL` | JOIN phòng đã đủ 32 thành viên và người gửi chưa là thành viên |
| `409 NO_PARTICIPANTS` | Chủ phòng START khi chưa có ai JOIN |
| `409 NOT_RUNNING` | Nhánh bảo vệ khi tạo đề không tìm thấy phòng RUNNING; khó gặp trong luồng thông thường |
| `409 EXAM_CLOSED` | ANSWER khi chưa bắt đầu, hết giờ, đã nộp hoặc pos vượt số câu của đề; SUBMIT chưa có điểm khi bài không còn mở |
| `409 PRACTICE_CLOSED` | QUESTIONS/ANSWER không tìm được bài/câu còn mở thuộc người gửi: sai ID/chủ bài/vị trí, đã chấm hoặc hết giờ. SUBMIT có nhánh trả mã này tại ranh giới thời gian |
| `409 RESULT_NOT_READY` | AWAIT/QUESTIONS hỏi phòng FINISHED nhưng chưa có điểm cá nhân |
| `409 ROOM_NOT_FINISHED` | RESULTS khi phòng chưa FINISHED |
| `500 DB` | Thao tác SQLite được kiểm tra trong nhánh xử lý bị thất bại |
| `500 PASSWORD_HASH` | Không tạo được giá trị băm mật khẩu khi đăng ký |

### 8.3. Thứ tự kiểm tra và xử lý tiếp

Một request chỉ nhận lỗi của điều kiện thất bại được kiểm tra trước. Với START có cấu trúc hợp lệ: chưa đăng nhập → `401`; không có phòng → `404`; không phải chủ phòng → `403`; chưa có thành viên → `409 NO_PARTICIPANTS`; phòng không còn chờ → `409 ROOM_NOT_WAITING`.

Thông thường, response lỗi nghiệp vụ không đóng TCP: client có thể sửa yêu cầu rồi gửi lại. Không suy ra mọi lỗi đều có response; lỗi khung/kết nối có thể làm đóng socket như mục 2.

```text
C: JOIN ROOM "MissingRoom"\r\n
S: 404 ROOM_NOT_FOUND\r\n
C: CREATE ROOM "PhongA" 51 180\r\n
S: 400 BAD_REQUEST\r\n
```

Ví dụ giả định kết nối đã đăng nhập và MissingRoom không tồn tại. Với ngân hàng mẫu 50 câu, yêu cầu 30 câu hợp lệ; không dùng tình huống này làm ví dụ mặc định cho lỗi thiếu câu. Lỗi NOT_ENOUGH_QUESTIONS áp dụng khi ngân hàng thực tế có ít câu hơn count hợp lệ.

## 9. Thời gian, chấm điểm và gửi lại yêu cầu

### 9.1. Đồng hồ và thời hạn

- Phòng bắt đầu tính giờ khi server xử lý START thành công; luyện tập tính giờ khi CREATE PRACTICE thành công. Tạo phòng WAITING chưa tính giờ.
- `end_at` do server đặt theo đồng hồ server. Điều kiện nhận ANSWER/nộp sớm được xét khi server xử lý, không theo thời gian client tự khai hay thời điểm người dùng nhấn phím.
- Khi server kiểm tra thấy `now >= end_at`, bài không còn nhận lựa chọn mới. Một request đã gửi trước hạn nhưng chỉ được xử lý sau hạn vẫn có thể bị từ chối.
- Client tính số giây hiển thị bằng `end_at - time(NULL)` của máy client; đồng hồ hai máy lệch có thể làm hiển thị lệch. Quyết định nghiệp vụ vẫn thuộc server.
- Server kiểm tra hết hạn trước khi xử lý request và bằng luồng monitor khoảng mỗi 200 ms. Lập lịch/chờ khóa có thể làm chấm hoặc thông báo muộn hơn hạn; không cam kết chính xác từng mili giây.
- Thời gian nhận đề và thao tác chọn câu nằm trong thời lượng làm bài. Tắt server không tạm dừng đồng hồ; bài quá hạn được xử lý khi server chạy lại với cùng database.

### 9.2. Chấm và kết thúc

Mỗi câu đúng được tính một đơn vị bằng cách đối chiếu lựa chọn đã lưu với đáp án đúng trong ngân hàng. Câu chưa trả lời không được tính đúng. Điểm là `correct/total`.

Nộp sớm lưu kết quả và khóa việc sửa đáp án của riêng người nộp. Phòng kết thúc khi mọi thành viên có kết quả hoặc đến hạn và server xử lý tự chấm người còn lại. Chỉ khi FINISHED mới xem được bảng điểm chung; người nộp sớm vẫn lấy được điểm cá nhân khi phòng còn RUNNING.

### 9.3. Hành vi khi gửi lại

| Request gửi lại | Hành vi hiện tại |
|---|---|
| REGISTER cùng username trên kết nối chưa đăng nhập | USER_EXISTS; không tạo tài khoản trùng |
| CREATE ROOM cùng room_name | ROOM_EXISTS; không tạo phòng trùng |
| CREATE PRACTICE | Tạo lượt mới; không có khóa chống tạo trùng khi retry |
| JOIN cùng phòng | Không thêm trùng; chỉ trả thành công khi phòng còn WAITING |
| START đã thành công | Không khởi động lại; ROOM_NOT_WAITING |
| ANSWER cùng pos | Thay lựa chọn khi bài còn mở và chưa nộp |
| SUBMIT đã có kết quả | Trả điểm đã lưu, không chấm lại để tạo điểm mới |
| AWAIT sau 124 | Một lượt chờ mới, không thêm thành viên |

Mất response không chứng minh thao tác chưa thực hiện. Client không được tự động gửi lại mọi lệnh theo cùng một cách, đặc biệt CREATE PRACTICE có thể tạo thêm lượt.

## 10. Luồng trao đổi thi theo phòng

### 10.1. Đăng nhập, tạo, tham gia và bắt đầu

Ví dụ gồm hai kết nối: chủ phòng owner và thí sinh alice. Giả định tên tài khoản/phòng chưa tồn tại. Mỗi dòng có nhãn bên gửi là một thông điệp riêng.

```text
C_OWNER: REGISTER owner pw123\r\n
S: 110\r\n
C_OWNER: LOGIN owner pw123\r\n
S: 111\r\n
C_OWNER: CREATE ROOM "PhongA" 2 180\r\n
S: 120\r\n
C_OWNER: LIST ROOMS\r\n
S: 121 ROW "R" "PhongA" "WAITING" "2" "180" "owner"\r\n
C_STUDENT: REGISTER alice pw456\r\n
S: 110\r\n
C_STUDENT: LOGIN alice pw456\r\n
S: 111\r\n
C_STUDENT: JOIN ROOM "PhongA"\r\n
S: 122\r\n
C_STUDENT: AWAIT ROOM "PhongA"\r\n
C_OWNER: START ROOM "PhongA"\r\n
S: 123\r\n
S: 125 "PhongA" "1795000000" "2" ROW "Q" "1" "2 + 3 bằng bao nhiêu?" "4" "5" "6" "7" "" ROW "Q" "2" "10 - 4 bằng bao nhiêu?" "4" "5" "6" "7" ""\r\n
```

`123` trả trên kết nối chủ phòng; `125` trả trên kết nối thí sinh để hoàn tất AWAIT. Timestamp và bộ câu là minh họa. Nếu chưa START sau một lượt chờ khoảng 30 giây, AWAIT trả `124`; client gửi lại AWAIT. QUESTIONS trả `124` ngay nếu phòng còn WAITING.

### 10.2. Đổi đáp án, nộp sớm và xem điểm

Tiếp ví dụ trên, alice đổi câu 1 từ A sang B và bỏ trống câu 2:

```text
C_STUDENT: ANSWER ROOM "PhongA" 1 A\r\n
S: 126\r\n
C_STUDENT: ANSWER ROOM "PhongA" 1 B\r\n
S: 126\r\n
C_STUDENT: SUBMIT ROOM "PhongA"\r\n
S: 127 "1" "2"\r\n
C_OWNER: RESULTS ROOM "PhongA"\r\n
S: 129 ROW "R" "alice" "1" "2" "0"\r\n
```

Vì ví dụ chỉ có một thành viên và người đó đã nộp, phòng chuyển FINISHED. Nếu còn thành viên chưa nộp, RESULTS nhận `409 ROOM_NOT_FINISHED` cho đến khi phòng kết thúc. Client hiện kết quả cá nhân rồi về menu; không gửi điểm do client tự tính lên server.

### 10.3. Hết giờ, ngắt kết nối và lấy lại dữ liệu

Nếu alice chưa nộp, server tự chấm đáp án đã lưu lúc hết hạn và gửi `210` nếu kết nối của alice còn hoạt động. Kết quả tự nộp có `automatic=1` trong bảng điểm. Mất kết nối không xóa lựa chọn hoặc điểm.

Sau khi phiên cũ được giải phóng, người dùng có thể LOGIN lại rồi dùng QUESTIONS ROOM để lấy lại đề còn chạy hoặc STATUS ROOM để lấy điểm. AWAIT/QUESTIONS hỏi phòng FINISHED trả `130` nếu có điểm. Menu hiện chưa có mục khôi phục bài đang chạy riêng; hỗ trợ của protocol không đồng nghĩa mọi thao tác đều có nút tương ứng trong UI.

## 11. Luồng trao đổi luyện tập cá nhân

### 11.1. Tạo bài, lấy câu và nộp

Giả định kết nối đã đăng nhập; ID, hạn giờ và câu hỏi là ví dụ:

```text
C: CREATE PRACTICE 1 180\r\n
S: 131 "15" "1795000000" "1"\r\n
C: QUESTIONS PRACTICE 15 1\r\n
S: 132 "1" "2 + 3 bằng bao nhiêu?" "4" "5" "6" "7"\r\n
C: ANSWER PRACTICE 15 1 B\r\n
S: 126\r\n
C: ANSWER PRACTICE 15 1 A\r\n
S: 126\r\n
C: ANSWER PRACTICE 15 1 B\r\n
S: 126\r\n
C: SUBMIT PRACTICE 15\r\n
S: 133 "1" "1"\r\n
```

Client lấy các câu bằng QUESTIONS theo từng pos ngay sau khi tạo bài, lưu nội dung vào bộ nhớ và hiển thị đề cùng danh sách lựa chọn đã lưu trong phiên hiện tại. Trên mạng, mỗi response 132 vẫn chỉ mang một câu; không thêm lệnh lấy toàn bộ đề luyện tập.

Người dùng có thể chọn bất kỳ số câu từ 1 đến count, nhập A/B/C/D, rồi chọn lại câu đó để đổi đáp án trước khi chấm/hết hạn. Trong ví dụ, câu 1 lần lượt được lưu B, đổi sang A rồi trở lại B; SUBMIT chấm lựa chọn cuối cùng đã được server xác nhận. ANSWER thêm hoặc cập nhật cùng cặp practice_id/pos, không tạo nhiều lựa chọn cho một câu.

Client chỉ cập nhật lựa chọn hiển thị sau khi nhận 126. Response 132 không có selected: màn hình dùng các lựa chọn đã được xác nhận và giữ trong bộ nhớ của phiên làm bài đang mở, không lấy chúng từ 132. Chọn r kiểm tra lại trạng thái, không tải lại lựa chọn từ server. Enter trống tại lời nhắc đáp án giữ nguyên lựa chọn hiện tại; câu chưa từng trả lời vẫn để trống và không gửi ANSWER.

### 11.2. Chưa nộp và hết giờ

```text
C: STATUS PRACTICE 15\r\n
S: 134 "RUNNING" "1795000000"\r\n
```

Sau khi hết hạn và server đã chấm:

```text
C: STATUS PRACTICE 15\r\n
S: 133 "1" "1"\r\n
```

Hai ví dụ trên mô tả nhánh chưa SUBMIT, độc lập với bước nộp ở mục 11.1. Luyện tập không có bảng điểm nhiều người hoặc sự kiện 210 riêng.

Màn hình luyện tập dùng cùng cách thao tác với bài thi: chọn số câu để trả lời/đổi đáp án, r để kiểm tra trạng thái và s để yêu cầu nộp. Sau s, client hỏi `Submit now? Answers cannot be changed after submission (y/n):`. Chọn y gửi SUBMIT; chọn n hủy yêu cầu nộp và quay về danh sách câu trong bài, không về menu chính. Nhập xác nhận không hợp lệ không gửi SUBMIT; người dùng được nhắc nhập y/n rồi trở lại danh sách câu.

Client kiểm tra STATUS trước các lượt thao tác; nếu đã có điểm, hiển thị `PRACTICE RESULT`, số câu đúng/tổng câu và xác nhận đã lưu rồi về menu. Khi lời nhắc hết hạn, client kiểm tra STATUS để lấy điểm tự chấm. Nếu ANSWER/SUBMIT gặp PRACTICE_CLOSED ngay ranh giới thời gian, client hỏi lại STATUS. Khi kết nối lỗi hoặc dữ liệu không đọc được, client có thể thoát luồng và báo lỗi thay vì có điểm. Giới hạn nhập dở dòng ở mục 12.3 vẫn áp dụng.

## 12. Đối chiếu code và giới hạn triển khai

### 12.1. Các hàm liên quan

| File / hàm | Trách nhiệm |
|---|---|
| `net.c`: encode, decode | Chuyển giữa thông điệp văn bản và chuỗi trường nội bộ; ánh xạ lệnh/mã |
| `net.c`: send_all, send_frame, recv_frame | Gửi đủ dữ liệu, thêm/đọc CRLF, kiểm tra giới hạn khung |
| `server.c`: client_thread, dispatch | Nhận request, tách trường, điều phối và kiểm tra điều kiện |
| `server.c`: owner, member | Kiểm tra chủ phòng và thành viên |
| `server.c`: exam_payload | Tạo đề phòng, kèm lựa chọn của người hỏi, không gửi đáp án đúng |
| `server.c`: room_score, submit_user, finish_room_if_done | Chấm/lưu điểm và kết thúc sớm phòng khi đủ kết quả |
| `server.c`: monitor_thread, finish_expired, notify_auto_score | Xử lý hết hạn và gửi sự kiện điểm phòng |
| `client.c`: request, receiver_thread | Chờ response chính và tách sự kiện 210 |
| `client.c`: exam_menu, practice, show_response | Điều hướng thi/luyện tập và hiện thông báo tiếng Anh |

Tài khoản/câu hỏi/phòng/bài làm/điểm nằm trong SQLite phía server, mặc định `question.db`. Phiên hoạt động nằm trong registry bộ nhớ. Phòng dùng rooms, room_questions, enrollments, exam_answers, results; luyện tập dùng practices, practice_questions, practice_answers. Ngân hàng questions dùng chung, nhưng dữ liệu từng lượt tách biệt. Log hoạt động lưu trong bảng logs và `logs/server.log`; không ghi mật khẩu.

### 12.2. Giới hạn bộ phân tích và xử lý lỗi

Các quy tắc ở mục 3 là định dạng client hợp lệ cần gửi. Chúng không phải lời khẳng định decoder đã kiểm tra nghiêm ngặt mọi chuỗi tùy ý:

- Decoder hiện nhận thêm escape `\n` thành LF nội bộ; LF này chưa bị chặn đồng nhất ở mọi nhánh. Không dùng escape này trong request hợp lệ. ROW được nhận diện bởi decoder dùng chung cho hai hướng; không gửi từ khóa cấu trúc này thay dữ liệu request.
- UTF-8 chưa được xác minh hợp lệ và chưa chuẩn hóa Unicode. Giao diện/server có giới hạn trường khác nhau theo nhánh: đăng ký và tạo phòng kiểm tra bằng valid_field; LOGIN server chủ yếu kiểm tra số trường và xác thực, không áp dụng lại toàn bộ giới hạn nhập của client.
- Khung đọc được nhưng sai quoting/escape thường gây `400 BAD_REQUEST`; lỗi khung vật lý như CRLF sai hoặc quá dài có thể đóng kết nối mà không trả mã.
- Một số lỗi INSERT tài khoản/phòng bị gộp vào USER_EXISTS/ROOM_EXISTS; một số lỗi truy vấn không được phân biệt đầy đủ. Không coi mọi lỗi SQLite là `500 DB`, và không coi các hàm chấm điểm là có cơ chế khôi phục đầy đủ mọi sự cố database.

### 12.3. Giới hạn vận hành

- PBKDF2 kèm salt bảo vệ cách lưu mật khẩu, không mã hóa TCP và không che ký tự khi gõ. Chưa có TLS hoặc giới hạn thử đăng nhập sai.
- Khóa SQLite chung và thăm dò AWAIT giới hạn khả năng chịu tải. Registry phiên chỉ có hiệu lực trong một tiến trình; không đồng bộ phiên giữa nhiều server.
- AWAIT kiểm tra đóng kết nối để giải phóng phiên sớm, nhưng mất mạng không có tín hiệu đóng rõ ràng có thể chưa được phát hiện ngay; chưa có heartbeat/timeout nhận tổng quát.
- Client hiển thị và xử lý dữ liệu bằng bộ đệm hữu hạn. Với ngân hàng tự chuẩn bị, câu quá dài có thể bị cắt khi hiển thị hoặc làm đề vượt khung. Bộ 50 câu mẫu được kiểm thử trong giới hạn hiện tại.
- Protocol cho chủ phòng JOIN và START theo quyền tương ứng, nhưng UI JOIN chuyển ngay sang chờ đồng bộ. Chủ phòng đã JOIN từ menu không thể đồng thời chọn START trên chính màn hình đang chờ; demo thông thường dùng một client chủ phòng và các client thí sinh riêng.
- Hàm nhập có thời hạn ask_until vẫn có trường hợp chờ quá hạn nếu đã đọc một phần dòng nhưng chưa có ký tự xuống dòng. Server vẫn xét hạn và tự chấm; client có thể chậm lấy/hiển thị kết quả. Đây là giới hạn của UI, không thay đổi quyết định thời hạn phía server.
- Bộ kiểm thử TCP thật bao phủ phân mảnh/gộp dòng, quoting, quyền, phiên, lưu/thay đáp án, nộp sớm/tự chấm, lấy lại dữ liệu, ngân hàng 50 câu, log và luồng luyện tập. Kiểm thử đạt không chứng minh mọi đầu vào, tải lớn hoặc sự cố mạng đều được xử lý hoàn chỉnh.
