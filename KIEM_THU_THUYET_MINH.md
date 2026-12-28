# Kiểm thử thuyết minh và giao diện trong game

## Kết quả trên Windows

| Việc | Thay đổi và kết quả |
|---|---|
| 1. Phụ đề xuất hiện dần | So khớp phần trùng theo từ, giữ đuôi ngắn như “Đi!”. Qua 19 ca nhận chữ, chống lặp và chọn thời điểm OCR. |
| 2. OCR khi đang tạo giọng | Ảnh đã đổi không dùng chữ cũ để xác nhận ổn định. Trong lúc tổng hợp giọng, khoảng nghỉ trước lần OCR mới thay đổi từ 55 đến 110 ms theo thời gian xử lý. Qua 8 ảnh chữ Việt dựng trên nền tối. |
| 3. Giữ thứ tự thoại | Qua thử tải 32 câu, 1.000 lần chuyển đoạn âm thanh giữa hai luồng, dừng giữa câu và hủy kết quả cũ. Bộ đệm lưu tối đa 1 MiB mẫu âm thanh ngắn, phân biệt giọng, tốc độ và vị trí cuối câu. |
| 4. Tăng tốc | Giữ đầu và cuối tín hiệu, chia lại câu vượt giới hạn model. Ở 22.050 và 24.000 Hz với 8 tốc độ từ 0,5× đến 2,5×, số ca sai độ dài hoặc mẫu biên giảm từ 14/16 xuống 0/16. Tổng thời gian xử lý bộ tín hiệu giảm từ khoảng 782 ms xuống 88–92 ms trên PC. |
| 5. Giao diện | Thẻ khởi động 5 giây, QR mở từ menu, đóng và ẩn khi chỉnh vùng. Mô phỏng 64 trạng thái menu Việt/Anh. Không ghi lại thuộc tính khi trạng thái giữ nguyên. |
| 6. Câu đã lưu và chế độ | Lưu theo từng game, mở lại sau khi khởi động, xóa một game hoặc tất cả, giữ 8.192 câu mới nhất, bỏ câu nhận dạng sai. Bật tắt không làm mất chế độ đã chọn. |
| 6b. Phụ đề | Câu vừa một dòng giữ nguyên một dòng. Câu dài chia đều, ưu tiên ngắt ở dấu câu. Thử mọi tổ hợp 1–60 từ với 24 bề rộng: không mất chữ, không tràn dòng. |
| 6c. Menu TV | Mọi dòng trạng thái ở mọi chế độ dài tối đa 51 trên 62 ký tự cho phép. |
| 7. HUD | Kiểm tra 3.744 tổ hợp bố cục, vị trí, lề và cỡ chữ. Mô phỏng FPS 30/60/120, mất nguồn, dữ liệu cũ, đặt lại bộ đếm và xung đột khi lưu. |
| 8. Quạt | Mô phỏng mất cảm biến, lỗi lưu mục tiêu gốc, ghi và đọc lại, thử khôi phục và tắt overlay. Chưa đo tốc độ quạt trên máy thật. |

## Kết quả trên PS5 Fat/Slim, FW 10.20

Chạy ngày 28/12/2026 với game PPSA04021, ở chế độ Dịch và đọc.

| Việc | Kết quả |
|---|---|
| Cài từ đầu bằng gói Full | Xóa hết dữ liệu cũ rồi cài lại: AI, nhận chữ và 30 giọng sẵn sàng, không có lỗi trong nhật ký. |
| Nạp overlay và engine | Menu, trang điện thoại và engine đều trả lời. Nạp lần hai không tạo bản chồng. |
| Chế độ và cài đặt | Mọi chế độ được áp dụng và lưu lại. Tắt rồi bật giữ nguyên chế độ và âm lượng. |
| AI dịch trên máy | Câu thử mất 517 ms ở lần đầu và 143 ms ở lần sau. |
| Câu đã lưu | Xem và xóa hết 79 câu, gói có sẵn vẫn còn. |
| Mất mạng (mô phỏng) | Cổng 8386 và 8387 tự mở lại sau 0,3 giây. |
| Chơi 45 giây | 58–59 FPS, không câu nào bị bỏ vì quá tải, nhật ký không có lỗi. |

Chưa đo trong lần này: bấm menu liên tục trong game, PS5 Pro, HDR và quạt.

## Giao diện PSVietHoa

- Nguồn logo là `assets/psvh_mark.png`, thu nhỏ từ `PSVH_logo_ViceCity_chu_trang.png`. Chạy `python -I -X utf8 tools/build_psvh_brand.py` với Pillow để tạo lại biểu tượng, dữ liệu web và 52 mảng màu trên TV. Biên dịch lại overlay sau khi thay logo.
- `tests/test_view_main.cpp` kiểm tra giới hạn logo, thời gian hiển thị và chuyển động khi đảo hướng. Mô phỏng menu kiểm tra 64 trạng thái Việt và Anh. Không có thao tác ghi thuộc tính khi menu đứng yên.
- Kiểm tra trên máy thật bằng cách vào game, mở menu ngay lúc hiện thông báo, đổi tab liên tục bằng L2/R2 rồi đóng bằng ○. Kiểm tra HUD trở lại và nút bấm điều khiển được game. Trên điện thoại, thử mở `#tm`, đổi giọng, nghe thử rồi bấm Dừng. Chưa đo hiệu năng trên PS5.

