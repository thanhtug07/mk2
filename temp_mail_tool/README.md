# Temp Mail Tool

Ứng dụng Windows x64 và CLI theo dõi hộp thư tạm, tự tải thư mới, trích mã OTP/verification code và có thể tự chép mã đầu tiên vào clipboard. Mã mới trong GUI xuất hiện ở danh sách inbox mà không cần mở thư thủ công.

## Có gì trong bản cập nhật

- GUI Win32 + Direct3D 11 + Dear ImGui, giao diện tối theo ảnh tham chiếu.
- Tạo hộp thư và tự polling; mặc định 5 giây/lần, chỉnh được 2–30 giây.
- Tự tải tối đa 5 thư chưa đọc mỗi lượt để hạn chế vượt giới hạn API, rồi quét cả text và HTML.
- Mã 4–8 chữ số hiển thị thành nút bấm; bấm để copy.
- CLI watcher độc lập, dùng Python standard library; có lưu session tùy chọn, JSONL và tự copy mã.
- Worker thread có vòng đời được quản lý; không còn detached worker giữ con trỏ App khi đóng cửa sổ.
- `build.bat` cấu hình, build GUI + test, chạy CTest và kiểm tra exe ở `dist\TempMailTool.exe`.
- GitHub Actions tạo MSI x64 bằng WiX 4, artifact `TempMailTool-msi-x64` (lưu 14 ngày); MSI có wizard cài đặt, shortcut Start Menu và cài app vào `Program Files\TempMailTool`.
- `setup.bat` build và cài GUI vào `%LOCALAPPDATA%\Programs\TempMailTool`, tạo shortcut Start Menu.
- `setup-cli.bat` cài watcher và công cụ audit định dạng ngoại tuyến, không cần Visual Studio/CMake.

## Nhà cung cấp email

| Provider | API | Cách tạo và đọc inbox |
|---|---|---|
| Guerrilla Mail | `https://api.guerrillamail.com/ajax.php` | `get_email_address` → session cookie/`sid_token` → `get_email_list` → `fetch_email` |
| 1secmail | `https://www.1secmail.com/api/v1/` | `genRandomMailbox` → `getMessages` → `readMessage` |
| mail.tm | `https://api.mail.tm` | `GET /domains` → `POST /accounts` → `POST /token` → `GET /messages`/`GET /messages/{id}` |

Các endpoint được hiện thực theo API công khai. Tình trạng truy cập có thể thay đổi theo nhà cung cấp, IP hoặc giới hạn sử dụng; ứng dụng báo lỗi HTTP/mạng thay vì giả lập email. Chu kỳ polling mặc định 5 giây; mail.tm giới hạn 8 request/giây.

> Hộp thư tạm có thể công khai và người khác có thể đọc được. Chỉ dùng để thử nghiệm; không nhận thư cá nhân, mật khẩu, tài khoản quan trọng hay dữ liệu nhạy cảm.

## Cài GUI trên Windows từ Git for Windows

### Cần cài trước

- Git for Windows
- Visual Studio 2022 với workload **Desktop development with C++** và MSVC x64
- CMake 3.20 trở lên
- Kết nối mạng để CMake lấy Dear ImGui và nlohmann/json từ GitHub

### PowerShell

```powershell
git clone https://github.com/thanhtug07/mk2.git
cd .\mk2\temp_mail_tool
.\setup.bat
```

Sau khi thành công, mở **Start Menu → Temp Mail Tool**. File được cài tại:

```text
%LOCALAPPDATA%\Programs\TempMailTool\TempMailTool.exe
```

Script cài đặt tự kiểm tra Git, CMake và Visual Studio 2022; cấu hình/build x64 Release; copy exe và tạo shortcut. Có thể gọi PowerShell trực tiếp thay cho `.bat`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\setup.ps1
```

### Git Bash

```bash
git clone https://github.com/thanhtug07/mk2.git
cd mk2/temp_mail_tool
cmd.exe /c setup.bat
```

### Chỉ cài watcher CLI

Nếu chưa có Visual Studio/CMake nhưng đã cài Python 3.10+, cài CLI riêng:

```powershell
cd .\mk2\temp_mail_tool
.\setup-cli.bat
```

Chạy watcher đã cài:

```powershell
& "$env:LOCALAPPDATA\Programs\TempMailTool\temp-mail-watcher.cmd" --provider 1secmail --new --copy-code
& "$env:LOCALAPPDATA\Programs\TempMailTool\temp-mail-audit.cmd" .\addresses.txt --report .\address-audit.csv
```

## Dùng watcher trực tiếp

Không cần package Python bên thứ ba. Từ thư mục `temp_mail_tool`:

```powershell
# Tạo địa chỉ Guerrilla Mail mới và theo dõi đến khi nhấn Ctrl+C
py -3 .\tools\temp_mail_watcher.py --provider guerrilla --new

