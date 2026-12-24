// =====================================================================
//  THIẾT BỊ ĐEO CỔ TAY CẢNH BÁO TÉ NGÃ  (fall_monitor_v6 - bản dễ học)
//  Cài đặt Arduino IDE: ESP32C3 Dev Module | USB CDC On Boot: Enabled
//                       Partition Scheme: Huge APP | Serial Monitor: 115200
//
//  Máy luôn ở 1 trong 3 trạng thái:
//    KHOA      : chờ nhập mật khẩu, không phát hiện ngã
//    GIAM_SAT  : đang theo dõi té ngã
//    DEM_NGUOC : nghi ngã, đếm 15 giây rồi gửi cảnh báo
//
//  Nút nhấn (GPIO10):
//    KHOA      : nhấn = tăng số | giữ 1 giây rồi thả = sang ô tiếp | giữ 3 giây = quên mật khẩu
//    GIAM_SAT  : giữ 3 giây = SOS (còi kêu liên tục, thả ra rồi giữ 2 giây = tắt còi)
//    DEM_NGUOC : giữ 2 giây = hủy báo động giả
// =====================================================================

// ---------- PHẦN 1. THƯ VIỆN ----------
#include <Wire.h>                                  // giao tiếp I2C
#include <Preferences.h>                           // lưu dữ liệu vào flash
#include <Adafruit_SSD1306.h>                      // màn hình OLED
#include "MAX30105.h"                              // cảm biến MAX30102
#include <fall-detection-wrist_inferencing.h>      // mô hình AI
#include "secrets.h"                               // tên Wi-Fi, mật khẩu, token Blynk
#define BLYNK_PRINT Serial
#define BLYNK_MAX_SENDBYTES 256
#include <WiFi.h>
#include <BlynkSimpleEsp32.h>

// ---------- PHẦN 2. HẰNG SỐ ----------
const int CHAN_COI = 3;                            // còi: LOW = kêu, HIGH = tắt
const int CHAN_NUT = 10;

const int KHOA = 0;
const int GIAM_SAT = 1;
const int DEM_NGUOC = 2;

const int SO_MAU = 200;                            // 200 mẫu = 4 giây (50 mẫu mỗi giây)
const int MAU_TRUOC = 75;                          // số mẫu giữ lại trước lúc va chạm
const float NGUONG_VA_CHAM = 1.8;                  // đơn vị g
const float NGUONG_AI = 0.80;                      // AI chắc từ 80% trở lên mới báo ngã

const int NGUONG_DEO = 10000;                      // IR lớn hơn số này = đang đeo
const int NGUONG_THAO = 5000;                      // IR nhỏ hơn số này = đã tháo

// ---------- PHẦN 3. BIẾN TOÀN CỤC ----------
// "volatile": biến được dùng chung bởi hai chương trình chạy song song (loop và chayMang)
volatile int trangThai = KHOA;
volatile bool dangDeo = false;
volatile int nhipTim = 0;                          // 0 = chưa đo được
volatile int spo2 = 0;                             // 0 = chưa đo được

Adafruit_SSD1306 oled(128, 64, &Wire, -1, 400000, 400000);
MAX30105 camBienTim;
Preferences boNho;

// =====================================================================
//  PHẦN 4. WI-FI VÀ BLYNK
//  Hàm chayMang() chạy song song với loop(), nên mất mạng không làm dừng việc phát hiện ngã.
//  Muốn gửi thông báo, loop() chỉ cần đặt canGui... = true. chayMang() gửi xong sẽ đặt lại false.
// =====================================================================
volatile bool canGuiSOS = false;
volatile bool canGuiNga = false;
volatile bool canGuiMa = false;
char maMoi[5] = "0000";                            // mã 4 số khi quên mật khẩu

bool serverTraLoi = false;
bool serverTungTraLoi = false;
int lanVaoWifi = 0;

// Blynk tự gọi hàm này khi máy chủ trả lời câu hỏi "mấy giờ rồi"
BLYNK_WRITE(InternalPinUTC) {
  serverTraLoi = true;
  serverTungTraLoi = true;
}

void vaoWifi() {
  lanVaoWifi = lanVaoWifi + 1;
  Serial.print("WiFi: dang vao mang, lan ");
  Serial.print(lanVaoWifi);
  Serial.print(", trang thai truoc do = ");
  Serial.println(WiFi.status());                   // 1 = không thấy mạng, 4 = vào thất bại, 6 = chưa kết nối

  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  if (lanVaoWifi % 2 == 1) {
    WiFi.setTxPower(WIFI_POWER_19_5dBm);           // lần lẻ: phát mạnh
  } else {
    WiFi.setTxPower(WIFI_POWER_8_5dBm);            // lần chẵn: phát yếu (hợp với một số mạch SuperMini)
  }
}

