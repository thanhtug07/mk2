# Temp Mail Tool

Windows desktop tool (C++20, MSVC, x64) for temporary / disposable email.
UI matches the reference screenshot: left panel with temporary address,
New / Copy / Delete, 10-minute countdown, steps 1-2-3, Report / Idea / Support;
right panel with Inbox, PUBLIC INBOX banner, Waiting for emails, auto-refresh,
message list, verification-code chips (tap to copy).

## Providers (all free, no API key)

| Provider | Docs | Flow |
|---|---|---|
| Guerrilla Mail | https://www.guerrillamail.com/GuerrillaMailAPI.html | `get_email_address` → `check_email` → `fetch_email` (PHPSESSID cookie, ~60 min expiry) |
| 1secmail | https://www.1secmail.com/api/v1/ | `genRandomMailbox` → `getMessages` → `readMessage` (no expiry, messages ~30 days) |
| mail.tm | https://docs.mail.tm/ | `GET /domains` → `POST /accounts` → `POST /token` → `GET /messages` (Bearer JWT, 8 QPS) |

All endpoints are verified against the official docs above. No offsets or
signatures are involved — this is a network tool, not a game hack.

## Features

- Create a new temporary address (New), copy it (Copy), delete it (X)
- Auto-refresh inbox every 3 s (configurable 2–30 s), manual Refresh
- Click a message to fetch full body; delete individual messages
- Automatic verification-code extraction (4–8 digits) with tap-to-copy chips
- HTML stripping + entity decoding so codes inside HTML mail are found
- Countdown timer (Guerrilla expiry from `s_time_expires`; others show `--:--`)
- Dark ImGui theme matching the screenshot (D3D11)

## Build (Windows, MSVC)

Requirements: Windows 11, Visual Studio 2022 (Desktop C++), CMake 3.20+,
internet access for FetchContent (nlohmann/json + Dear ImGui).

```powershell
cd temp_mail_tool
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\build\Release\TempMailTool.exe
```

Or with the helper script:

```powershell
.\build.bat
```

Dependencies are fetched automatically by CMake — no manual install.
To build as a single exe you can also use `cmake --build build --config Release`
and copy `TempMailTool.exe`.

### Alternative: Python CLI (no build, any OS)

`tools/temp_mail_cli.py` uses the same three APIs with stdlib only.
Use it to test providers on Linux/macOS before building the exe:

```bash
python3 tools/temp_mail_cli.py --provider guerrilla --new --watch
python3 tools/temp_mail_cli.py --provider oneseccmail --new --watch
python3 tools/temp_mail_cli.py --provider mailtm --new --watch
```

To package the CLI as a Windows exe with PyInstaller:

```powershell
pip install pyinstaller
pyinstaller --onefile --noconsole tools\temp_mail_cli.py
```

## Project layout

```
temp_mail_tool/
  CMakeLists.txt          # C++20, FetchContent for json + imgui
  build.bat               # one-click MSVC build
  src/
    main.cpp              # Win32 + D3D11 + ImGui bootstrap
    app.h / app.cpp       # UI + polling thread + state
    models.h              # Mailbox / MailMessage / ProviderKind
    http_client.h/.cpp    # WinHTTP wrapper (no extra deps)
    providers.h/.cpp      # Guerrilla / 1secmail / mail.tm implementations
    code_extractor.h/.cpp # pure logic: code extraction, HTML strip (testable)
    clipboard.h/.cpp      # Win32 clipboard
  tests/
    test_code_extractor.cpp  # isolated unit test (builds on Linux too)
  tools/
    temp_mail_cli.py      # Python CLI, same APIs, stdlib only
```

## Isolated test (pure logic, no Windows needed)

```bash
g++ -std=c++20 -I src src/code_extractor.cpp tests/test_code_extractor.cpp -o /tmp/test_code_extractor
/tmp/test_code_extractor
# PASS: explicit code is / OTP colon / standalone / html / entities / no code
```

## Notes

- Guerrilla is session-based: the PHPSESSID cookie is kept in memory only.
  Restarting the app creates a new address.
- 1secmail has no delete endpoint; mail.tm accounts cannot be deleted via
  the public API. The UI shows the provider error in that case.
- mail.tm rate limit is 8 QPS per IP — the 3 s auto-refresh stays well under it.
- PUBLIC INBOX means anyone can read these addresses. Use for testing only,
  never for important accounts.
