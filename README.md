<div align="center">

<img src="assets/psvh_logo.png" width="180" alt="PSVietHoa">

# PSVietHoa Overlays Plus

**Dịch và thuyết minh game sang tiếng Việt, chạy hoàn toàn trên PS5. Không cần mạng, không cần PC.**

[![Bản mới nhất](https://img.shields.io/github/v/release/thanhsondev/psviethoa-overlays-plus?include_prereleases&label=b%E1%BA%A3n%20m%E1%BB%9Bi&color=ff8fb4)](https://github.com/thanhsondev/psviethoa-overlays-plus/releases)
![Beta](https://img.shields.io/badge/tr%E1%BA%A1ng%20th%C3%A1i-beta-f5b84b)
![PS5](https://img.shields.io/badge/PS5-jailbreak-2d6cdf)
[![GPL-3.0](https://img.shields.io/badge/gi%E1%BA%A5y%20ph%C3%A9p-GPL--3.0-4cc38a)](LICENSE)

[Tải về](https://github.com/thanhsondev/psviethoa-overlays-plus/releases) ·
[Cài đặt](#cài-đặt) ·
[Cách dùng](#cách-dùng) ·
[Hỏi đáp](#hỏi-đáp) ·
[English](#english)

<img src="docs/images/subtitle.png" width="820" alt="Phụ đề tiếng Anh được thay bằng phụ đề tiếng Việt trên nền đen">

<sub>Ảnh mô phỏng cách phụ đề hiển thị.</sub>

</div>

## Phần mềm làm gì?

PS5 tự đọc phụ đề tiếng Anh trên màn hình, dịch sang tiếng Việt, hiện lại lên TV và đọc thành tiếng. Mọi bước đều diễn ra trong máy.

- **AI dịch ngay trên PS5.** Không tài khoản, không API key, không gửi dữ liệu ra ngoài. Rút dây mạng vẫn dịch được.
- **Câu đã dịch được lưu lại.** Gặp lại câu cũ thì hiện ngay. Dịch sai thì xóa bằng một nút, AI sẽ dịch lại.
- **14 game có sẵn 916.629 câu dịch**, được dùng trước AI.
- **30 giọng đọc tiếng Việt**, chia nhóm, nghe thử rồi chọn. Âm lượng chỉnh tới 300%.
- **Dịch cả menu của game** ngay tại chỗ, theo màu và cỡ chữ của game. Tắt sẵn, bật khi cần.
- **Phụ đề nền đen kịt**, câu vừa một dòng thì giữ một dòng, câu dài ngắt ở chỗ có dấu câu.
- **Tiện ích kèm theo:** bảng FPS và nhiệt độ, làm mát theo ngưỡng CPU, cheat, chặn cập nhật firmware qua DNS.

## Cài đặt

Bạn cần một PS5 đã jailbreak, có `elfldr` (cổng 9021), `kstuff` và FTP (cổng 2121).

1. **Tải** gói trong trang [Releases](https://github.com/thanhsondev/psviethoa-overlays-plus/releases) rồi giải nén.

   | Gói | Dành cho |
   |---|---|
   | `…-Full.zip` | Cài lần đầu |
   | `…-Update.zip` | Đang dùng beta 1 hoặc beta 2. Gói nhỏ hơn vì không kèm lại giọng đọc |

2. **Chép** thư mục `thuyetminh` vào `/data/` của PS5 bằng FileZilla hoặc WinSCP. Chọn kiểu truyền **Binary**. Khi cập nhật, chọn ghi đè.

3. **Gửi** `psvh_overlay.elf` tới cổng 9021 mỗi lần bật máy và jailbreak xong. Dùng app gửi payload bất kỳ, hoặc PowerShell (thay địa chỉ IP bằng IP của PS5):

   ```powershell
   $c = New-Object Net.Sockets.TcpClient("192.168.1.100", 9021); $b = [IO.File]::ReadAllBytes("$PWD\psvh_overlay.elf"); $c.GetStream().Write($b, 0, $b.Length); $c.Close()
   ```

4. **Vào game.** Màn hình hiện cách mở menu, rồi báo khi đã sẵn sàng dịch.

Lần chạy đầu sau khi cập nhật, PS5 báo "đang cài dữ liệu dịch mới". Bước này kiểm tra tệp AI và dọn câu đã lưu, không cần mạng.

## Cách dùng

<img src="docs/images/menu.gif" align="right" width="300" alt="Menu trong game">

Trong game, giữ **L1 + R1** để mở menu. Dòng đầu tiên là thứ quan trọng nhất: **Chế độ**.

| Chế độ | PS5 sẽ |
|---|---|
| **Dịch và đọc** | Hiện phụ đề tiếng Việt và đọc thành tiếng |
| **Chỉ phụ đề** | Hiện phụ đề tiếng Việt, không đọc |
| **Chỉ giọng đọc** | Đọc bản dịch, không hiện phụ đề |
| **Game có sẵn tiếng Việt** | Không dịch, chỉ đọc phụ đề của game |
| **Tắt** | Dừng hẳn, trả bộ nhớ cho game |

Bấm ← → để đổi, PS5 tự lưu và nhớ cho lần sau. Phía dưới luôn có một dòng cho biết máy đang làm gì: đang nạp, đã sẵn sàng hay vừa lưu câu mới.

| Nút | Tác dụng |
|---|---|
| ↑ ↓ | Chọn dòng |
| ← → | Đổi giá trị |
| × | Chọn |
| L2 / R2 | Sang trang khác |
| ○ | Về trang chính hoặc đóng |

> [!TIP]
> Game vẫn nhận nút bấm khi menu đang mở. Hãy tạm dừng game trước khi chỉnh.

<br clear="right">

**Không ra chữ hoặc dịch sai chỗ?** Mở menu, chọn **Khung đọc chữ** và kéo khung ôm sát dòng phụ đề của game. Mỗi game nhớ khung riêng.

### Dùng điện thoại

<img src="docs/images/web.png" align="right" width="330" alt="Trang cài đặt trên điện thoại">

Mở menu, chọn **Cài đặt bằng điện thoại** rồi quét mã QR. Điện thoại và PS5 phải chung mạng Wi-Fi. Trên điện thoại bạn có thêm:

- nghe thử và chọn một trong 30 giọng đọc: chia theo nhóm, lọc nam nữ, tìm theo tên hoặc vùng miền
- đổi màu chữ, cỡ chữ, độ đậm của nền và vị trí phụ đề
- sửa từ AI hay dịch sai, ví dụ `kiếm=thanh gươm`
- xem và xóa câu đã lưu của từng game hoặc tất cả
- thêm bộ câu dịch của riêng bạn

Không có điện thoại vẫn dùng được: menu trên TV có đủ các mục chính.

<br clear="right">

## AI dịch hoạt động thế nào?

```mermaid
flowchart LR
  A[Chữ trên màn hình] --> B{Có trong<br>câu dịch sẵn?}
  B -- có --> E[Phụ đề và giọng đọc]
  B -- không --> C{Đã lưu<br>từ lần trước?}
  C -- có --> E
  C -- không --> D[AI dịch trên PS5] --> F[Lưu lại] --> E
```

Mô hình là [OPUS-MT](https://huggingface.co/Helsinki-NLP/opus-mt-en-vi) của Helsinki-NLP, nén còn khoảng 70 MB. Số đo từ một phiên chơi thật trên PS5 firmware 10.20:

| Việc | Thời gian |
|---|---|
| AI dịch một câu | thường 230 ms, lâu nhất 411 ms |
| Bắt đầu phát giọng Trà Đá | thường 81 ms, lâu nhất 210 ms |
| Nạp 629.280 câu của GTA VI | 1,6 giây |

Phiên đo có 25 câu, 5 câu do AI dịch, 20 câu lấy từ bộ nhớ. Thời gian nhận dạng chữ chưa tính trong bảng.

Giọng mặc định Hạt Dẻ (Piper) cần 0,3–1,5 giây để bắt đầu nói khi đang chơi. Muốn nhanh nhất, hãy chọn nhóm Trà Đá. Nhóm VieNeu nặng hơn, trễ 1–5 giây.

**Giới hạn nên biết:** AI chỉ dịch từ tiếng Anh sang tiếng Việt. Đây là mô hình nhỏ, dịch từng câu riêng lẻ nên có lúc chọn sai nghĩa hoặc sai xưng hô. Game có câu dịch sẵn cho kết quả tốt hơn.

<details>
<summary><b>14 game có sẵn câu dịch</b></summary>

| Game | Số câu |
|---|---:|
| Grand Theft Auto VI | 629.280 |
| Call of Duty: Modern Warfare 4 | 43.380 |
| Marvel's Spider-Man Remastered | 42.777 |
| God of War / Ragnarök | 41.739 |
| Marvel's Wolverine | 38.131 |
| Marvel's Spider-Man: Miles Morales | 21.985 |
| Dying Light: The Beast | 21.715 |
| Far Cry 4 | 17.236 |
| Far Cry 3 | 14.794 |
| Stellar Blade | 12.303 |
| Split Fiction | 11.160 |
| Onimusha: Way of the Sword | 8.885 |
| It Takes Two | 8.145 |
| Alan Wake Remastered | 5.099 |

Danh sách nhận diện tự động có 224 game. Game ngoài danh sách vẫn dùng AI bình thường.

**Tự thêm câu dịch:** tạo tệp `.tsv` UTF-8, mỗi dòng là câu tiếng Anh, phím Tab, rồi câu tiếng Việt. Tải lên ở trang **Dịch game** trên điện thoại.

</details>

## Máy đã thử

| Máy | Firmware | Bản | Kết quả |
|---|---|---|---|
| PS5 Pro | 10.20 | beta 1 | Chạy được |
| PS5 Fat/Slim | 10.20 | beta 2, beta 3 | Chạy được, là máy dùng để đo các số ở trên |

Mã nguồn có dữ liệu firmware tới 14.42 theo [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk), nhưng tôi chưa thử ngoài bản 10.20. Nếu bạn chạy trên firmware khác, hãy [báo kết quả](https://github.com/thanhsondev/psviethoa-overlays-plus/issues) giúp mọi người.

## Hỏi đáp

<details>
<summary><b>Có cần mạng không?</b></summary>

Không. Mạng nội bộ chỉ cần khi bạn chép tệp, gửi ELF hoặc mở trang cài đặt bằng điện thoại. Không cần Internet cho việc dịch và đọc.
</details>

<details>
<summary><b>Lưu câu đã dịch có làm đầy máy hay chậm dần không?</b></summary>

Không. Mỗi câu chiếm khoảng 100 byte và mỗi game giữ tối đa 8.192 câu, tức chưa tới 1 MB. Đủ số đó thì câu cũ nhất được bỏ đi. PS5 chỉ nạp câu của game đang chơi.
</details>

<details>
<summary><b>Menu báo "Tệp AI thiếu hoặc hỏng"</b></summary>

Chép lại thư mục `thuyetminh/models/mt` vào `/data/thuyetminh/models/`. Nhớ chọn kiểu truyền Binary.
</details>

<details>
<summary><b>Báo thiếu tệp, "chép dở" hoặc "hai phần không cùng bản"</b></summary>

Chép lại đúng những tệp được nêu tên trên TV, kiểu truyền Binary. Nếu hai phần không cùng bản, dùng `psvh_overlay.elf` và thư mục `thuyetminh` của cùng một bản phát hành.
</details>

<details>
<summary><b>PS5 tắt đột ngột (kernel panic)</b></summary>

Khởi động lại, jailbreak rồi nạp ELF như thường. Nếu sự cố xảy ra trong những phút đầu chạy bản mới, phần dịch sẽ ở trạng thái tắt và bạn bật lại trong menu. Hãy [báo lỗi](https://github.com/thanhsondev/psviethoa-overlays-plus/issues) kèm tệp `/data/PSVIETHOA/bao-loi.txt`, tên game, firmware và các payload đang dùng chung. Tệp này không chứa cài đặt hay khóa API.
</details>

<details>
<summary><b>Báo "bản cũ còn trong máy và đã mất kết nối"</b></summary>

Bản beta 1 có thể mất kết nối sau khi PS5 vào chế độ nghỉ. Khởi động lại PS5, jailbreak rồi gửi bản mới. Từ beta 2, phần mềm tự mở lại kết nối.
</details>

<details>
<summary><b>Tiếng game át giọng đọc</b></summary>

Mở menu, sang trang **Thuyết minh**, tăng **Âm lượng**. Mức tối đa là 300%.
</details>

<details>
<summary><b>Giọng đọc ra trễ hoặc không kịp hội thoại</b></summary>

Chọn giọng thuộc nhóm Trà Đá và đặt tốc độ 125% đến 150%.
</details>

<details>
<summary><b>Muốn dành toàn bộ sức máy cho game</b></summary>

Đặt **Chế độ** là **Tắt**. Bảng FPS và cheat vẫn hoạt động.
</details>

<details>
<summary><b>Gỡ thế nào?</b></summary>

Mở trang trên điện thoại, vào **Hệ thống**, chọn gỡ khỏi SceShellUI, hoặc khởi động lại PS5. Muốn xóa hẳn dữ liệu thì xóa ba thư mục `/data/thuyetminh`, `/data/PSVIETHOA`, `/data/overlay` và tệp `/data/ps5_overlay.ini`. Lưu ý `/data/PSVIETHOA/cheat` có thể chứa tệp cheat của bạn.
</details>

## Dành cho người phát triển

```powershell
python -I -X utf8 overlay/build_overlay.py   # build/overlay/psvh_overlay.elf
python -I -X utf8 build.py engine            # build/engine/tm_engine.elf
python -I -X utf8 tests/run_local.py         # kiểm thử trên PC
```

Cần LLVM/Clang, `ps5-payload-sdk`, ONNX Runtime và Mbed TLS bản cho PS5. Xem [AGENTS.md](AGENTS.md) để biết cấu trúc và biến môi trường, [API.md](overlay/thuyetminh/API.md) cho giao diện HTTP, [KIEM_THU_THUYET_MINH.md](KIEM_THU_THUYET_MINH.md) cho cách kiểm thử và [CHANGELOG.md](CHANGELOG.md) cho các thay đổi.

## Giấy phép

Mã nguồn: **GPL-3.0-or-later**. Một số mô hình đi kèm **chỉ cho phép dùng phi thương mại**, nên không được bán lại gói này.

| Thành phần | Giấy phép | Nguồn |
|---|---|---|
| Nền overlay | GPL-3.0 | `smoxa/ps5-new-overlay` |
| PS5 payload SDK | GPL-3.0 | John Törnblom và cộng sự |
| OPUS-MT Anh → Việt | Apache-2.0 | Helsinki-NLP |
| ONNX Runtime | MIT | Microsoft |
| PP-OCRv5 (tìm chữ) | Apache-2.0 | PaddleOCR |
| VieSVTR (đọc chữ) | **CC BY-NC 4.0** | Xem `models/ocr/LICENSE_VieSVTR.txt` |
| Kokoro Vietnamese Lite | Apache-2.0 | `loanhviet/Kokoro-Vietnamese-Lite` |
| Trà Đá TTS | **CC BY-NC-SA 4.0** | `tsdocode/trada-tts` |
| Piper VITS tiếng Việt | MIT | `CakeByVPBank/piper-pgl-v4-vi_VN-version39_epoch39` |
| Thiết kế giao diện | CC BY 4.0 | `heydamir/unslop` |

## English

PSVietHoa Overlays Plus reads the English subtitles of a game, translates them into Vietnamese and reads them aloud, entirely on a jailbroken PS5. The translator is an on-device OPUS-MT model, so it needs no internet connection, account or PC. The menu and the settings page are available in English and Vietnamese.

Copy `thuyetminh` to `/data/` over FTP, send `psvh_overlay.elf` to port 9021, start a game and hold **L1 + R1**. Source code is GPL-3.0-or-later. Some bundled models are for non-commercial use only.