## Đo giọng bằng model thật

Bản thử Windows dùng phần tổng hợp giọng C++ của dự án với ONNX Runtime CPU, 3 luồng. Mỗi giọng đọc ba câu ở 1×, 1,5× và 2,5×. Cả 270 lượt đều sinh tín hiệu hữu hạn, có âm lượng khác 0. Cả 90 cặp ở 2,5× đều ngắn hơn ở 1×. Phép đo tín hiệu chưa đánh giá được độ rõ của từng từ.

| Nhóm | Số giọng | Trung vị thời gian tạo câu “Mau lên, chúng ta phải đi ngay!” |
|---|---:|---:|
| Trà Đá | 11 | 25 ms |
| Kokoro | 2 | 88 ms |
| Piper | 6 | 172 ms |
| VieNeu | 11 | 425 ms |

Các số trên chỉ đo tổng hợp và xử lý âm thanh trên PC. Với câu “Đi!” ở 2,5×, một số giọng VieNeu cần thời gian tạo dài hơn thời gian phát. Khi hội thoại dồn dập, thử Trà Đá ở 125–150%, chờ chữ 60 ms và khoanh sát vùng phụ đề.

## Chạy lại kiểm thử

Từ thư mục gốc, dùng Python, Node.js và trình biên dịch C++20. Nếu máy Windows thiếu trình biên dịch, có thể cài riêng Zig vào `build/`.

```powershell
python -m pip install --target build/host-tools ziglang==0.14.1
python -I -X utf8 tests/run_local.py
python -I -X utf8 tests/run_local.py --ocr
```

Trang trên điện thoại được thử bằng trình duyệt thật với một PS5 giả lập. Cần Playwright và Edge hoặc Chrome:

```powershell
python -X utf8 tests/web_page_check.py
```

Lệnh cài đặt đầu tiên là tùy chọn. Bộ kiểm thử cơ bản chạy các chương trình C++ `tests/test_*_main.cpp`, kiểm tra cú pháp JavaScript và mô phỏng giao diện HUD trên Node.js. Tùy chọn `--ocr` cần NumPy, Pillow, SciPy, ONNX Runtime, phông Segoe UI và `det.ort`, `rec.ort` trong `release/thuyetminh/models/ocr/`. Phép đo 270 lượt giọng và quét mã QR là hai thử nghiệm riêng trên máy phát triển.

## Kiểm tra còn lại trên PS5 Fat, Slim và Pro

Lặp lại cùng cảnh game trên từng máy, ghi firmware, HDR/SDR, giọng, tốc độ và chế độ dịch.

- [ ] Thử từng bố cục HUD, bốn kiểu chữ FPS và sáu vị trí. Đổi game, bật/tắt HUD, đối chiếu nguồn FPS trên web với bộ đếm của game. Kiểm tra cấu hình sau khi nạp lại.
- [ ] Ghi nhiệt CPU, SoC và phần trăm quạt ở chế độ hệ thống. Thử ngưỡng CPU trong lúc chơi bình thường, tắt tùy chọn và xác nhận trạng thái hệ thống trở lại. Không che khe gió để tăng nhiệt.
- [ ] Vào game, kiểm tra thẻ 5 giây. Mở QR từ Tổng quan → Cài đặt bằng điện thoại, đóng bằng ○. Kiểm tra QR không che phần chỉnh vùng và phụ đề không nhấp nháy.
- [ ] Thử câu hiện từng chữ, hai dòng cuộn lên và một loạt 10 câu ngắn. Nghe lại ở 1×, 1,5×, 2,5× trên HDMI và tai nghe. Đánh dấu từ đầu, từ cuối, câu lặp hoặc bị thiếu.
- [ ] Dừng khi đang đọc, tắt thuyết minh, đổi game lúc đang dịch. Xác nhận không phát lại câu cũ sau khi chuyển hồ sơ.
- [ ] So sánh chế độ Game có sẵn tiếng Việt với Dịch và đọc. Quay đồng thời màn hình và âm thanh. Đo từ khung đầu đủ chữ đến âm đầu tiên trong ít nhất 20 câu, ghi trung vị và phân vị 95%.

Chỉ số **Chờ phát câu gần nhất** tính từ lúc đưa chữ vào hàng đợi giọng đến lúc nhận đoạn âm thanh đầu tiên để phát. Thời gian OCR, dịch và xuất âm thanh nằm ngoài chỉ số này. Hai hàng đợi dịch và đọc chứa tối đa 32 câu chờ mỗi hàng. Nếu quá tải kéo dài, câu mới có thể bị từ chối. Theo dõi **Số câu vượt hàng đợi** trên web.
