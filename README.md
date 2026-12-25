# ESP32 G-Nav — App Dẫn Đường BLE cho Android & iOS + Firmware ESP32-C3 ST7789

Giải pháp trọn bộ dẫn đường OpenStreetMap + OSRM kết nối trực tiếp màn hình **ESP32-C3 Super Mini + LCD 1.54" ST7789 (240x240)** qua **Bluetooth BLE chuẩn Nordic UART** (không cần bật Wi-Fi / Hotspot).

## Cấu trúc thư mục

- `pubspec.yaml` & `lib/main.dart` — Mã nguồn ứng dụng **Flutter** dùng chung cho cả **Android** và **iOS**:
  - Bản đồ OpenStreetMap chuyển đổi nền **Tối / Sáng** (đồng bộ trực tiếp sang Mini-Map trên LCD).
  - Tìm kiếm địa chỉ Việt Nam qua **Nominatim** (gợi ý tự động) hoặc **chạm trực tiếp lên bản đồ** để chọn đích.
  - Định tuyến **OSRM** theo từng ngã rẽ, tự động đếm khoảng cách thực tế qua GPS (`< 25m` tự nhảy ngã rẽ kế tiếp), đo tốc độ `km/h` theo thời gian thực.
  - Nút đổi biển giới hạn tốc độ (`OFF / 40 / 50 / 60 / 80`), nút cảnh báo **Camera**, chế độ **Chạy thử** mô phỏng, giữ sáng màn hình (**Wakelock**) và truyền gói tin BLE 20-byte theo hàng đợi tuần tự.
- `android/app/src/main/AndroidManifest.xml` & `ios/Runner/Info.plist` — Đã khai báo đầy đủ quyền Bluetooth BLE & GPS chạy nền (`bluetooth-central`, `location`).
- `firmware/esp32_c3_gnav/esp32_c3_gnav.ino` — Code nạp cho **ESP32-C3 Super Mini** trên Arduino IDE (giao diện HUD chia đôi kiểu G-Navigation + màn hình chờ **đầy đủ 30 biểu cảm Mochi**, 9 chế độ màu mắt, tự đổi mỗi 8 giây và phản ứng Vui/Buồn khi nối/ngắt BLE).
- `web_ble/index.html` — Bản Web Bluetooth dự phòng (chạy không cần cài đặt qua Chrome trên Android hoặc ứng dụng **Bluefy** trên iPhone khi host trên HTTPS / GitHub Pages).
- `.github/workflows/build.yml` — Tự động biên dịch trên đám mây xuất ra cả 2 file cài đặt:
  - **Android:** `esp32_gnav_android.apk` (`app-release.apk`)
  - **iOS:** `esp32_gnav_ios_unsigned.ipa` (cài qua Sideloadly hoặc AltStore)

---

## Giao thức Bluetooth BLE (Nordic UART)

- **Tên thiết bị:** `ESP32_LCD`
- **Service UUID:** `6e400001-b5a3-f393-e0a9-e50e24dcca9e`
- **RX Characteristic:** `6e400002-b5a3-f393-e0a9-e50e24dcca9e`
- **TX Characteristic:** `6e400003-b5a3-f393-e0a9-e50e24dcca9e`
- **Gói tin (`\n` kết thúc):**
  - Cập nhật HUD: `N|<dir 0..7>|<dist>|<road_ascii>|<spd>|<lim>|<eta>|<dur>|<cam 0/1>\n`
  - Dừng dẫn đường (về mắt Mochi): `S\n`
  - Đổi giao diện Mini-Map: `T|1\n` (Tối) / `T|0\n` (Sáng)
  - Chọn biểu cảm Mochi (tắt tự đổi): `M|<0..29>\n`
  - Bật tự động đổi biểu cảm Mochi: `M|A\n`
  - Đổi màu mắt Mochi (`0` = tự động theo cảm xúc): `C|<0..8>\n`

---

## 1. Cách lấy file `.apk` (Android) và `.ipa` (iOS) để tải về điện thoại

Vì máy Windows hiện tại chưa cài sẵn Flutter/Android SDK và Apple yêu cầu macOS + Xcode để biên dịch iOS, toàn bộ quá trình build đã được tự động hóa qua **GitHub Actions**:

1. Tạo một repository **Public** mới trên GitHub (ví dụ tên `esp32_gnav`, **không** tích thêm README để push thẳng).
2. Chạy lệnh đẩy code lên GitHub trong thư mục dự án:
   ```powershell
   git remote add origin https://github.com/<TEN_GITHUB_CUA_BAN>/esp32_gnav.git
   git push -u origin main
   ```
3. Mở trang GitHub repository của bạn → vào mục **Actions**:
   - Đợi khoảng **5–8 phút** để 2 tiến trình **Build Android APK** và **Build iOS IPA (Unsigned)** chạy xong dấu tích xanh.
