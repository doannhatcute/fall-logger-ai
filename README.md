# Hệ thống đeo tay giám sát phát hiện té ngã & cảnh báo sớm cho người cao tuổi có tích hợp mô hình AI

Báo cáo đồ án / bài tập lớn môn **Kết nối vạn vật và ứng dụng (IoT)** — Lớp **65ANM**, Trường Đại học Thủy Lợi.  
Giảng viên hướng dẫn: **ThS. Vũ Thành Vinh**.

## Thành viên nhóm
- **Đoàn Xuân Nhật (Nhóm trưởng)** (MSV: `2351270743`)
- **Chu Quang Nguyên** (MSV: `2351270740`)
- **Nguyễn Quang Huy** (MSV: `2351270732`)

## Tổng quan bài toán & giải pháp
Hệ thống hướng tới bài toán giám sát té ngã và cảnh báo sớm cho người cao tuổi theo thời gian thực dưới dạng thiết bị đeo tay gọn nhẹ:
- Thu thập gia tốc/con quay hồi chuyển để nhận diện trạng thái rơi tự do và va chạm.
- Kết hợp cảm biến quang học/nhịp tim để kiểm tra trạng thái đeo/tháo thiết bị và hỗ trợ đánh giá bối cảnh.
- Lưu trữ dữ liệu để huấn luyện mô hình AI
- Hiển thị trạng thái trực tiếp trên màn hình OLED và phát cảnh báo âm thanh tại chỗ (buzzer).
- Gửi dữ liệu/cảnh báo từ xa lên nền tảng IoT đám mây (Blynk IoT) để người thân theo dõi.

## Phần cứng & lưu ý kỹ thuật
- **Vi điều khiển:** ESP32.
- **Cảm biến chuyển động:** MPU6500 (giao tiếp I2C, địa chỉ mặc định `0x68`).  
  - *Lưu ý thực tế:* Một số module/cấu hình trong quá trình thử nghiệm báo thanh ghi `WHO_AM_I = 0x70` và đã được hiệu chỉnh tương ứng trong cấu hình/thư viện của dự án.
- **Cảm biến sinh học / đeo tay:** Cảm biến nhịp tim/SpO2 (tích hợp logic kiểm tra đeo/tháo thiết bị).
- **Hiển thị & cảnh báo:** Màn hình OLED SSD1306 (I2C, dùng `Adafruit GFX Library` và `Adafruit SSD1306`) + còi báo (active buzzer).
- **Kết nối:** Wi-Fi (đồng bộ telemetry và cảnh báo với Blynk IoT).
- Nền tảng huấn luyện mô hình Edge Impulse.

## Kiến trúc & luồng hoạt động
1. **Thu thập dữ liệu:** Đọc gia tốc, vận tốc góc và tín hiệu cảm biến đeo tay theo chu kỳ.
2. **Phát hiện sự kiện:** Phân tích ngưỡng rơi tự do/va chạm kết hợp kiểm tra trên mô hình AI để giảm báo động giả.
3. **Cảnh báo tại chỗ:** Cập nhật trạng thái lên OLED SSD1306 và kích hoạt buzzer khi có sự kiện bất thường.
4. **Cảnh báo từ xa:** Đẩy trạng thái/sự kiện lên Blynk IoT để thông báo tới thiết bị di động.

## Kết quả thực nghiệm & hạn chế đã ghi nhận
- Đã xây dựng nguyên mẫu và kiểm thử kịch bản phát hiện té ngã, hiển thị cục bộ và đẩy cảnh báo lên nền tảng IoT.
- Trong bài kiểm thử chạy liên tục (1 giờ) ở báo cáo v3 có ghi nhận hiện tượng **khởi động lại ngoài ý muốn** và **mất mẫu cảm biến**; đồng thời ngưỡng kiểm tra đeo/tháo giữa các mục mô tả và bảng thông số cần được thống nhất khi cập nhật firmware.

## Cấu trúc tài liệu & mã nguồn (đề xuất)
```text
.
├── BaoCao_v3.docx.md        # Bản thảo báo cáo đồ án v3
├── firmware/                 # Mã nguồn ESP32 (PlatformIO / Arduino)
├── docs/                     # Sơ đồ mạch, ảnh chụp thực nghiệm, tài liệu tham khảo
└── README.md