// Gửi một thông báo. Trả về true nếu đã gửi được.
bool guiThongBao(String maEvent, String noiDung) {
  serverTraLoi = false;
  Blynk.logEvent(maEvent, noiDung);
  Blynk.sendInternal("utc", "time");               // hỏi giờ: máy chủ trả lời nghĩa là đường truyền còn tốt

  unsigned long batDau = millis();
  while (millis() - batDau < 5000 && serverTraLoi == false) {
    Blynk.run();
    delay(10);
  }

  if (serverTraLoi == true) {
    return true;
  }
  if (serverTungTraLoi == false && Blynk.connected()) {
    return true;                                   // máy chủ chưa từng trả lời kiểu này: còn kết nối thì coi như đã gửi
  }
  Blynk.disconnect();                              // đường truyền đã hỏng, lần sau kết nối lại từ đầu
  return false;
}

// Chỉ gửi những số đã thay đổi so với lần gửi trước, để cập nhật nhanh mà không tốn hạn mức tin của Blynk
int nhipTimDaGui = -1;                             // -1 = chưa gửi lần nào
int spo2DaGui = -1;
String chuDaGui = "";

void guiSoLieu() {
  if (nhipTim != nhipTimDaGui) {
    nhipTimDaGui = nhipTim;
    Blynk.virtualWrite(V0, nhipTimDaGui);
  }
  if (spo2 != spo2DaGui) {
    spo2DaGui = spo2;
    Blynk.virtualWrite(V1, spo2DaGui);
  }

  String chuTrangThai = "Đang giám sát";
  if (dangDeo == false) {
    chuTrangThai = "Đã tháo thiết bị";
  } else if (trangThai == KHOA) {
    chuTrangThai = "Đang khóa";
  }
  if (chuTrangThai != chuDaGui) {
    chuDaGui = chuTrangThai;
    Blynk.virtualWrite(V2, chuDaGui);
  }
}

void chayMang(void* khongDung) {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  vaoWifi();
  Blynk.config(BLYNK_AUTH_TOKEN);

  unsigned long lucVaoWifi = millis();
  unsigned long lucGuiSoLieu = 0;

  while (true) {
    if (WiFi.status() != WL_CONNECTED) {           // chưa có Wi-Fi: 15 giây thử lại một lần
      if (Blynk.connected()) {
        Blynk.disconnect();
      }
      if (millis() - lucVaoWifi > 15000) {
        vaoWifi();
        lucVaoWifi = millis();
      }
    } else if (Blynk.connected() == false) {       // có Wi-Fi nhưng chưa tới Blynk
      if (Blynk.connect(10000)) {
        Blynk.sendInternal("utc", "time");
        nhipTimDaGui = -1;                         // vừa kết nối lại: gửi lại toàn bộ số liệu
        spo2DaGui = -1;
        chuDaGui = "";
      }
    } else {                                       // đã kết nối đầy đủ
      Blynk.run();
      if (canGuiSOS == true) {
        if (guiThongBao("sos", "SOS! Người đeo cần trợ giúp ngay!")) {
          canGuiSOS = false;
          delay(5000);                             // Blynk yêu cầu hai thông báo cách nhau 5 giây
        }
      }
      if (canGuiNga == true) {
        if (guiThongBao("fall_alert", "Phát hiện té ngã! Hãy kiểm tra ngay!")) {
          canGuiNga = false;
          delay(5000);
        }
      }
      if (canGuiMa == true) {
        if (guiThongBao("reset_code", String("Mật khẩu mới của thiết bị: ") + maMoi)) {
          canGuiMa = false;
          delay(5000);
        }
      }
      if (millis() - lucGuiSoLieu > 3000) {        // 3 giây xem lại một lần, có thay đổi mới gửi
        guiSoLieu();
        lucGuiSoLieu = millis();
      }
    }
    delay(20);
  }
}

// =====================================================================
//  PHẦN 5. MÀN HÌNH OLED VÀ CÒI
// =====================================================================
void vietChu(int x, int y, int coChu, String noiDung) {
  oled.setTextSize(coChu);
  oled.setCursor(x, y);
  oled.print(noiDung);
}

void batDauVe() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
}

// Dòng cuối luôn là trạng thái mạng, sau đó đưa hình ra màn hình
void ketThucVe() {
  if (WiFi.status() == WL_CONNECTED) {
    vietChu(0, 56, 1, "WiFi:OK");
  } else {
    vietChu(0, 56, 1, "WiFi:LOI");
  }
  if (Blynk.connected()) {
    vietChu(68, 56, 1, "Blynk:OK");
  } else {
    vietChu(68, 56, 1, "Blynk:LOI");
  }
  oled.display();
}

