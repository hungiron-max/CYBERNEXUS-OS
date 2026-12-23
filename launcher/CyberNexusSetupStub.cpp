#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <netfw.h>
#include <oleauto.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

const wchar_t* kUninstallRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CyberNexusPOS";
const wchar_t* kCyberNexusRegKey = L"Software\\CyberNexus";

std::wstring toLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

// Direct CreateProcessW launcher (0% CMD, 0% PowerShell)
bool runHiddenProcessDirect(const std::wstring& cmdLine, const std::wstring& workDir = L"") {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdLine;
    BOOL ok = CreateProcessW(
        nullptr, cmd.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr,
        workDir.empty() ? nullptr : workDir.c_str(), &si, &pi
    );
    if (!ok) return false;
    WaitForSingleObject(pi.hProcess, 300000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return exitCode == 0;
}

// Pure Win32 Toolhelp32 API process terminator (0% taskkill, 0% CMD)
void terminateProcessesByNames(const std::vector<std::wstring>& exeNames) {
    std::vector<std::wstring> lowerNames;
    for (const auto& n : exeNames) lowerNames.push_back(toLowerW(n));

    DWORD selfPid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == selfPid) continue;
            std::wstring procName = toLowerW(pe.szExeFile);
            for (const auto& target : lowerNames) {
                if (procName == target) {
                    HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                    if (hProc) {
                        TerminateProcess(hProc, 0);
                        WaitForSingleObject(hProc, 3000);
                        CloseHandle(hProc);
                    }
                    break;
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

// Pure Windows Firewall COM API (INetFwPolicy2 — 0% netsh, 0% CMD, 0% PowerShell)
void removeFirewallRuleCom(const wchar_t* ruleName) {
    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool needUninit = SUCCEEDED(hrCom);
    INetFwPolicy2* pPolicy = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2), reinterpret_cast<void**>(&pPolicy))) && pPolicy) {
        INetFwRules* pRules = nullptr;
        if (SUCCEEDED(pPolicy->get_Rules(&pRules)) && pRules) {
            BSTR bName = SysAllocString(ruleName);
            if (bName) {
                pRules->Remove(bName);
                SysFreeString(bName);
            }
            pRules->Release();
        }
        pPolicy->Release();
    }
    if (needUninit) CoUninitialize();
}

void ensureFirewallRuleCom(const wchar_t* ruleName, const wchar_t* portStr) {
    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool needUninit = SUCCEEDED(hrCom);
    INetFwPolicy2* pPolicy = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2), reinterpret_cast<void**>(&pPolicy))) && pPolicy) {
        INetFwRules* pRules = nullptr;
        if (SUCCEEDED(pPolicy->get_Rules(&pRules)) && pRules) {
            BSTR bName = SysAllocString(ruleName);
            if (bName) {
                pRules->Remove(bName);
                INetFwRule* pRule = nullptr;
                if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwRule), reinterpret_cast<void**>(&pRule))) && pRule) {
                    BSTR bPorts = SysAllocString(portStr);
                    BSTR bDesc = SysAllocString(L"CyberNexus OS LAN/POS Service");
                    pRule->put_Name(bName);
                    if (bDesc) pRule->put_Description(bDesc);
                    pRule->put_Protocol(NET_FW_IP_PROTOCOL_TCP);
                    if (bPorts) pRule->put_LocalPorts(bPorts);
                    pRule->put_Direction(NET_FW_RULE_DIR_IN);
                    pRule->put_Action(NET_FW_ACTION_ALLOW);
                    pRule->put_Profiles(NET_FW_PROFILE2_ALL);
                    pRule->put_Enabled(VARIANT_TRUE);
                    pRules->Add(pRule);
                    if (bPorts) SysFreeString(bPorts);
                    if (bDesc) SysFreeString(bDesc);
                    pRule->Release();
                }
                SysFreeString(bName);
            }
            pRules->Release();
        }
        pPolicy->Release();
    }
    if (needUninit) CoUninitialize();
}

