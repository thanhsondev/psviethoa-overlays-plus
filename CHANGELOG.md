# Các thay đổi

## v1.0.0-beta.3

### Mới
- **Dịch cả menu của game** (tắt sẵn, bật trong mục Bản dịch): menu, đồ đạc và nhiệm vụ hiện tiếng Việt ngay tại chỗ, đúng hàng, đúng màu, cỡ và độ đậm chữ của game. Biểu tượng, nút bấm và tên game được giữ nguyên. Dùng được với mọi game tiếng Anh.
- Phụ đề kiểu **Như chữ của game**: thay đúng chỗ câu gốc, cùng màu, chữ có viền và không có khung đen.
- **Tự tìm chỗ phụ đề**: game chưa chỉnh khung đọc thì máy tự dò và dời khung tới đúng chỗ. Khung bạn tự kéo được giữ nguyên.
- Thêm 614 từ thường gặp trong menu game.
- **Chỉ đọc lời thoại**: tên nút, mục cài đặt và chữ trong menu không còn bị đọc thành tiếng.
- **Tự dừng khi có sự cố**: nếu PS5 tắt đột ngột trong những phút đầu chạy bản mới, lần nạp sau phần dịch ở trạng thái tắt thay vì lặp lại lỗi. Máy ghi sẵn báo cáo vào `/data/PSVIETHOA/bao-loi.txt` để bạn gửi kèm khi báo lỗi.
- **Kiểm tra tệp chép dở**: tệp bị đứt giữa chừng khi chép qua FTP được gọi đúng tên trên TV. Trước đây máy chỉ biết tệp có tồn tại hay không.
- Báo khi `psvh_overlay.elf` và thư mục `thuyetminh` không cùng bản, việc hay gặp lúc cập nhật.

### Thay đổi
- **Chọn giọng gọn trong một khung** ở đầu tab Thuyết minh trên trang web: chia theo nhóm, lọc nam nữ, tìm theo tên hoặc vùng miền, bấm ▷ để nghe thử, bấm vào thẻ để dùng. Trước đây danh sách nằm tận cuối trang.
- Giọng mặc định là **Hạt Dẻ (Piper)**, bắt đầu nói sau 0,3–1,5 giây khi chơi game. Giọng bạn đã chọn được giữ nguyên. Nhóm VieNeu được ghi rõ là giọng nặng, trễ 1–5 giây khi chơi game.

### Sửa lỗi
- **Có thể làm sập PS5 (kernel panic)** trên mọi firmware: hai luồng cùng truy cập bộ nhớ nhân qua một đường dùng chung, dữ liệu có thể ghi nhầm chỗ. Giờ mỗi lúc chỉ một luồng được dùng, và địa chỉ sai bị từ chối trước khi tới nhân.
- **Có câu phải chờ 5–7 giây mới dịch xong**: việc đọc chữ, dịch và nói giờ có thứ tự ưu tiên riêng, và tệp AI được giữ trong bộ nhớ khi game cần nhiều chỗ.
- **Một câu bị đọc lặp nhiều lần** khi game tạm dừng hoặc khi máy nhận sai một từ ngắn ("It's" thành "W's").
- Gợi ý nút bấm ở bên phải màn hình không còn bị dịch và đọc như lời thoại.
- Có thể tắt nhầm một tiến trình khác khi số tiến trình ghi từ lần bật máy trước được dùng lại.
- Phụ đề nằm ngang mép khung đọc bị nhận thành chữ vô nghĩa rồi dịch sai. Giờ khung tự nới cho tới khi thấy trọn câu.
- Câu dài gần hết chiều ngang màn hình bị đọc sai.
- Bản dịch đến muộn hiện chồng lên câu tiếp theo.
- Bản dịch hiện chồng lên chữ gốc khoảng một giây rồi mới có nền che. Giờ chữ và nền hiện cùng lúc.
- Một câu thoại bị đọc hai lần khi máy nhận sai một chữ cái, hoặc khi các câu trả lời hiện ngay cạnh phụ đề.
- Cỡ chữ lúc to lúc nhỏ: mọi câu phụ đề giờ cùng một cỡ, câu dài thì xuống dòng. Các hàng trong một menu cũng cùng cỡ; chỗ quá hẹp để đọc được thì giữ chữ gốc.
- Bản dịch menu nhấp nháy khi di chuyển khung chọn, và lệch sang phải ở menu canh giữa.
- Tắt AI ở game chưa có câu dịch sẵn thì không còn gì được dịch mà không báo. Giờ TV hiện thông báo.
- Phụ đề có nhiều câu bị dịch thiếu câu. Giờ máy dịch từng câu một; những câu như vậy đã lưu từ bản cũ sẽ được dịch lại.
- "New Game" không còn bị dịch thành "Chơi mới+".