void hienThongBao(String dong1, String dong2) {
  batDauVe();
  vietChu(0, 4, 2, dong1);
  vietChu(0, 28, 2, dong2);
  ketThucVe();
}

void keuCoi(int thoiGian) {
  digitalWrite(CHAN_COI, LOW);
  delay(thoiGian);
  digitalWrite(CHAN_COI, HIGH);
}

// =====================================================================
//  PHẦN 6. NÚT NHẤN
//  Sau mỗi lần gọi docNut():
//    vuaNhan  = true : vừa nhấn ngắn (dưới 0,7 giây)
//    vuaGiu   = true : vừa thả ra sau khi giữ từ 0,7 giây trở lên
//    thoiGianGiu     : nút đang được giữ bao lâu (mili giây), 0 = không giữ
// =====================================================================
bool nutDangNhan = false;
bool boQuaLanNhan = false;                         // true = lần giữ này đã dùng xong, chờ thả ra
unsigned long lucNhan = 0;
unsigned long lucDoiTrangThaiNut = 0;
bool vuaNhan = false;
bool vuaGiu = false;
unsigned long thoiGianGiu = 0;

void docNut() {
  vuaNhan = false;
  vuaGiu = false;

  bool docDuoc = false;
  if (digitalRead(CHAN_NUT) == LOW) {
    docDuoc = true;
  }

  // Chống dội phím: chỉ nhận thay đổi nếu cách lần trước hơn 30 ms
  if (docDuoc != nutDangNhan && millis() - lucDoiTrangThaiNut > 30) {
    lucDoiTrangThaiNut = millis();
    nutDangNhan = docDuoc;
    if (nutDangNhan == true) {                     // vừa nhấn xuống
      lucNhan = millis();
      boQuaLanNhan = false;
    } else if (boQuaLanNhan == false) {            // vừa thả ra
      if (millis() - lucNhan < 700) {
        vuaNhan = true;
      } else {
        vuaGiu = true;
      }
    }
  }

  if (nutDangNhan == true && boQuaLanNhan == false) {
    thoiGianGiu = millis() - lucNhan;
  } else {
    thoiGianGiu = 0;
  }
}

// =====================================================================
//  PHẦN 7. NHỊP TIM VÀ SpO2 (MAX30102)
//  Tim đập làm lượng máu dưới da thay đổi, ánh sáng phản xạ lên xuống theo từng nhịp.
// =====================================================================
const int SO_MAU_TIM = 125;                        // 5 giây, 25 mẫu mỗi giây
float mauIR[SO_MAU_TIM];                           // tín hiệu thô: LED hồng ngoại
float mauDo[SO_MAU_TIM];                           // tín hiệu thô: LED đỏ
float songIR[SO_MAU_TIM];                          // tín hiệu sau khi lọc
float songDo[SO_MAU_TIM];
float mangTam[SO_MAU_TIM];
float doGiong[37];
int demMauTim = 0;
long giaTriIR = 0;
float chatLuong = 0;                               // 0 đến 1, từ 0,5 trở lên mới tin
int nhipTimLanTruoc = 0;
unsigned long lucDoDuoc = 0;

// Lọc: lấy mỗi mẫu trừ đi trung bình 1 giây xung quanh nó, chỉ còn lại phần gợn do nhịp đập
void locTinHieu(float x[]) {
  for (int i = 0; i < SO_MAU_TIM; i++) {
    mangTam[i] = x[i];
  }
  for (int i = 0; i < SO_MAU_TIM; i++) {
    float tong = 0;
    int dem = 0;
    for (int j = i - 12; j <= i + 12; j++) {
      if (j >= 0 && j < SO_MAU_TIM) {
        tong = tong + mangTam[j];
        dem = dem + 1;
      }
    }
    x[i] = mangTam[i] - tong / dem;
  }
}

// So hai tín hiệu, trong đó y bị dịch đi "dich" mẫu. Kết quả 1 = giống hệt, 0 = không liên quan
float tinhDoGiong(float x[], float y[], int dich) {
  float tongXY = 0;
  float tongXX = 0;
  float tongYY = 0;
  for (int i = 0; i + dich < SO_MAU_TIM; i++) {
    tongXY = tongXY + x[i] * y[i + dich];
    tongXX = tongXX + x[i] * x[i];
    tongYY = tongYY + y[i + dich] * y[i + dich];
  }
  if (tongXX == 0 || tongYY == 0) {
    return 0;
  }
  return tongXY / sqrt(tongXX * tongYY);
}