std::wstring readAppVersionFromManifest(const fs::path& installDir) {
    fs::path mf = installDir / L"build_manifest.json";
    if (!fs::exists(mf)) return L"2.9.4";
    std::ifstream ifs(mf);
    if (!ifs) return L"2.9.4";
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    size_t pos = content.find("\"app_version\"");
    if (pos == std::string::npos) return L"2.9.4";
    pos = content.find(':', pos);
    if (pos == std::string::npos) return L"2.9.4";
    size_t q1 = content.find('"', pos + 1);
    if (q1 == std::string::npos) return L"2.9.4";
    size_t q2 = content.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1) return L"2.9.4";
    std::wstring ver = utf8ToWide(content.substr(q1 + 1, q2 - q1 - 1));
    return ver.empty() ? L"2.9.4" : ver;
}

std::wstring readRegString(HKEY root, const wchar_t* subKey, const wchar_t* name) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return L"";
    DWORD type = 0;
    DWORD cb = 0;
    std::wstring out;
    if (RegQueryValueExW(hKey, name, nullptr, &type, nullptr, &cb) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && cb >= sizeof(wchar_t)) {
        std::wstring buf(cb / sizeof(wchar_t), L'\0');
        if (RegQueryValueExW(hKey, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &cb) == ERROR_SUCCESS) {
            while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
            out = buf;
        }
    }
    RegCloseKey(hKey);
    return out;
}

bool detectExistingInstall(const fs::path& dir, const fs::path& regDir, const std::wstring& regVer, std::wstring& outVer) {
    std::error_code ec;
    if (!fs::exists(dir, ec)) return false;
    bool hasFiles =
        fs::exists(dir / L"database" / L"store_local.db", ec) ||
        fs::exists(dir / L"cybernexus_slave.exe", ec) ||
        fs::exists(dir / L"CyberNexus_Control_Center.exe", ec) ||
        fs::exists(dir / L"cybernexus_master.exe", ec);
    bool matchesReg = (!regDir.empty() && toLowerW(dir.lexically_normal().wstring()) == toLowerW(regDir.lexically_normal().wstring()));
    if (!hasFiles && !matchesReg) return false;

    outVer.clear();
    if (fs::exists(dir / L"build_manifest.json", ec)) {
        outVer = readAppVersionFromManifest(dir);
    }
    if (outVer.empty() && fs::exists(dir / L"version.txt", ec)) {
        std::ifstream vfs(dir / L"version.txt");
        std::string line;
        if (std::getline(vfs, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
            outVer = utf8ToWide(line);
        }
    }
    if (outVer.empty()) outVer = regVer;
    return true;
}

void writeRegString(HKEY hKey, const wchar_t* name, const std::wstring& val) {
    RegSetValueExW(
        hKey, name, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(val.c_str()),
        static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t))
    );
}

void writeRegDword(HKEY hKey, const wchar_t* name, DWORD val) {
    RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
}

void registerWindowsUninstaller(const fs::path& installDir, const fs::path& uninstExe, const fs::path& iconExe, const std::wstring& appVersion) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        writeRegString(hKey, L"DisplayName", L"CyberNexus OS POS");
        writeRegString(hKey, L"DisplayVersion", appVersion);
        writeRegString(hKey, L"Publisher", L"CyberNexus OS");
        writeRegString(hKey, L"InstallLocation", installDir.wstring());
        writeRegString(hKey, L"DisplayIcon", iconExe.wstring() + L",0");
        writeRegString(hKey, L"UninstallString", L"\"" + uninstExe.wstring() + L"\" --uninstall");
        writeRegString(hKey, L"QuietUninstallString", L"\"" + uninstExe.wstring() + L"\" --uninstall --quiet");
        writeRegDword(hKey, L"NoModify", 1);
        writeRegDword(hKey, L"NoRepair", 1);
        RegCloseKey(hKey);
    }
}

void createDesktopShortcut(const fs::path& targetExe, const fs::path& workDir) {
    wchar_t desktopBuf[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desktopBuf))) return;
    fs::path lnkPath = fs::path(desktopBuf) / L"CyberNexus Control Center.lnk";
    fs::path favIco = workDir / L"web" / L"favicon.ico";

    HRESULT hrCom = CoInitialize(nullptr);
    IShellLinkW* psl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&psl)))) {
        psl->SetPath(targetExe.wstring().c_str());
        psl->SetWorkingDirectory(workDir.wstring().c_str());
        psl->SetDescription(L"CyberNexus OS Control Center");
        if (fs::exists(favIco)) {
            psl->SetIconLocation(favIco.wstring().c_str(), 0);
        } else {
            psl->SetIconLocation(targetExe.wstring().c_str(), 0);
        }
        IPersistFile* ppf = nullptr;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf)))) {
            ppf->Save(lnkPath.wstring().c_str(), TRUE);
            ppf->Release();
        }
        psl->Release();
    }
    if (SUCCEEDED(hrCom)) CoUninitialize();
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void removeDesktopShortcut() {
    wchar_t desktopBuf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desktopBuf))) {
        std::error_code ec;
        fs::remove(fs::path(desktopBuf) / L"CyberNexus Control Center.lnk", ec);
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
}

