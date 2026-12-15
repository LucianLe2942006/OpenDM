# Hướng dẫn Đưa Extension lên Store để Người Dùng Cài Kiểu 1-Click (Không cần Developer Mode)

Nếu bạn muốn người dùng phổ thông cài **OpenDM-Setup.exe** xong là Chrome / Edge tự bật thông báo **"Bật tiện ích OpenDM Integration"** ngay lập tức (giống hệt cơ chế của IDM, hoàn toàn không phải bật Developer Mode hay kéo-thả), bạn chỉ cần đăng extension lên Store một lần duy nhất bằng các gói đã được tạo sẵn trong `build\store\`:

- `build\store\OpenDM-Extension-Chrome-Edge-Store.zip` (dùng cho **Microsoft Edge Add-ons** và **Chrome Web Store**)
- `build\store\OpenDM-Extension-Firefox-AMO.zip` (dùng cho **Mozilla Firefox Add-ons**)

---

## 1. Đăng lên Microsoft Edge Add-ons (**Miễn phí \$0**)
1. Truy cập [Partner Center — Microsoft Edge](https://partner.microsoft.com/en-us/dashboard/microsoftedge/overview) và đăng nhập tài khoản Microsoft (đăng ký developer Edge hoàn toàn miễn phí).
2. Nhấn **Create new extension** → tải lên file `build\store\OpenDM-Extension-Chrome-Edge-Store.zip`.
3. Điền mô tả, chọn **Submit**. Sau khi Microsoft duyệt xong (thường 1–3 ngày), bạn copy **Extension ID** (32 ký tự chữ thường) từ trang dashboard của Edge.

---

## 2. Đăng lên Firefox Add-ons / AMO (**Miễn phí \$0**)
1. Truy cập [Firefox Add-on Developer Hub](https://addons.mozilla.org/developers/).
2. Nhấn **Submit a New Add-on** → tải lên file `build\store\OpenDM-Extension-Firefox-AMO.zip` (đã cấu hình sẵn `opendm@local`).
3. Người dùng Firefox có thể cài trực tiếp bằng 1 cú bấm trên trang Add-on hoặc qua link `.xpi`.

---

## 3. Đăng lên Chrome Web Store (**\$5 phí xác minh 1 lần** — dùng chung cho Chrome, Brave, Cốc Cốc)
1. Truy cập [Chrome Web Store Developer Dashboard](https://chrome.google.com/webstore/devconsole).
2. Nhấn **New Item** → tải lên cùng file `build\store\OpenDM-Extension-Chrome-Edge-Store.zip`.
3. Điền mô tả lý do dùng quyền (`downloads`, `nativeMessaging`, `webRequest`) → **Submit for Review**.
4. Sau khi được duyệt, copy **Extension ID** (32 ký tự trên thanh URL của Chrome Web Store).

---

## 4. Kích hoạt chế độ 1-Click trong Bộ Cài Đặt `OpenDM-Setup`
Sau khi có Store ID từ Chrome Web Store và/hoặc Edge Add-ons, mở tệp:
- `src\common\browser_integration.h`

Điền 2 ID vào:
```cpp
inline constexpr const char* kOpenDMChromeStoreId = "<32_KY_TU_CHROME_STORE_ID>";
inline constexpr const char* kOpenDMEdgeStoreId   = "<32_KY_TU_EDGE_STORE_ID>";
```

Chạy lại:
```powershell
.\build.ps1 -Arch all
```

Từ lúc này:
- `OpenDM-Setup-x64.exe` và `OpenDM-Setup-x86.exe` sẽ tự ghi thêm Registry `External Extensions` (`update_url`) cho **Chrome, Edge, Brave, Cốc Cốc** và thêm Store ID vào `allowed_origins` của `OpenDMHost.exe`.
- Khi người dùng chạy `OpenDM-Setup` rồi mở trình duyệt, Chrome/Edge sẽ tự tải extension chính chủ từ Store và hiện nút **Enable extension / Bật tiện ích** — chỉ cần **1 cú click**, không cần Developer Mode!
- Khi người dùng chạy **Uninstall OpenDM**, bộ gỡ sẽ tự dọn sạch toàn bộ khóa Registry Store này.