// Kiểm tra doGiong[i] có phải là một đỉnh (cao hơn hai bên) hay không
bool laDinh(int i) {
  if (doGiong[i] >= doGiong[i - 1] && doGiong[i] >= doGiong[i + 1]) {
    return true;
  }
  return false;
}

void tinhNhipTim() {
  // Bước 1: tính mức sáng trung bình rồi lọc tín hiệu
  float trungBinhIR = 0;
  float trungBinhDo = 0;
  for (int i = 0; i < SO_MAU_TIM; i++) {
    songIR[i] = mauIR[i];
    songDo[i] = mauDo[i];
    trungBinhIR = trungBinhIR + mauIR[i] / SO_MAU_TIM;
    trungBinhDo = trungBinhDo + mauDo[i] / SO_MAU_TIM;
  }
  locTinHieu(songIR);

  // Bước 2: dịch tín hiệu đi 7, 8, 9... mẫu rồi so với chính nó.
  // Dịch đúng 1 nhịp tim thì hai tín hiệu trùng nhau nhất.
  chatLuong = 0;
  for (int dich = 7; dich <= 36; dich++) {
    doGiong[dich] = tinhDoGiong(songIR, songIR, dich);
  }
  for (int dich = 8; dich <= 35; dich++) {
    if (laDinh(dich) && doGiong[dich] > chatLuong) {
      chatLuong = doGiong[dich];
    }
  }
  if (chatLuong < 0.5) {
    return;                                        // tín hiệu quá nhiễu, bỏ qua lần này
  }

  // Bước 3: lấy đỉnh cao đầu tiên, đó là độ dài một nhịp (tính bằng số mẫu)
  int viTri = 0;
  for (int dich = 8; dich <= 35; dich++) {
    if (viTri == 0 && laDinh(dich) && doGiong[dich] >= 0.75 * chatLuong) {
      viTri = dich;
    }
  }
  // Ước lượng đỉnh nằm giữa hai mẫu để kết quả chính xác hơn
  float trai = doGiong[viTri - 1];
  float giua = doGiong[viTri];
  float phai = doGiong[viTri + 1];
  float doDaiNhip = viTri;
  if (trai - 2 * giua + phai < 0) {
    doDaiNhip = viTri + 0.5 * (trai - phai) / (trai - 2 * giua + phai);
  }
  int nhipTimMoi = round(60 * 25 / doDaiNhip);     // 25 mẫu/giây, 60 giây/phút

  // Bước 4: SpO2 tính từ tỉ số R giữa LED đỏ và LED hồng ngoại
  locTinHieu(songIR);
  locTinHieu(songDo);
  locTinHieu(songDo);
  float tongTich = 0;
  float tongBinhPhuong = 0;
  for (int i = 0; i < SO_MAU_TIM; i++) {
    tongTich = tongTich + songIR[i] * songDo[i];
    tongBinhPhuong = tongBinhPhuong + songIR[i] * songIR[i];
  }
  float R = tongTich / tongBinhPhuong * trungBinhIR / trungBinhDo;
  float spo2Moi = -45.06 * R * R + 30.354 * R + 94.845;     // công thức mẫu của hãng Maxim
  if (spo2Moi > 100) {
    spo2Moi = 100;
  }

  // Bước 5: chỉ nhận kết quả khi hai lần đo liên tiếp gần giống nhau
  if (abs(nhipTimMoi - nhipTimLanTruoc) < 10) {
    nhipTim = nhipTimMoi;
    if (spo2Moi >= 70 && tinhDoGiong(songIR, songDo, 0) > 0.8) {
      spo2 = (int)spo2Moi;
    } else {
      spo2 = 0;
    }
    lucDoDuoc = millis();
  }
  nhipTimLanTruoc = nhipTimMoi;
}

unsigned long lucDocTim = 0;
unsigned long lucBatDauDoi = 0;