4. Tải ứng dụng về điện thoại:
   - **Cách nhanh nhất (trực tiếp trên điện thoại):** Mở mục **Releases** bên phải trang GitHub (`.../releases/tag/latest`) để bấm tải thẳng `esp32_gnav_android.apk` hoặc `esp32_gnav_ios_unsigned.ipa`.
   - **Hoặc tải từ tab Actions:** Bấm vào lượt chạy vừa xong → kéo xuống mục **Artifacts** cuối trang để tải `esp32-gnav-android-apk` và `esp32-gnav-ios-ipa`.

---

## 2. Cách cài đặt lên điện thoại

### Android
- Tải file `esp32_gnav_android.apk` (hoặc `app-release.apk`) về máy → bấm mở để cài đặt (cho phép cài từ nguồn không xác định nếu máy hỏi).
- Mở app **ESP32 G-Nav**, cấp quyền **Vị trí (GPS)** và **Thiết bị lân cận (Bluetooth)** → bấm **Noi LCD**.

### iPhone (iOS)
- **Cách 1 — Cài file `.ipa` native:**
  1. Cài **Sideloadly** (hoặc **AltStore**) trên máy tính Windows, cắm cáp kết nối iPhone.
  2. Kéo file `esp32_gnav_ios_unsigned.ipa` vào Sideloadly, nhập Apple ID miễn phí rồi bấm **Start**.
  3. Trên iPhone: vào **Cài đặt → Cài đặt chung → Quản lý VPN & Thiết bị** → bấm **Tin cậy** Apple ID; bật **Chế độ nhà phát triển (Developer Mode)** trong **Quyền riêng tư & Bảo mật** nếu iOS yêu cầu. *(Lưu ý: Apple ID miễn phí cần ký lại sau mỗi 7 ngày).*
- **Cách 2 — Dùng bản Web Bluetooth (không lo hết hạn 7 ngày):**
  - Bật **GitHub Pages** cho repository (chọn thư mục `/` hoặc mở file `web_ble/index.html` qua GitHub Pages) → tải app **Bluefy – Web BLE Browser** miễn phí trên App Store → mở link web để kết nối thẳng với `ESP32_LCD`.

---

## 3. Nạp code cho mạch ESP32-C3 Super Mini

1. Mở file `firmware/esp32_c3_gnav/esp32_c3_gnav.ino` bằng **Arduino IDE**.
2. Cài đặt 2 thư viện trong Library Manager: **Adafruit GFX Library** và **Adafruit ST7789 and ST7735 Library**.
3. Chọn mạch **ESP32C3 Dev Module** (`USB CDC On Boot: Enabled` nếu cần xem Serial) → bấm **Upload** (bản BLE thuần này gọn nhẹ, nạp vừa ngay phân vùng **Default 4MB with spiffs (1.2MB APP)** mà không bị tràn bộ nhớ).
4. **Sơ đồ chân nối ST7789 1.54" (240x240):**
   - `SCL (SCLK)` → GPIO `4`
   - `SDA (MOSI)` → GPIO `6`
   - `CS` → GPIO `7` *(đổi `#define TFT_CS -1` nếu màn 7 chân không có CS)*
   - `DC` → GPIO `3`
   - `RES (RST)` → GPIO `10`
   - `Nút BOOT` (GPIO `9`):
     - Bấm **1 lần**: Xoay màn hình (lưu Flash)
     - Bấm **2 lần**: Đổi nền Mini-Map Tối/Sáng (lưu Flash)
     - Bấm **3 lần**: Biểu cảm Mochi kế tiếp (tắt tự đổi)
     - Bấm **4 lần**: Bật/tắt tự động đổi biểu cảm Mochi (8s/lần, phản ứng Vui/Buồn khi nối/ngắt BLE)
     - Bấm **5+ lần**: Màu mắt Mochi kế tiếp (`0` = tự động, `1..8` = Cyan/Trắng/Hồng/Vàng/Đỏ/Xanh lá/Tím/Cam)
     - Nhấn giữ **0.7 giây**: Bật/tắt Demo HUD (6 bước mẫu)
5. **Danh sách 30 biểu cảm Mochi (`0..29`):**
   `0` Binh thuong, `1` Vui ve, `2` Cuoi tit, `3` Yeu, `4` Hon gio, `5` Tuc gian, `6` Cuong no, `7` Buon ba, `8` Khoc rong, `9` Buon ngu, `10` Ngu say, `11` Nhay mat, `12` Ngac nhien, `13` So hai, `14` Nghi ngo, `15` Boi roi, `16` Chong mat, `17` Ngau, `18` Nhac, `19` Me tien, `20` Long lanh, `21` Ngai, `22` Met moi, `23` Race, `24` Suy nghi, `25` Tinh nghich, `26` Lanh, `27` Loading, `28` Sac pin, `29` Thien than.