void removeLocalAppDataCaches() {
    wchar_t localBuf[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localBuf))) return;
    std::error_code ec;
    fs::path localDir(localBuf);
    if (!fs::exists(localDir, ec)) return;
    for (const auto& entry : fs::directory_iterator(localDir, ec)) {
        std::wstring name = toLowerW(entry.path().filename().wstring());
        if (name.rfind(L"cybernexus", 0) == 0) {
            fs::remove_all(entry.path(), ec);
        }
    }
}

bool writePureStubBinary(const fs::path& selfPath, const fs::path& outPath, std::streamoff stubBytes) {
    std::ifstream ifs(selfPath, std::ios::binary);
    std::ofstream ofs(outPath, std::ios::binary);
    if (!ifs || !ofs) return false;
    std::vector<char> buf(65536);
    std::streamoff rem = stubBytes;
    while (rem > 0) {
        std::streamsize chunk = static_cast<std::streamsize>((rem < static_cast<std::streamoff>(buf.size())) ? rem : static_cast<std::streamoff>(buf.size()));
        ifs.read(buf.data(), chunk);
        std::streamsize got = ifs.gcount();
        if (got <= 0) break;
        ofs.write(buf.data(), got);
        rem -= got;
    }
    ofs.close();
    return fs::exists(outPath) && fs::file_size(outPath) > 0;
}

fs::path pickInstallFolder(HWND owner, const fs::path& initial) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Chọn thư mục cài đặt CyberNexus OS POS:";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return initial;
    wchar_t pathBuf[MAX_PATH] = {0};
    fs::path out = initial;
    if (SHGetPathFromIDListW(pidl, pathBuf)) {
        fs::path chosen(pathBuf);
        std::wstring fname = toLowerW(chosen.filename().wstring());
        if (fname == L"cybernexus_pos") {
            out = chosen;
        } else {
            out = chosen / L"CyberNexus_POS";
        }
    }
    CoTaskMemFree(pidl);
    return out;
}

// Worker mode: --cleanup "<InstallDir>" <parentPid> <keepData:0|1>
int runCleanupWorker(const fs::path& selfPath, const fs::path& installDir, DWORD parentPid, bool keepData) {
    if (parentPid != 0) {
        HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
        if (hParent) {
            WaitForSingleObject(hParent, 5000);
            CloseHandle(hParent);
        }
    }
    Sleep(250);

    std::error_code ec;
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (!fs::exists(installDir, ec)) break;
        if (keepData) {
            for (const auto& entry : fs::directory_iterator(installDir, ec)) {
                std::wstring nm = toLowerW(entry.path().filename().wstring());
                if (nm == L"database" || nm == L"backups") continue;
                fs::remove_all(entry.path(), ec);
            }
            break;
        } else {
            fs::remove_all(installDir, ec);
            if (!fs::exists(installDir, ec)) break;
        }
        Sleep(300);
    }

    // Schedule self-deletion of temp worker on next reboot (0% CMD)
    MoveFileExW(selfPath.wstring().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return 0;
}