void docCamBienTim() {
  if (millis() - lucDocTim < 60) {                 // 60 ms đọc một lần
    return;
  }
  if (millis() - lucDocTim > 120) {                // vừa bận việc khác nên mất mẫu: đo lại từ đầu
    demMauTim = 0;
    lucBatDauDoi = millis();
  }
  lucDocTim = millis();

  camBienTim.check();
  while (camBienTim.available()) {
    giaTriIR = camBienTim.getFIFOIR();
    if (trangThai == GIAM_SAT) {
      mauIR[demMauTim] = giaTriIR;
      mauDo[demMauTim] = camBienTim.getFIFORed();
      demMauTim = demMauTim + 1;
      if (demMauTim == SO_MAU_TIM) {               // đủ 5 giây thì tính
        tinhNhipTim();
        for (int i = 0; i < SO_MAU_TIM - 25; i++) {      // bỏ 1 giây cũ nhất, dồn mảng về đầu
          mauIR[i] = mauIR[i + 25];
          mauDo[i] = mauDo[i + 25];
        }
        demMauTim = SO_MAU_TIM - 25;
      }
    }
    camBienTim.nextSample();
  }

  // Nhận biết đeo / tháo: phải giữ nguyên đủ lâu mới đổi, tránh nhấp nháy
  if (dangDeo == false) {
    if (giaTriIR < NGUONG_DEO) {
      lucBatDauDoi = millis();
    }
    if (millis() - lucBatDauDoi > 1000) {          // IR cao liên tục 1 giây = đã đeo
      dangDeo = true;
      lucBatDauDoi = millis();
    }
  } else {
    if (giaTriIR > NGUONG_THAO) {
      lucBatDauDoi = millis();
    }
    if (millis() - lucBatDauDoi > 5000) {          // IR thấp liên tục 5 giây = đã tháo
      dangDeo = false;
      lucBatDauDoi = millis();
    }
  }

  if (dangDeo == false) {
    demMauTim = 0;
  }
  if (dangDeo == false || millis() - lucDoDuoc > 30000) {  // đã tháo hoặc số quá cũ: xóa
    nhipTim = 0;
    spo2 = 0;
  }
}

// =====================================================================
//  PHẦN 8. CẢM BIẾN CHUYỂN ĐỘNG (MPU6500) VÀ MÔ HÌNH AI
// =====================================================================
const int DIA_CHI_MPU = 0x68;
int16_t duLieu[SO_MAU][6];                         // mỗi mẫu 6 số: ax, ay, az, gx, gy, gz
int viTriGhi = 0;                                  // ô sẽ ghi mẫu tiếp theo; đầy thì quay lại ô 0
int soMauDaCo = 0;
bool dangThuVaCham = false;
int soMauSauVaCham = 0;
unsigned long lucLayMau = 0;
unsigned long lucVeMan = 0;
unsigned long lucBatDauDem = 0;
float dauVaoAI[SO_MAU * 6];

void ghiMPU(int thanhGhi, int giaTri) {
  Wire.beginTransmission(DIA_CHI_MPU);
  Wire.write(thanhGhi);
  Wire.write(giaTri);
  Wire.endTransmission();
}

// Đọc một số 16 bit: byte cao đến trước, byte thấp đến sau
int16_t docSo16Bit() {
  int byteCao = Wire.read();
  int byteThap = Wire.read();
  return byteCao * 256 + byteThap;
}

// Đọc một mẫu, ghi vào hàng "hang" của mảng duLieu
bool docMPU(int hang) {
  Wire.beginTransmission(DIA_CHI_MPU);
  Wire.write(0x3B);                                // thanh ghi dữ liệu đầu tiên
  if (Wire.endTransmission(false) != 0) {
    return false;
  }
  if (Wire.requestFrom(DIA_CHI_MPU, 14) != 14) {
    return false;
  }
  duLieu[hang][0] = docSo16Bit();                  // gia tốc x, y, z
  duLieu[hang][1] = docSo16Bit();
  duLieu[hang][2] = docSo16Bit();
  docSo16Bit();                                    // nhiệt độ: đọc rồi bỏ
  duLieu[hang][3] = docSo16Bit();                  // tốc độ quay x, y, z
  duLieu[hang][4] = docSo16Bit();
  duLieu[hang][5] = docSo16Bit();
  return true;
}

// Thư viện Edge Impulse gọi hàm này để lấy dữ liệu đầu vào
int layDauVao(size_t batDau, size_t soLuong, float* ketQua) {
  for (size_t i = 0; i < soLuong; i++) {
    ketQua[i] = dauVaoAI[batDau + i];
  }
  return 0;
}

// Chạy mô hình AI, trả về xác suất ngã (0 đến 1)
float tinhXacSuatNga() {
  for (int i = 0; i < SO_MAU; i++) {
    int hang = (viTriGhi + i) % SO_MAU;            // bắt đầu từ mẫu cũ nhất
    for (int truc = 0; truc < 6; truc++) {
      if (truc < 3) {
        dauVaoAI[i * 6 + truc] = duLieu[hang][truc] / 2048.0;    // đổi ra g
      } else {
        dauVaoAI[i * 6 + truc] = duLieu[hang][truc] / 65.5;      // đổi ra độ/giây
      }
    }
  }

  signal_t tinHieu;
  tinHieu.total_length = SO_MAU * 6;
  tinHieu.get_data = layDauVao;
  ei_impulse_result_t ketQua;
  if (run_classifier(&tinHieu, &ketQua, false) != EI_IMPULSE_OK) {
    Serial.println("Loi mo hinh AI");
    return 0;
  }

  float xacSuatNga = 0;
  for (int i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
    String nhan = ketQua.classification[i].label;
    float xacSuat = ketQua.classification[i].value;
    Serial.print(nhan);
    Serial.print(" = ");
    Serial.println(xacSuat);
    if (nhan == "nga") {
      xacSuatNga = xacSuat;
    }
  }
  return xacSuatNga;
}

