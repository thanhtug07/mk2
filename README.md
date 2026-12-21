# mk2

## Temp Mail Tool

Windows temp-mail desktop app and automatic disposable-inbox watcher. It fetches real provider inboxes through Guerrilla Mail, 1secmail, and mail.tm APIs, then extracts verification codes from new text/HTML messages.

**Windows setup from Git for Windows / PowerShell:**

```powershell
git clone https://github.com/thanhtug07/mk2.git
cd .\mk2\temp_mail_tool
.\setup.bat
```

Requires Git for Windows, Visual Studio 2022 Desktop C++, CMake 3.20+, and network access for CMake dependencies. The installer builds x64 Release, runs available tests, copies the app to `%LOCALAPPDATA%\Programs\TempMailTool`, and creates a Start Menu shortcut. To build/test without installing, run `build.bat`; the checked exe is copied to `dist\TempMailTool.exe`.

**CLI watcher only** (Python 3.10+, no third-party packages, no Visual Studio):

```powershell
cd .\mk2\temp_mail_tool
.\setup-cli.bat
& "$env:LOCALAPPDATA\Programs\TempMailTool\temp-mail-watcher.cmd" --provider 1secmail --new --copy-code
```

For local file hygiene only, `py -3 temp_mail_tool\tools\address_list_audit.py addresses.txt --report address-audit.csv` checks email syntax/duplicates offline and rejects lines with extra fields; it does **not** test whether an account is live. See [`temp_mail_tool/README.md`](temp_mail_tool/README.md) for provider details, setup, tests, and limitations. Public temporary mailboxes are not private; use for testing only.
