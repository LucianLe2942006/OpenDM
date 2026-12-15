# OpenDM — Trình Quản Lý Tải Xuống Nhẹ & Chuẩn Clean-Room cho Windows

**OpenDM** (`v1.0.1`) là trình quản lý tải xuống (Download Manager) viết hoàn toàn từ đầu bằng **C++17 + Win32 API thuần** (`WinHTTP`, `CNG BCrypt`, `Common Controls`), mang phong cách giao diện cổ điển quen thuộc với tông màu Cobalt Blue đặc trưng và tối ưu siêu nhẹ (~15 MB RAM) để chạy mượt từ **Intel Pentium 4 (32-bit x86 + SSE2)** đến các hệ thống **Windows 64-bit** hiện đại.

> **Giấy phép & Bản quyền (`PolyForm Noncommercial License 1.0.0`)**
> - Kho mã nguồn này được cấp phép theo **[PolyForm Noncommercial License 1.0.0](LICENSE)** (`SPDX: PolyForm-Noncommercial-1.0.0`).
> - **Cấm bán & sử dụng thương mại:** Mọi hành vi **bán**, thương mại hóa hoặc phân phối vì mục đích thương mại (kể cả bản gốc hay bản đã sửa đổi) đều **bị cấm và vi phạm bản quyền**.
> - **Chỉnh sửa phải ghi nguồn (Credit):** Bạn được phép tải, sử dụng phi thương mại, chỉnh sửa và chia sẻ lại phi thương mại với điều kiện **bắt buộc giữ nguyên** tệp [LICENSE](LICENSE) và dòng ghi công:
>   `Required Notice: Copyright (c) 2026 Le Nhut Huy — OpenDM (https://github.com/LucianLe2942006/OpenDM)`
> - **Quyền sửa đổi trực tiếp trên repo gốc:** Chỉ chủ sở hữu và **những cộng tác viên (Collaborators) được mời trực tiếp** mới có quyền chỉnh sửa hoặc push vào nhánh `main`. Xem chi tiết tại [NOTICE.md](NOTICE.md).

---

## Tải về bản phát hành (Releases)

Tải phiên bản dựng sẵn mới nhất (**`v1.0.1`**) tại trang **Releases** của repository:

| Tệp phát hành | Kiến trúc / Nền tảng | Mô tả |
| :--- | :--- | :--- |
| `OpenDM-Setup-x64.exe` | Windows 64-bit (`x64`) | Trình cài đặt chuẩn Windows (khuyên dùng, không cần quyền Admin) |
| `OpenDM-Setup-x86.exe` | Windows 32-bit (`Pentium 4+ / x86`) | Trình cài đặt tương thích ngược máy 32-bit / Pentium 4 SSE2 |
| `OpenDM-Extension-Chrome-Edge-Store.zip` | Chrome / Edge / Brave / Cốc Cốc | Gói tiện ích mở rộng MV3 cho trình duyệt nhân Chromium |
| `OpenDM-Extension-Firefox-AMO.zip` | Mozilla Firefox (`>= 109`) | Gói tiện ích mở rộng MV3 cho Firefox |