### Cập nhật từ beta 1 hoặc beta 2
Khởi động lại PS5 và jailbreak lại, chép đè thư mục `thuyetminh` của gói Update vào `/data/`, rồi gửi `psvh_overlay.elf` mới. Hai phần phải cùng bản. Câu đã lưu, khung đọc và cài đặt được giữ nguyên.

### Chưa xác nhận
- Việc sập PS5 trên firmware 12.70 ([#1](https://github.com/thanhsondev/psviethoa-overlays-plus/issues/1)): bản này sửa một nguyên nhân tìm thấy trong mã nguồn, chưa được thử trên máy đó.
- Thời gian AI dịch khi game chiếm nhiều bộ nhớ: đã sửa nhưng chưa đo lại trong game tiếng Anh.

## v1.0.0-beta.2

### Mới
- **AI dịch Anh → Việt chạy trên PS5**, không cần mạng (OPUS-MT, khoảng 70 MB).
- **Một mục Chế độ** thay cho nhiều công tắc: Dịch và đọc, Chỉ phụ đề, Chỉ giọng đọc, Game có sẵn tiếng Việt, Tắt. Menu TV và điện thoại dùng chung.
- Menu trong game làm lại: có chuyển động, chữ dễ hiểu hơn, luôn có một dòng cho biết máy đang làm gì.
- Xem và **xóa câu AI đã lưu**, theo từng game hoặc tất cả.
- Thẻ thông báo khi đang nạp và khi đã sẵn sàng. Sau khi cập nhật, máy báo đang cài dữ liệu dịch mới.
- Âm lượng giọng đọc tới 300%, các giọng được cân cho to bằng nhau.
- Tắt hẳn bảng FPS. Thêm kiểu thanh mỏng nằm sát góc.
- Chỉnh khung đọc chữ ngay trên TV bằng tay cầm.

### Thay đổi
- Phụ đề mặc định có **nền đen kịt**. Câu vừa một dòng không còn bị xuống dòng, câu dài được chia đều và ngắt ở dấu câu.
- Trang trên điện thoại chỉ gửi mục vừa đổi, nên không ghi đè cài đặt vừa chỉnh bằng tay cầm.
- **Bỏ các dịch vụ dịch qua mạng** (Gemini, Groq và máy chủ tự chọn). Khóa API cũ trong `config.ini` không còn được dùng, bạn có thể tự xóa.

### Sửa lỗi
- Máy treo khi mở menu và khi mở menu trong lúc có phụ đề.
- Một câu bị đọc hoặc dịch lặp lại nhiều lần.
- Bật, tắt và cài đặt không được nhớ sau khi khởi động lại.
- Sau khi PS5 mất mạng hoặc nghỉ, trang điện thoại và nút bật tắt ngừng hoạt động cho tới khi nạp lại.
- Nạp ELF lần hai có thể đưa hai bản vào cùng lúc.

### Cập nhật từ beta 1
Dùng gói `Update`, chép đè thư mục `thuyetminh` vào `/data/`. Gói này có tệp AI dịch mà beta 1 chưa có. Khởi động lại PS5 trước khi gửi `psvh_overlay.elf` mới.

## v1.0.0-beta
Bản công khai đầu tiên.