// =====================================================================
//  PHẦN 9. TRẠNG THÁI GIÁM SÁT
// =====================================================================
int nhipTimDangHien = 0;
int spo2DangHien = 0;

void veManGiamSat() {
  nhipTimDangHien = nhipTim;
  spo2DangHien = spo2;
  lucVeMan = millis();
  batDauVe();
  vietChu(0, 0, 2, "GIAM SAT");
  if (nhipTimDangHien > 0) {
    vietChu(0, 20, 1, "Nhip tim: " + String(nhipTimDangHien) + " bpm");
  } else {
    vietChu(0, 20, 1, "Nhip tim: --");
  }
  if (spo2DangHien > 0) {
    vietChu(0, 32, 1, "SpO2: " + String(spo2DangHien) + " %");
  } else {
    vietChu(0, 32, 1, "SpO2: --");
  }
  vietChu(0, 44, 1, "Giu 3s: SOS");
  ketThucVe();
}

void batDauGiamSat() {
  trangThai = GIAM_SAT;
  boQuaLanNhan = true;
  viTriGhi = 0;
  soMauDaCo = 0;
  dangThuVaCham = false;
  veManGiamSat();
  lucLayMau = micros();
}

void veManSOS() {
  batDauVe();
  vietChu(46, 0, 2, "SOS");
  if (canGuiSOS == true) {
    vietChu(0, 24, 1, "Dang gui thong bao...");
  } else {
    vietChu(0, 24, 1, "Da gui thong bao");
  }
  vietChu(0, 42, 1, "Giu 2 giay: TAT COI");
  ketThucVe();
}

// SOS: gửi thông báo ngay (không qua AI, không đếm ngược) và kêu còi cho đến khi người dùng tắt bằng nút.
// Thông báo do chayMang() gửi song song, nên mất mạng thì còi vẫn kêu.
void guiSOS() {
  canGuiSOS = true;
  boQuaLanNhan = true;                             // lần giữ vừa rồi đã dùng để bật SOS, phải thả ra rồi giữ lại mới tắt được

  bool daTat = false;
  bool coiDangKeu = false;
  unsigned long lucDoiCoi = millis();
  unsigned long lucVeSOS = millis();
  veManSOS();

  while (daTat == false) {
    docNut();
    if (thoiGianGiu >= 2000) {
      daTat = true;
    }

    // Còi: kêu 0,5 giây, nghỉ 0,2 giây, lặp lại
    if (coiDangKeu == true && millis() - lucDoiCoi > 500) {
      digitalWrite(CHAN_COI, HIGH);
      coiDangKeu = false;
      lucDoiCoi = millis();
    } else if (coiDangKeu == false && millis() - lucDoiCoi > 200) {
      digitalWrite(CHAN_COI, LOW);
      coiDangKeu = true;
      lucDoiCoi = millis();
    }

    if (millis() - lucVeSOS > 1000) {              // cập nhật "Dang gui" / "Da gui" và trạng thái mạng
      veManSOS();
      lucVeSOS = millis();
    }
    delay(10);
  }

  digitalWrite(CHAN_COI, HIGH);                    // tắt còi
  hienThongBao("DA TAT", "COI SOS");
  delay(1000);
  batDauGiamSat();
}

void guiCanhBaoNga() {
  hienThongBao("DANG GUI", "CANH BAO");
  canGuiNga = true;
  unsigned long batDau = millis();
  while (canGuiNga == true && millis() - batDau < 12000) {
    keuCoi(100);
    delay(900);
  }
  if (canGuiNga == false) {
    hienThongBao("DA GUI", "CANH BAO");
  } else {
    hienThongBao("GUI LOI", "SE GUI LAI");
  }
  keuCoi(1000);
  batDauGiamSat();
}