- **Chế độ Portable**: Tạo tệp rỗng `portable.flag` cùng thư mục với `OpenDM.exe` để lưu toàn bộ cấu hình và danh sách tải vào thư mục `data\`.
- **Bộ cài đặt Setup** tự động giải nén vào `%LOCALAPPDATA%\Programs\OpenDM`, tạo shortcut Desktop & Start Menu, đăng ký Apps & Features (`Uninstall.exe`), giữ nguyên dữ liệu khi cập nhật, và tự động đăng ký Browser Native Host (`OpenDMHost.exe`).

---

## Tính năng nổi bật

- **Động cơ tải đa luồng thông minh (`Dynamic Multi-Segment Engine`)**:
  - Tự động chia nhỏ tệp thành `1–32` phân đoạn song song với **work-stealing** (luồng xong sớm tự chia đôi phần còn lại của luồng đang chạy chậm).
  - Pre-allocate tệp `.opendm.part` dùng chung, mỗi luồng ghi độc lập đúng offset byte; tự kiểm tra `ETag` / `If-Range` khi nối lại; tự fallback về 1 luồng nếu server không hỗ trợ `Range`.
  - Hỗ trợ **Giới hạn kết nối theo tên miền** (`Host connection rules`), **Đăng nhập trang web** (`Site Logins`), **Speed Limiter** toàn cục hoặc theo từng tệp, và **Pause / Resume bền vững** lưu trạng thái segment nguyên tử qua `state.json`.
- **Tải Media & Stream HLS (`.m3u8`)**:
  - Hỗ trợ HLS Master/Media Playlist, giải mã **AES-128-CBC** qua Windows CNG (`bcrypt.dll`) và ghép nối hoàn chỉnh.
  - Hộp thoại tải media tách riêng **Định dạng** (`MP4 Video`, `M4A Audio`, `MP3 Audio`) và **Chất lượng** (`Best`, `1080p`, `720p`, `480p`, `360p`); hỗ trợ tải đa luồng media, lưu link trực tiếp media và nhận diện trùng lặp theo định dạng/chất lượng.
- **Giao diện Win32 phong cách Cobalt Blue cổ điển**:
  - **Cửa sổ chính (`MainWindow`)**: Thanh công cụ `32×32` clean-room sắc nét (`Add URL`, `Resume`, `Stop`, `Stop All`, `Delete`, `Delete Completed`, `Options`, `Scheduler`, `Start/Stop Queue`, `Site Grabber`, `Speed Limit`), cây danh mục có biểu tượng theo từng loại tệp, thanh `Categories` & `Search...` đối xứng, bảng `8` cột kèm icon loại tệp `16×16` và thanh tiến trình inline.
  - **Progress Window 3 tab**: `Download status` (thanh tiến trình tổng double-buffered có `%` căn giữa + thanh phân đoạn màu Cobalt Blue 2 tông + biểu đồ tốc độ trực tiếp + danh sách kết nối), `Speed Limiter`, và `Options on completion` (mở tệp / thoát OpenDM / Sleep / Shutdown).
  - **Hộp thoại thông minh**: `Download File Info` hiển thị icon xem trước `48×48` cập nhật theo phân loại/định dạng, hộp thoại xác nhận xóa kiểu IDM cho phép chọn xóa khỏi danh sách hoặc xóa cả tệp trên ổ đĩa, Batch Download (`[01-99]`, `[a-z]`), Nhập/Xuất `.ef2` & `.txt`, Scheduler & Queues, Site Grabber, và kiểm tra toàn vẹn **MD5 / SHA-1 / SHA-256** trong Properties.
  - Hỗ trợ **Light / Dark / System theme**, chế độ **Liquid Glass** tùy chọn trên Windows 10/11, song ngữ **Tiếng Việt / English**, và hiển thị nét ở mọi mức scale **Per-Monitor V2 High-DPI**.
- **Tích hợp trình duyệt toàn diện (MV3 Extension)**:
  - Bắt link tải tự động (giữ `Alt` để bỏ qua), nút nổi tải nhanh video/audio đa định dạng trên trang media, menu chuột phải (`Download with OpenDM`, `Download all links`), giao tiếp an toàn với `OpenDMHost.exe` qua Native Messaging + Named Pipe `\\.\pipe\OpenDM_IPC_v1`.

---

## Yêu cầu hệ thống

- **Hệ điều hành**: Windows 7 SP1 / Windows 8.1 / Windows 10 / Windows 11.
- **CPU `x86` (32-bit)**: Hỗ trợ từ **Intel Pentium 4 (SSE2)** trở lên (`-m32 -march=pentium4 -msse2 -mno-sse3`).
- **CPU `x64` (64-bit)**: Bộ xử lý `x86-64`.
- **Phụ thuộc runtime**: **Không** cần cài Visual C++ Redistributable hay .NET (liên kết tĩnh hoàn toàn thư viện C/C++).

---

## Tự biên dịch & Kiểm thử từ mã nguồn

Dự án biên dịch bằng `w64devkit` portable đặt tại `tools\x64` và `tools\x86` (hoặc MinGW-w64 GCC tương thích hỗ trợ C++17):

```powershell
# Biên dịch toàn bộ x64, x86 (Pentium 4) và gói extension Store
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Arch all

# Hoặc biên dịch riêng từng kiến trúc
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Arch x64
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Arch x86
```

Sản phẩm sau build nằm trong `build\x64\`, `build\x86\` và `build\store\`:
- `OpenDM-Setup-x64.exe` / `OpenDM-Setup-x86.exe` — Trình cài đặt chuẩn Windows
- `OpenDM.exe` — Ứng dụng chính
- `OpenDMHost.exe` — Native Messaging Host
- `OpenDMTests.exe` — Bộ kiểm thử tự động engine & IPC
- `build\store\OpenDM-Extension-*.zip` — Bộ extension sạch đóng gói sẵn cho Store

### Chạy kiểm thử tự động

```powershell
# Chạy 12 nhóm kiểm thử trên cả x64 và x86
python -u tests\run_tests.py

# Kiểm tra khởi tạo GUI + IPC nhanh
build\x64\OpenDM.exe --smoke-test
build\x86\OpenDM.exe --smoke-test
```

---

## Cài đặt Extension trình duyệt

1. Chạy `OpenDM-Setup-x64.exe` (hoặc `OpenDM-Setup-x86.exe`) để cài ứng dụng và tự động đăng ký Native Host cho Chrome, Edge, Brave, Cốc Cốc, Firefox.
2. Tại màn hình hoàn tất cài đặt, bấm nút trình duyệt bạn sử dụng để mở trang Tiện ích (`Extensions`) kèm cửa sổ Explorer bôi xanh sẵn thư mục `extension\`.
3. Bật **Developer mode (Chế độ dành cho nhà phát triển)** rồi kéo-thả thư mục `extension\` vào trang Tiện ích.

*(Dành cho bản Portable: chạy `powershell -ExecutionPolicy Bypass -File .\scripts\install-browser-integration.ps1`; thêm `-Uninstall` để gỡ đăng ký. Chi tiết đóng gói Store xem tại [docs/STORE-PUBLISH-GUIDE.md](docs/STORE-PUBLISH-GUIDE.md).)*

---

## Đóng góp, Ghi công & Quyền truy cập mã nguồn

- Dự án phát hành theo **[PolyForm Noncommercial License 1.0.0](LICENSE)** (**phi thương mại** — không cho phép bán, bắt buộc giữ dòng credit `Required Notice:` trong [NOTICE.md](NOTICE.md) khi chia sẻ hoặc chỉnh sửa).
- Nhánh mặc định `main` được bảo vệ; **chỉ chủ sở hữu và các Collaborator được mời trực tiếp** qua GitHub mới có quyền chỉnh sửa hoặc hợp nhất code vào repository này.
- Mọi đóng góp từ bên ngoài nếu chưa được mời làm cộng tác viên sẽ không được merge trực tiếp. Xem đầy đủ điều khoản tại [LICENSE](LICENSE) và [NOTICE.md](NOTICE.md).