# Dùng 1secmail, tự copy mã đầu tiên, ghi sự kiện vào JSONL, dừng sau 10 phút
py -3 .\tools\temp_mail_watcher.py --provider 1secmail --new --copy-code --output .\inbox.jsonl --timeout 600

# Dùng mail.tm; lưu session để có thể tiếp tục ở lần chạy sau
py -3 .\tools\temp_mail_watcher.py --provider mailtm --new --session-file "$env:USERPROFILE\mail-session.json" --copy-code

# Chỉ kiểm tra một lần / dùng địa chỉ 1secmail có sẵn
py -3 .\tools\temp_mail_cli.py --provider 1secmail --address name@1secmail.com --once
```

`temp_mail_watcher.py` mặc định bật watch mode; `temp_mail_cli.py` mặc định kiểm tra một lần. Tùy chọn CLI: `--interval 2..300`, `--timeout`, `--show-body`, `--jsonl`, `--output`, `--copy-code`. Lệnh hỗ trợ alias `oneseccmail` cho `1secmail` và `mail.tm` cho `mailtm`.

`--session-file` lưu cookie Guerrilla hoặc mật khẩu ngẫu nhiên mail.tm để đăng nhập lại. File này cho phép truy cập inbox tương ứng; giữ riêng tư, không commit/chia sẻ. Bearer token mail.tm ngắn hạn chỉ giữ trong RAM và không ghi vào session file.

## Audit file địa chỉ ngoại tuyến

Công cụ này chỉ kiểm tra cú pháp, dòng trùng và dòng có thêm trường; **không gọi mạng, không đăng nhập và không thể xác định mailbox live/dead**. Chỉ nhận một địa chỉ thuần trên mỗi dòng. Dòng có dấu phân tách/trường bổ sung sẽ bị từ chối. Báo cáo CSV chỉ chứa số dòng và trạng thái, không ghi email hoặc trường bí mật.

```powershell
py -3 .\tools\address_list_audit.py .\examples\demo-addresses.txt --report .\address-audit.csv
py -3 .\tools\address_list_audit.py .\addresses.txt --report .\address-audit.csv
```

File mẫu chỉ dùng domain `.test` dành cho kiểm thử, không phải mailbox thật. Các trạng thái `FORMAT_OK_NOT_VERIFIED`, `INVALID_FORMAT`, `DUPLICATE`, `REJECTED_EXTRA_FIELDS` chỉ nói về định dạng. Sau khi cài CLI, dùng `temp-mail-audit.cmd <file> --report <csv>`.

## Build thủ công (Windows/MSVC)

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target TempMailTool
.\build\Release\TempMailTool.exe
```

Hoặc chạy `build.bat`: script build GUI và test C++, chạy các test sẵn có, rồi copy exe đã kiểm tra sang `dist\TempMailTool.exe`. `setup.bat` là lựa chọn cài đặt đầy đủ.

## Tạo MSI

Để tạo MSI thủ công sau khi build (cần .NET SDK và WiX 4.0.5):

```powershell
dotnet tool install --global wix --version 4.0.5
.\package-msi.ps1
```

MSI đầu ra: `dist\TempMailTool.msi`; app được cài vào `Program Files\TempMailTool` và tạo shortcut Start Menu.

## Kiểm tra

Python tests và logic trích mã chạy không cần Windows hoặc gọi API thật:

```powershell
py -3 -m unittest discover -s tests -p "test_*.py" -v
```

Với g++ trên Linux/macOS:

```bash
g++ -std=c++20 -I src src/code_extractor.cpp tests/test_code_extractor.cpp -o /tmp/test_code_extractor
/tmp/test_code_extractor
```

CMake cấu hình trên Linux/macOS để chạy test thuần; target GUI chỉ build trên Windows:

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

## Cấu trúc

```text
temp_mail_tool/
  CMakeLists.txt
  setup.bat / setup.ps1          # build + cài GUI cho Windows
  setup-cli.bat / setup-cli.ps1  # cài CLI watcher riêng
  build.bat                     # build GUI + tests, kiểm tra và copy exe vào dist/
  package-msi.ps1                # đóng gói MSI bằng WiX 4
  installer/                     # WiX MSI source và product config
  run_watcher.bat               # chạy watcher tại thư mục project
  src/                           # GUI, WinHTTP và 3 provider
  tools/temp_mail_cli.py         # CLI đầy đủ (stdlib)
  tools/temp_mail_watcher.py     # entrypoint watch mode
  tools/address_list_audit.py    # audit cú pháp ngoại tuyến, không đăng nhập
  tests/                         # C++ và Python offline tests
```