void xuLyGiamSat() {
  if (dangDeo == false && dangThuVaCham == false) {    // tháo ra thì khóa lại
    trangThai = KHOA;
    keuCoi(300);
    return;
  }
  if (thoiGianGiu >= 3000) {
    guiSOS();
    return;
  }

  // Cứ 20 ms (20000 micro giây) lấy một mẫu
  if (micros() - lucLayMau < 20000) {
    return;
  }
  lucLayMau = lucLayMau + 20000;
  if (micros() - lucLayMau > 20000) {              // bị trễ quá một mẫu: tính lại từ bây giờ
    lucLayMau = micros();
  }

  if (docMPU(viTriGhi) == false) {
    return;
  }
  float x = duLieu[viTriGhi][0] / 2048.0;
  float y = duLieu[viTriGhi][1] / 2048.0;
  float z = duLieu[viTriGhi][2] / 2048.0;
  float giaTocTong = sqrt(x * x + y * y + z * z);  // đứng yên thì bằng khoảng 1 g

  viTriGhi = viTriGhi + 1;
  if (viTriGhi == SO_MAU) {
    viTriGhi = 0;
  }
  if (soMauDaCo < SO_MAU) {
    soMauDaCo = soMauDaCo + 1;
  }
  if (giaTocTong > 1.15 || giaTocTong < 0.85) {    // tay đang cử động: đo lại nhịp tim
    demMauTim = 0;
  }

  if (dangThuVaCham == false) {
    if (soMauDaCo > MAU_TRUOC && giaTocTong > NGUONG_VA_CHAM) {  // TẦNG 1: vượt ngưỡng 1,8 g
      dangThuVaCham = true;
      soMauSauVaCham = 0;
    } else if (millis() - lucVeMan > 5000) {       // ít nhất 5 giây vẽ lại một lần (để cập nhật dòng Wi-Fi, Blynk)
      veManGiamSat();
    } else if (millis() - lucVeMan > 1000 && (nhipTim != nhipTimDangHien || spo2 != spo2DangHien)) {
      veManGiamSat();                              // có số mới thì vẽ ngay, nhanh nhất 1 giây một lần
    }
  } else {
    soMauSauVaCham = soMauSauVaCham + 1;
    if (soMauSauVaCham == SO_MAU - MAU_TRUOC - 1) {              // đủ 200 mẫu
      if (tinhXacSuatNga() >= NGUONG_AI) {         // TẦNG 2: AI xác nhận
        trangThai = DEM_NGUOC;
        lucBatDauDem = millis();
        boQuaLanNhan = true;
      } else {
        batDauGiamSat();
      }
    }
  }
}

// =====================================================================
//  PHẦN 10. TRẠNG THÁI ĐẾM NGƯỢC
// =====================================================================
int soDangHien = 0;

void xuLyDemNguoc() {
  int conLai = 15 - (millis() - lucBatDauDem) / 1000;

  if (thoiGianGiu >= 2000) {
    hienThongBao("DA HUY", "");
    keuCoi(150);
    delay(800);
    batDauGiamSat();
  } else if (conLai <= 0) {
    guiCanhBaoNga();
  } else if (conLai != soDangHien) {               // sang giây mới thì vẽ lại và kêu còi
    soDangHien = conLai;
    batDauVe();
    vietChu(10, 0, 2, "NGHI NGA!");
    vietChu(50, 19, 3, String(conLai));
    vietChu(0, 46, 1, "Giu 2 giay: HUY");
    ketThucVe();
    keuCoi(80);
  }
}

// =====================================================================
//  PHẦN 11. TRẠNG THÁI KHÓA
// =====================================================================
String matKhau = "1234";
String daNhap = "";                                // các số đã nhập
int soDangChon = 0;

void quenMatKhau() {
  int soNgauNhien = random(0, 10000);
  sprintf(maMoi, "%04d", soNgauNhien);             // luôn đủ 4 chữ số, ví dụ 7 thành 0007

  hienThongBao("DANG GUI", "MA MOI");
  canGuiMa = true;
  unsigned long batDau = millis();
  while (canGuiMa == true && millis() - batDau < 20000) {
    keuCoi(100);
    delay(900);
  }

  if (canGuiMa == false) {                         // gửi được mới đổi mật khẩu
    matKhau = maMoi;
    boNho.putString("pw", matKhau);
    hienThongBao("DA GUI", "MA MOI");
  } else {
    canGuiMa = false;
    hienThongBao("GUI LOI", "GIU MK CU");
  }
  delay(1500);
  boQuaLanNhan = true;
}

void kiemTraMatKhau() {
  bool dung = false;
  if (daNhap == matKhau) {
    dung = true;
  }
  daNhap = "";

  if (dung == true) {
    hienThongBao("DUNG", "MO KHOA");
    keuCoi(150);
    batDauGiamSat();
  } else {
    hienThongBao("SAI", "MAT KHAU");
    keuCoi(600);
    delay(800);
  }
}