int runUninstallFlow(const fs::path& selfPath, bool quiet, bool forceKeepData, bool forceDeleteAll) {
    fs::path installDir = selfPath.parent_path();
    bool keepData = forceKeepData;

    if (!quiet && !forceKeepData && !forceDeleteAll) {
        std::wstring msg =
            L"Bạn muốn gỡ cài đặt CyberNexus OS POS tại:\n" + installDir.wstring() + L"\n\n"
            L"• Bấm YES: Gỡ ứng dụng nhưng GIỮ LẠI dữ liệu (database/ & backups/)\n"
            L"• Bấm NO: XÓA SẠCH 100% toàn bộ thư mục cài đặt và dữ liệu\n"
            L"• Bấm CANCEL: Hủy bỏ\n\n"
            L"(Tự động dừng tiến trình, xóa Firewall rule, Shortcut Desktop, cache WebView2 & Registry)";
        int ans = MessageBoxW(nullptr, msg.c_str(), L"Gỡ cài đặt CyberNexus OS POS", MB_YESNOCANCEL | MB_ICONWARNING);
        if (ans == IDCANCEL) return 0;
        keepData = (ans == IDYES);
    } else if (forceDeleteAll) {
        keepData = false;
    }

    // 1. Stop running processes via Win32 Toolhelp32 API
    terminateProcessesByNames({
        L"CyberNexus_Control_Center.exe",
        L"cybernexus_slave.exe",
        L"cybernexus_master.exe"
    });

    // 2. Remove Firewall rules via Windows Firewall COM API (INetFwPolicy2)
    removeFirewallRuleCom(L"CyberNexus POS 8501");
    removeFirewallRuleCom(L"CyberNexus Master 8500");

    // 3. Remove Desktop shortcut & %LOCALAPPDATA%\CyberNexus* WebView2 caches
    removeDesktopShortcut();
    removeLocalAppDataCaches();

    // 4. Delete ALL Registry entries including HKCU\Software\CyberNexus (License/Trial verified by Master)
    RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallRegKey);
    RegDeleteTreeW(HKEY_CURRENT_USER, kCyberNexusRegKey);

    // 5. Launch Temp Worker EXE directly via CreateProcessW to remove installDir (0% CMD/PowerShell)
    wchar_t tempBuf[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tempBuf);
    fs::path workerPath = fs::path(tempBuf) / L"cnx_uninst_worker.exe";
    std::error_code ec;
    fs::copy_file(selfPath, workerPath, fs::copy_options::overwrite_existing, ec);

    std::wstring cmdLine =
        L"\"" + workerPath.wstring() + L"\" --cleanup \"" + installDir.wstring() + L"\" " +
        std::to_wstring(GetCurrentProcessId()) + L" " + (keepData ? L"1" : L"0");

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, tempBuf, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }

    if (!quiet) {
        std::wstring doneMsg = keepData
            ? (L"Đã gỡ cài đặt CyberNexus OS POS!\nDữ liệu database/ & backups/ vẫn được giữ nguyên tại:\n" + installDir.wstring())
            : L"Đã gỡ cài đặt và xóa sạch 100% CyberNexus OS POS khỏi máy tính!";
        MessageBoxW(nullptr, doneMsg.c_str(), L"Gỡ cài đặt CyberNexus OS POS", MB_ICONINFORMATION);
    }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    wchar_t selfBuf[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, selfBuf, MAX_PATH);
    fs::path selfPath(selfBuf);

    // Parse command line arguments via Win32 CommandLineToArgvW
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool isUninstall = false;
    bool isCleanup = false;
    bool quiet = false;
    bool forceKeepData = false;
    bool forceDeleteAll = false;
    bool forceUpgrade = false;
    bool forceFresh = false;
    fs::path cleanupDir;
    DWORD cleanupParentPid = 0;
    bool cleanupKeepData = false;

    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = toLowerW(argv[i]);
            if (arg == L"--uninstall") isUninstall = true;
            else if (arg == L"--quiet") quiet = true;
            else if (arg == L"--keep-data") forceKeepData = true;
            else if (arg == L"--delete-all") forceDeleteAll = true;
            else if (arg == L"--upgrade") forceUpgrade = true;
            else if (arg == L"--fresh") forceFresh = true;
            else if (arg == L"--cleanup" && i + 3 < argc) {
                isCleanup = true;
                cleanupDir = fs::path(argv[i + 1]);
                cleanupParentPid = static_cast<DWORD>(_wtoi(argv[i + 2]));
                cleanupKeepData = (_wtoi(argv[i + 3]) != 0);
                i += 3;
            }
        }
        LocalFree(argv);
    }

    if (isCleanup) {
        return runCleanupWorker(selfPath, cleanupDir, cleanupParentPid, cleanupKeepData);
    }
    if (isUninstall) {
        return runUninstallFlow(selfPath, quiet, forceKeepData, forceDeleteAll);
    }

    // Standard Install Flow
    std::ifstream ifs(selfPath, std::ios::binary | std::ios::ate);
    if (!ifs) {
        MessageBoxW(nullptr, L"Không thể đọc tệp cài đặt!", L"CyberNexus Setup", MB_ICONERROR);
        return 1;
    }
    std::streamoff totalSize = ifs.tellg();
    if (totalSize < 16) {
        MessageBoxW(nullptr, L"Tệp cài đặt chưa được đóng gói dữ liệu!", L"CyberNexus Setup", MB_ICONERROR);
        return 1;
    }

    ifs.seekg(totalSize - 16);
    uint64_t zipSize = 0;
    char magic[8] = {0};
    ifs.read(reinterpret_cast<char*>(&zipSize), sizeof(zipSize));
    ifs.read(magic, 8);
    if (std::memcmp(magic, "CNXSETUP", 8) != 0 || zipSize == 0 || static_cast<std::streamoff>(zipSize + 16) > totalSize) {
        MessageBoxW(nullptr, L"Dữ liệu gói cài đặt không hợp lệ hoặc bị hỏng!", L"CyberNexus Setup", MB_ICONERROR);
        return 1;
    }
    std::streamoff stubBytes = totalSize - 16 - static_cast<std::streamoff>(zipSize);

    std::wstring regLocStr = readRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"InstallLocation");
    std::wstring regVerStr = readRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"DisplayVersion");
    fs::path regInstallDir = regLocStr.empty() ? fs::path() : fs::path(regLocStr);
    std::error_code dirEc;

    fs::path installDir = (GetDriveTypeW(L"D:\\") == DRIVE_FIXED) ? L"D:\\CyberNexus_POS" : L"C:\\CyberNexus_POS";
    if (!regInstallDir.empty() && fs::exists(regInstallDir, dirEc)) {
        installDir = regInstallDir;
    }

    if (!quiet) {
        std::wstring prompt =
            L"Cài đặt CyberNexus OS POS?\n\n"
            L"Thư mục mặc định: " + installDir.wstring() + L"\n"
            L"• Tự động mở Windows Firewall cổng dịch vụ\n"
            L"• Tạo biểu tượng ngoài Desktop & đăng ký Windows Apps\n"
            L"• Khởi chạy CyberNexus Control Center ngay sau khi cài\n\n"
            L"Bấm YES để tiếp tục với thư mục này, NO để chọn thư mục khác, CANCEL để hủy.";

        int choice = MessageBoxW(nullptr, prompt.c_str(), L"CyberNexus OS POS Setup", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (choice == IDCANCEL) return 0;
        if (choice == IDNO) {
            installDir = pickInstallFolder(nullptr, installDir);
        }
    }

    std::wstring existingVer;
    bool hasExisting = detectExistingInstall(installDir, regInstallDir, regVerStr, existingVer);
    bool upgradePreserveData = false;
    if (forceUpgrade) {
        upgradePreserveData = hasExisting;
    } else if (forceFresh) {
        upgradePreserveData = false;
    } else if (quiet) {
        upgradePreserveData = hasExisting;
    } else if (hasExisting) {
        std::wstring verLine = existingVer.empty() ? L"" : (L"Phiên bản hiện tại: " + existingVer + L"\n");
        std::wstring modePrompt =
            L"Phát hiện đã có CyberNexus OS POS tại:\n" + installDir.wstring() + L"\n" + verLine + L"\n"
            L"Vui lòng chọn hình thức cài đặt:\n"
            L"• YES — CÀI ĐÈ / NÂNG CẤP (Giữ nguyên 100% dữ liệu quán: đơn hàng, thực đơn, nhân viên, FaceID, ảnh món, quảng cáo, nhạc & cấu hình).\n"
            L"• NO — CÀI MỚI HOÀN TOÀN (Xóa dữ liệu cũ & cài lại từ đầu theo gói cài mới).\n"
            L"• CANCEL — Hủy cài đặt.";
        int modeChoice = MessageBoxW(nullptr, modePrompt.c_str(), L"Chọn chế độ cài đặt — CyberNexus OS POS", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (modeChoice == IDCANCEL) return 0;
        if (modeChoice == IDYES) {
            upgradePreserveData = true;
        } else {
            std::wstring confirmFresh =
                L"XÁC NHẬN CÀI MỚI HOÀN TOÀN?\n\n"
                L"Toàn bộ dữ liệu cũ (đơn hàng, thực đơn, nhân viên, FaceID, cấu hình) tại:\n" +
                installDir.wstring() + L"\nsẽ bị ghi đè bởi dữ liệu mới.\n\nBạn có chắc chắn muốn tiếp tục không?";
            if (MessageBoxW(nullptr, confirmFresh.c_str(), L"Cảnh báo mất dữ liệu", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                return 0;
            }
            upgradePreserveData = false;
        }
    }

    wchar_t tempBuf[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tempBuf);
    fs::path tempZip = fs::path(tempBuf) / L"cybernexus_setup_pkg.zip";

    // Create native Win32 Progress Window
    INITCOMMONCONTROLSEX icex{sizeof(icex), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icex);
    HWND hProgWnd = CreateWindowExW(
        WS_EX_TOPMOST, L"#32770", L"CyberNexus OS POS — Đang Cài Đặt",
        WS_POPUP | WS_CAPTION | WS_VISIBLE,
        (GetSystemMetrics(SM_CXSCREEN) - 460) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - 150) / 2,
        460, 150, nullptr, nullptr, nullptr, nullptr
    );
    HWND hLbl = CreateWindowExW(0, L"STATIC", L"Đang chuẩn bị gói cài đặt...",
        WS_CHILD | WS_VISIBLE, 20, 22, 410, 24, hProgWnd, nullptr, nullptr, nullptr);
    HWND hBar = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 20, 56, 410, 24, hProgWnd, nullptr, nullptr, nullptr);
    HFONT hFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    SendMessageW(hLbl, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
    SendMessageW(hBar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    auto setProg = [&](int pct, const wchar_t* text) {
        SetWindowTextW(hLbl, text);
        SendMessageW(hBar, PBM_SETPOS, pct, 0);
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    };

    setProg(10, L"Đang trích xuất dữ liệu bộ cài...");
    ifs.seekg(stubBytes);
    std::ofstream ofs(tempZip, std::ios::binary);
    if (!ofs) {
        DestroyWindow(hProgWnd);
        MessageBoxW(nullptr, L"Không thể ghi file tạm để giải nén!", L"CyberNexus Setup", MB_ICONERROR);
        return 1;
    }
    std::vector<char> buf(65536);
    uint64_t remaining = zipSize;
    uint64_t written = 0;
    while (remaining > 0) {
        std::streamsize chunk = static_cast<std::streamsize>((remaining < buf.size()) ? remaining : buf.size());
        ifs.read(buf.data(), chunk);
        ofs.write(buf.data(), chunk);
        remaining -= static_cast<uint64_t>(chunk);
        written += static_cast<uint64_t>(chunk);
        if ((written % (1024 * 1024)) < 65536) {
            int pct = 10 + static_cast<int>((written * 25) / zipSize);
            setProg(pct, L"Đang trích xuất dữ liệu bộ cài...");
        }
    }
    ofs.close();
    ifs.close();

    std::error_code ec;
    fs::create_directories(installDir, ec);

    // Stop any running CyberNexus services via pure Win32 Toolhelp32 API (0% taskkill / CMD)
    terminateProcessesByNames({
        L"CyberNexus_Control_Center.exe",
        L"cybernexus_slave.exe",
        L"cybernexus_master.exe"
    });

    // Clean up legacy batch launchers & stale module DLLs if installing over an existing folder
    fs::remove(installDir / L"RUN_SLAVE.bat", ec);
    fs::remove(installDir / L"Mo_Tuong_Lua_LAN.bat", ec);
    fs::remove_all(installDir / L"modules", ec);

    fs::path preserveBackupDir = fs::path(tempBuf) / L"cnx_upgrade_preserve";
    if (upgradePreserveData) {
        setProg(34, L"Đang sao lưu tạm Database & cấu hình quán...");
        fs::remove_all(preserveBackupDir, ec);
        fs::create_directories(preserveBackupDir / L"database", ec);
        if (fs::exists(installDir / L"database", ec)) {
            for (const auto& entry : fs::directory_iterator(installDir / L"database", ec)) {
                if (!entry.is_regular_file()) continue;
                fs::copy_file(entry.path(), preserveBackupDir / L"database" / entry.path().filename(), fs::copy_options::overwrite_existing, ec);
            }
        }
        if (fs::exists(installDir / L"config.json", ec)) {
            fs::copy_file(installDir / L"config.json", preserveBackupDir / L"config.json", fs::copy_options::overwrite_existing, ec);
        }
    } else {
        fs::remove(installDir / L"database" / L"store_local.db-wal", ec);
        fs::remove(installDir / L"database" / L"store_local.db-shm", ec);
    }

    // Extract ZIP via direct CreateProcessW to native Windows tar.exe (0% PowerShell, 0% CMD)
    std::wstring tarCmd = L"tar.exe -xf \"" + tempZip.wstring() + L"\" -C \"" + installDir.wstring() + L"\"";
    std::atomic<bool> extractDone{false};
    std::atomic<bool> extracted{false};
    std::thread extThread([&]() {
        extracted = runHiddenProcessDirect(tarCmd);
        extractDone = true;
    });

    int simPct = 36;
    while (!extractDone) {
        setProg(simPct, (L"Đang giải nén vào " + installDir.wstring() + L" ...").c_str());
        if (simPct < 86) simPct++;
        Sleep(200);
    }
    extThread.join();
    fs::remove(tempZip, ec);

    if (upgradePreserveData) {
        setProg(88, L"Đang khôi phục nguyên trạng Database & cấu hình quán...");
        fs::create_directories(installDir / L"database", ec);
        fs::remove(installDir / L"database" / L"store_local.db-wal", ec);
        fs::remove(installDir / L"database" / L"store_local.db-shm", ec);
        if (fs::exists(preserveBackupDir / L"database", ec)) {
            for (const auto& entry : fs::directory_iterator(preserveBackupDir / L"database", ec)) {
                if (!entry.is_regular_file()) continue;
                fs::copy_file(entry.path(), installDir / L"database" / entry.path().filename(), fs::copy_options::overwrite_existing, ec);
            }
        }
        if (fs::exists(preserveBackupDir / L"config.json", ec)) {
            fs::copy_file(preserveBackupDir / L"config.json", installDir / L"config.json", fs::copy_options::overwrite_existing, ec);
        }
        fs::remove_all(preserveBackupDir, ec);
    }

    bool hasMainExe = fs::exists(installDir / L"CyberNexus_Control_Center.exe") ||
                      fs::exists(installDir / L"cybernexus_slave.exe") ||
                      fs::exists(installDir / L"cybernexus_master.exe");
    if (!extracted || !hasMainExe) {
        DestroyWindow(hProgWnd);
        std::wstring msg = L"Giải nén bộ cài thất bại vào:\n" + installDir.wstring();
        MessageBoxW(nullptr, msg.c_str(), L"CyberNexus Setup", MB_ICONERROR);
        return 1;
    }

    setProg(90, L"Đang mở Windows Firewall & đăng ký trình gỡ cài đặt...");
    if (fs::exists(installDir / L"cybernexus_master.exe")) {
        ensureFirewallRuleCom(L"CyberNexus Master 8500", L"8500");
    }
    if (fs::exists(installDir / L"cybernexus_slave.exe")) {
        ensureFirewallRuleCom(L"CyberNexus POS 8501", L"8501");
    }

    fs::path controlExe = installDir / L"CyberNexus_Control_Center.exe";
    if (!fs::exists(controlExe)) controlExe = installDir / L"cybernexus_slave.exe";
    createDesktopShortcut(controlExe, installDir);

    // Write lightweight Uninstall_CyberNexus.exe (pure PE stub without appended ZIP payload) & register Windows Apps
    fs::path uninstExe = installDir / L"Uninstall_CyberNexus.exe";
    if (writePureStubBinary(selfPath, uninstExe, stubBytes)) {
        std::wstring appVer = readAppVersionFromManifest(installDir);
        registerWindowsUninstaller(installDir, uninstExe, controlExe, appVer);
    }

    setProg(100, L"Hoàn tất! Đang khởi chạy CyberNexus Control Center...");
    Sleep(300);
    DestroyWindow(hProgWnd);

    if (!quiet) {
        ShellExecuteW(nullptr, L"open", controlExe.wstring().c_str(), nullptr, installDir.wstring().c_str(), SW_SHOWNORMAL);
        MessageBoxW(nullptr, (L"Đã cài đặt thành công CyberNexus OS POS tại:\n" + installDir.wstring()).c_str(),
                    L"CyberNexus OS POS Setup", MB_ICONINFORMATION);
    }
    return 0;
}

#endif
