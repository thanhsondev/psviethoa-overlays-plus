# Các thay đổi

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