void veManKhoa() {
  batDauVe();
  if (dangDeo == false) {
    vietChu(0, 0, 2, "KHOA");
    vietChu(0, 24, 1, "Hay deo thiet bi");
  } else {
    int oDangNhap = daNhap.length();               // đã nhập 2 số thì đang ở ô số 2 (đếm từ 0)
    vietChu(0, 0, 1, "Nhap mat khau");
    for (int i = 0; i < 4; i++) {
      int x = 14 + i * 28;
      if (i < oDangNhap) {
        vietChu(x, 13, 2, "*");
      } else if (i == oDangNhap) {
        vietChu(x, 13, 2, String(soDangChon));
        oled.fillRect(x - 2, 30, 14, 2, SSD1306_WHITE);          // gạch chân ô đang nhập
      } else {
        vietChu(x, 13, 2, "_");
      }
    }
    vietChu(0, 36, 1, "Nhan:+1 Giu 1s:o tiep");
    if (thoiGianGiu > 700) {
      vietChu(0, 46, 1, "Tha ra: sang o tiep");
    } else {
      vietChu(0, 46, 1, "Giu 3s: quen MK");
    }
  }
  ketThucVe();
}

void xuLyKhoa() {
  if (dangDeo == false) {
    daNhap = "";
    soDangChon = 0;
  } else if (thoiGianGiu >= 3000) {
    daNhap = "";
    soDangChon = 0;
    quenMatKhau();
  } else if (vuaNhan == true) {
    soDangChon = soDangChon + 1;
    if (soDangChon == 10) {
      soDangChon = 0;
    }
  } else if (vuaGiu == true) {
    daNhap = daNhap + String(soDangChon);
    soDangChon = 0;
    if (daNhap.length() == 4) {
      kiemTraMatKhau();
    }
  }

  if (trangThai == KHOA) {                         // vẫn còn khóa thì mới vẽ màn hình khóa
    veManKhoa();
  }
}

// =====================================================================
//  PHẦN 12. SETUP VÀ LOOP
// =====================================================================
unsigned long lucInSerial = 0;

void setup() {
  pinMode(CHAN_COI, OUTPUT);
  digitalWrite(CHAN_COI, HIGH);
  pinMode(CHAN_NUT, INPUT_PULLUP);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(5);

  Wire.begin(0, 1);                                // SDA = GPIO0, SCL = GPIO1
  Wire.setClock(400000);
  oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);

  ghiMPU(0x6B, 0x00);                              // đánh thức MPU6500
  delay(100);
  ghiMPU(0x1C, 0x18);                              // gia tốc: ±16 g
  ghiMPU(0x1B, 0x08);                              // tốc độ quay: ±500 độ/giây
  ghiMPU(0x1A, 0x03);                              // bộ lọc nhiễu
  ghiMPU(0x1D, 0x03);

  while (docMPU(0) == false) {
    hienThongBao("LOI", "MPU6500");
    keuCoi(200);
    delay(1000);
  }
  while (camBienTim.begin(Wire, I2C_SPEED_FAST) == false) {
    hienThongBao("LOI", "MAX30102");
    keuCoi(200);
    delay(1000);
  }
  // độ sáng LED, trung bình 16 mẫu, 2 LED, 400 mẫu/giây, độ rộng xung, dải đo -> còn 25 mẫu/giây
  camBienTim.setup(0x9F, 16, 2, 400, 411, 16384);

  boNho.begin("fallguard");
  matKhau = boNho.getString("pw", "1234");         // chưa từng đổi thì là 1234

  xTaskCreate(chayMang, "mang", 8192, NULL, 1, NULL);            // cho chayMang() chạy song song với loop()
}

void loop() {
  docCamBienTim();
  docNut();

  if (trangThai == KHOA) {
    xuLyKhoa();
  } else if (trangThai == GIAM_SAT) {
    xuLyGiamSat();
  } else {
    xuLyDemNguoc();
  }

  if (millis() - lucInSerial > 1000) {             // mỗi giây in một dòng để theo dõi
    lucInSerial = millis();
    Serial.print("IR=");
    Serial.print(giaTriIR);
    Serial.print(" deo=");
    Serial.print(dangDeo);
    Serial.print(" trangthai=");
    Serial.print(trangThai);
    Serial.print(" nhiptim=");
    Serial.print(nhipTim);
    Serial.print(" spo2=");
    Serial.print(spo2);
    Serial.print(" chatluong=");
    Serial.print(chatLuong);
    Serial.print(" wifi=");
    Serial.print(WiFi.status() == WL_CONNECTED);
    Serial.print(" blynk=");
    Serial.println(Blynk.connected());
  }
  delay(1);
}
