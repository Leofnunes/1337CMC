/*
 * platform.h - Cross-platform OS utilities (Windows, Linux, macOS)
 * Handles UTF-8 process spawning, cancellation, native file dialogs,
 * dark title bar, config persistence, and filesystem helpers.
 */
#ifndef CMC_PLATFORM_H
#define CMC_PLATFORM_H

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "i18n.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shlobj.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#else
#include <csignal>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <GLFW/glfw3.h>
#endif

namespace fs = std::filesystem;

static std::atomic<bool> g_cancel_req{false};
#ifdef _WIN32
static std::atomic<HANDLE> g_child_proc{nullptr};
#else
static std::atomic<pid_t> g_child_pid{0};
#endif

#ifdef _WIN32
static std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
static std::string wide_to_utf8(const std::wstring &w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static std::wstring quote_win_arg(const std::string &arg) {
    std::wstring w = utf8_to_wide(arg);
    if (!w.empty() && w.find_first_of(L" \t\"") == std::wstring::npos) return w;
    std::wstring out = L"\"";
    size_t bs = 0;
    for (wchar_t c : w) {
        if (c == L'\\') { bs++; }
        else if (c == L'"') { out.append(bs * 2 + 1, L'\\'); out.push_back(L'"'); bs = 0; }
        else { out.append(bs, L'\\'); out.push_back(c); bs = 0; }
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}
#endif

static std::string plat_exe_dir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2) {
        std::string p = wide_to_utf8(std::wstring(buf, len));
        size_t pos = p.find_last_of("\\/");
        if (pos != std::string::npos) return p.substr(0, pos);
    }
    return ".";
#elif defined(__APPLE__)
    char buf[4096]; uint32_t sz = sizeof(buf);
    if (_NSGetExecutablePath(buf, &sz) == 0) {
        std::string p(buf);
        size_t pos = p.find_last_of('/');
        if (pos != std::string::npos) return p.substr(0, pos);
    }
    return ".";
#else
    char buf[4096];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = 0;
        std::string p(buf);
        size_t pos = p.find_last_of('/');
        if (pos != std::string::npos) return p.substr(0, pos);
    }
    return ".";
#endif
}

static std::string plat_temp_dir() {
    try { return fs::temp_directory_path().u8string(); }
    catch (...) {
#ifdef _WIN32
        return ".";
#else
        return "/tmp";
#endif
    }
}

static bool plat_file_exists(const std::string &p) {
    try { return fs::exists(fs::u8path(p)); } catch (...) { return false; }
}

static long long plat_file_size(const std::string &p) {
    try {
        auto fp = fs::u8path(p);
        if (!fs::exists(fp) || fs::is_directory(fp)) return -1;
        return (long long)fs::file_size(fp);
    } catch (...) { return -1; }
}

static void plat_delete_file(const std::string &p) {
    try { fs::remove(fs::u8path(p)); } catch (...) {}
}

static void plat_copy_file(const std::string &src, const std::string &dst) {
    try { fs::copy_file(fs::u8path(src), fs::u8path(dst), fs::copy_options::overwrite_existing); } catch (...) {}
}

static void plat_mkdir(const std::string &dir) {
    try { fs::create_directories(fs::u8path(dir)); } catch (...) {}
}

static std::string plat_find_tool(const char *baseName, bool &found) {
    found = false;
    std::string dir = plat_exe_dir();
#ifdef _WIN32
    std::string exe = std::string(baseName) + ".exe";
    std::string local = dir + "\\" + exe;
    if (plat_file_exists(local)) { found = true; return local; }
    wchar_t out[MAX_PATH * 2];
    if (SearchPathW(nullptr, utf8_to_wide(exe).c_str(), nullptr, MAX_PATH * 2, out, nullptr) > 0) {
        found = true;
        return exe;
    }
    return exe;
#else
    std::string local = dir + "/" + baseName;
    if (plat_file_exists(local)) { found = true; return local; }
    const char *pathEnv = std::getenv("PATH");
    if (pathEnv) {
        std::string pe(pathEnv);
        size_t start = 0;
        while (start <= pe.size()) {
            size_t end = pe.find(':', start);
            std::string seg = pe.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!seg.empty() && plat_file_exists(seg + "/" + baseName)) { found = true; return baseName; }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return baseName;
#endif
}

static void plat_kill_active_child() {
    g_cancel_req.store(true);
#ifdef _WIN32
    HANDLE h = g_child_proc.load();
    if (h) TerminateProcess(h, 1);
#else
    pid_t pid = g_child_pid.load();
    if (pid > 0) kill(pid, SIGTERM);
#endif
}

/* Run external command silently; returns exit code, -1 failed to launch, -2 canceled */
static int plat_run_args(const std::vector<std::string> &args) {
    if (args.empty()) return -1;
#ifdef _WIN32
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); i++) {
        if (i) cmd.push_back(L' ');
        cmd += quote_win_arg(args[i]);
    }
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi = {};
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return -1;
    g_child_proc.store(pi.hProcess);
    WaitForSingleObject(pi.hProcess, INFINITE);
    g_child_proc.store(nullptr);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    if (g_cancel_req.load()) return -2;
    return (int)code;
#else
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        std::vector<char *> argv;
        for (const auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        freopen("/dev/null", "r", stdin);
        freopen("/dev/null", "w", stdout);
        freopen("/dev/null", "w", stderr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    g_child_pid.store(pid);
    int st = 0;
    waitpid(pid, &st, 0);
    g_child_pid.store(0);
    if (g_cancel_req.load()) return -2;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    return 1;
#endif
}

static std::string plat_capture_args(const std::vector<std::string> &args) {
    if (args.empty()) return {};
#ifdef _WIN32
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); i++) {
        if (i) cmd.push_back(L' ');
        cmd += quote_win_arg(args[i]);
    }
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return {};
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi = {};
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(rd); CloseHandle(wr); return {};
    }
    CloseHandle(wr);
    std::string out;
    char tmp[1024]; DWORD got = 0;
    while (ReadFile(rd, tmp, sizeof tmp, &got, nullptr) && got > 0) out.append(tmp, got);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(rd); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return out;
#else
    int pfd[2];
    if (pipe(pfd) != 0) return {};
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return {}; }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        std::vector<char *> argv;
        for (const auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(pfd[1]);
    std::string out;
    char tmp[1024]; ssize_t n;
    while ((n = read(pfd[0], tmp, sizeof tmp)) > 0) out.append(tmp, (size_t)n);
    close(pfd[0]);
    int st = 0; waitpid(pid, &st, 0);
    return out;
#endif
}

/* Streaming stdout pipe process (used for real-time video/audio playback) */
struct PlatPipe {
#ifdef _WIN32
    std::atomic<HANDLE> hProc{nullptr};
    HANDLE hRead = nullptr;
#else
    std::atomic<pid_t> pid{0};
    int fd = -1;
#endif

    bool open(const std::vector<std::string> &args) {
        if (args.empty()) return false;
#ifdef _WIN32
        std::wstring cmd;
        for (size_t i = 0; i < args.size(); i++) {
            if (i) cmd.push_back(L' ');
            cmd += quote_win_arg(args[i]);
        }
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
        HANDLE rd = nullptr, wr = nullptr;
        if (!CreatePipe(&rd, &wr, &sa, 1024 * 1024)) return false;
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi = {};
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = wr;
        si.hStdError = nul != INVALID_HANDLE_VALUE ? nul : wr;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(wr);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        if (!ok) { CloseHandle(rd); return false; }
        CloseHandle(pi.hThread);
        hRead = rd;
        hProc.store(pi.hProcess);
        return true;
#else
        int pfd[2];
        if (pipe(pfd) != 0) return false;
        pid_t p = fork();
        if (p < 0) { close(pfd[0]); close(pfd[1]); return false; }
        if (p == 0) {
            close(pfd[0]);
            dup2(pfd[1], STDOUT_FILENO);
            close(pfd[1]);
            if (!freopen("/dev/null", "r", stdin)) {}
            if (!freopen("/dev/null", "w", stderr)) {}
            std::vector<char *> argv;
            for (const auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
            argv.push_back(nullptr);
            execvp(argv[0], argv.data());
            _exit(127);
        }
        close(pfd[1]);
        fd = pfd[0];
        pid.store(p);
        return true;
#endif
    }

    size_t read_exact(void *dst, size_t total) {
        unsigned char *out = (unsigned char *)dst;
        size_t gotTotal = 0;
        while (gotTotal < total) {
#ifdef _WIN32
            if (!hRead) break;
            DWORD n = 0;
            if (!ReadFile(hRead, out + gotTotal, (DWORD)(total - gotTotal), &n, nullptr) || n == 0) break;
            gotTotal += (size_t)n;
#else
            if (fd < 0) break;
            ssize_t n = read(fd, out + gotTotal, total - gotTotal);
            if (n <= 0) break;
            gotTotal += (size_t)n;
#endif
        }
        return gotTotal;
    }

    void terminate() {
#ifdef _WIN32
        HANDLE h = hProc.load();
        if (h) TerminateProcess(h, 1);
#else
        pid_t p = pid.load();
        if (p > 0) kill(p, SIGKILL);
#endif
    }

    void close_handles() {
#ifdef _WIN32
        if (hRead) { CloseHandle(hRead); hRead = nullptr; }
        HANDLE h = hProc.exchange(nullptr);
        if (h) { WaitForSingleObject(h, 1500); CloseHandle(h); }
#else
        if (fd >= 0) { close(fd); fd = -1; }
        pid_t p = pid.exchange(0);
        if (p > 0) { int st = 0; waitpid(p, &st, 0); }
#endif
    }
};

/* Dark titlebar on Windows 10/11 */
static void plat_apply_dark_titlebar(GLFWwindow *win) {
#ifdef _WIN32
    HWND hwnd = glfwGetWin32Window(win);
    if (!hwnd) return;
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &on, sizeof on)))
        DwmSetWindowAttribute(hwnd, 19, &on, sizeof on);
    COLORREF cap = RGB(20, 23, 28);
    DwmSetWindowAttribute(hwnd, 35, &cap, sizeof cap);
#else
    (void)win;
#endif
}

/* Native File & Folder Dialogs */
static std::vector<std::string> plat_open_files(GLFWwindow *win, bool videosOnly) {
    std::vector<std::string> res;
#ifdef _WIN32
    static wchar_t buf[65536];
    buf[0] = 0;
    OPENFILENAMEW o = {sizeof o};
    o.hwndOwner = win ? glfwGetWin32Window(win) : nullptr;
    o.lpstrFilter = videosOnly
        ? L"Videos\0*.mp4;*.mov;*.mkv;*.avi;*.wmv;*.webm;*.3gp;*.m4v;*.flv\0All (*.*)\0*.*\0"
        : L"Media\0*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.tif;*.tiff;*.mp4;*.mov;*.mkv;*.avi;*.wmv;*.webm;*.3gp;*.m4v;*.flv\0All (*.*)\0*.*\0";
    o.lpstrFile = buf; o.nMaxFile = 65536;
    o.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&o)) return res;
    wchar_t *dir = buf, *f = buf + wcslen(buf) + 1;
    if (!*f) { res.push_back(wide_to_utf8(dir)); return res; }
    for (; *f; f += wcslen(f) + 1)
        res.push_back(wide_to_utf8(std::wstring(dir) + L"\\" + f));
#elif defined(__APPLE__)
    (void)win; (void)videosOnly;
    std::string out = plat_capture_args({"osascript", "-e",
        "set fs to choose file with multiple selections allowed\n"
        "set r to \"\"\nrepeat with f in fs\nset r to r & POSIX path of f & linefeed\nend repeat\nreturn r"});
    size_t p = 0;
    while (p < out.size()) {
        size_t nl = out.find('\n', p);
        std::string line = out.substr(p, nl == std::string::npos ? std::string::npos : nl - p);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && plat_file_exists(line)) res.push_back(line);
        if (nl == std::string::npos) break;
        p = nl + 1;
    }
#else
    (void)win; (void)videosOnly;
    std::string out = plat_capture_args({"zenity", "--file-selection", "--multiple", "--separator=\n"});
    size_t p = 0;
    while (p < out.size()) {
        size_t nl = out.find('\n', p);
        std::string line = out.substr(p, nl == std::string::npos ? std::string::npos : nl - p);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && plat_file_exists(line)) res.push_back(line);
        if (nl == std::string::npos) break;
        p = nl + 1;
    }
#endif
    return res;
}

static std::string plat_open_single(GLFWwindow *win) {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2] = {0};
    OPENFILENAMEW o = {sizeof o};
    o.hwndOwner = win ? glfwGetWin32Window(win) : nullptr;
    o.lpstrFilter = L"Video / Image\0*.mp4;*.mov;*.mkv;*.avi;*.wmv;*.webm;*.3gp;*.m4v;*.flv;*.jpg;*.jpeg;*.png;*.webp;*.bmp\0All (*.*)\0*.*\0";
    o.lpstrFile = buf; o.nMaxFile = MAX_PATH * 2;
    o.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&o)) return {};
    return wide_to_utf8(buf);
#else
    auto v = plat_open_files(win, false);
    return v.empty() ? std::string() : v[0];
#endif
}

static std::string plat_pick_folder(GLFWwindow *win) {
#ifdef _WIN32
    BROWSEINFOW bi = {};
    bi.hwndOwner = win ? glfwGetWin32Window(win) : nullptr;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return {};
    wchar_t out[MAX_PATH] = {0};
    bool ok = SHGetPathFromIDListW(pidl, out) != FALSE;
    CoTaskMemFree(pidl);
    return ok ? wide_to_utf8(out) : std::string();
#elif defined(__APPLE__)
    (void)win;
    std::string out = plat_capture_args({"osascript", "-e", "POSIX path of (choose folder)"});
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == '/')) out.pop_back();
    return out;
#else
    (void)win;
    std::string out = plat_capture_args({"zenity", "--file-selection", "--directory"});
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
#endif
}

static std::string plat_save_mp4(GLFWwindow *win) {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2] = {0};
    OPENFILENAMEW o = {sizeof o};
    o.hwndOwner = win ? glfwGetWin32Window(win) : nullptr;
    o.lpstrFilter = L"MP4 (*.mp4)\0*.mp4\0";
    o.lpstrDefExt = L"mp4";
    o.lpstrFile = buf; o.nMaxFile = MAX_PATH * 2;
    o.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&o)) return {};
    return wide_to_utf8(buf);
#elif defined(__APPLE__)
    (void)win;
    std::string out = plat_capture_args({"osascript", "-e", "POSIX path of (choose file name default name \"merged.mp4\")"});
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
#else
    (void)win;
    std::string out = plat_capture_args({"zenity", "--file-selection", "--save", "--confirm-overwrite", "--filename=merged.mp4"});
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
#endif
}

/* Language auto-detection & persistence */
static int plat_detect_lang() {
#ifdef _WIN32
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
    case LANG_PORTUGUESE: return LANG_PT;
    case LANG_ENGLISH:    return LANG_EN;
    case LANG_SPANISH:    return LANG_ES;
    case LANG_ITALIAN:    return LANG_IT;
    case LANG_FRENCH:     return LANG_FR;
    case LANG_GERMAN:     return LANG_DE;
    case LANG_JAPANESE:   return LANG_JA;
    default:              return LANG_EN;
    }
#else
    const char *env = std::getenv("LC_ALL");
    if (!env || !*env) env = std::getenv("LANG");
    if (!env) return LANG_EN;
    if (!std::strncmp(env, "pt", 2)) return LANG_PT;
    if (!std::strncmp(env, "es", 2)) return LANG_ES;
    if (!std::strncmp(env, "it", 2)) return LANG_IT;
    if (!std::strncmp(env, "fr", 2)) return LANG_FR;
    if (!std::strncmp(env, "de", 2)) return LANG_DE;
    if (!std::strncmp(env, "ja", 2)) return LANG_JA;
    return LANG_EN;
#endif
}

static int plat_load_lang() {
    int lg = plat_detect_lang();
#ifdef _WIN32
    HKEY hk;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\1337Games\\1337CMC", 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        DWORD v = 0, sz = sizeof v, tp = 0;
        if (RegQueryValueExW(hk, L"Lang", nullptr, &tp, (LPBYTE)&v, &sz) == ERROR_SUCCESS && tp == REG_DWORD && v < NUM_LANGS)
            lg = (int)v;
        RegCloseKey(hk);
    }
#else
    const char *home = std::getenv("HOME");
    if (home) {
        std::ifstream f(std::string(home) + "/.config/1337cmc_lang");
        int v = -1;
        if (f >> v && v >= 0 && v < NUM_LANGS) lg = v;
    }
#endif
    return lg;
}

static void plat_save_lang(int lg) {
#ifdef _WIN32
    HKEY hk;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\1337Games\\1337CMC", 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
        DWORD v = (DWORD)lg;
        RegSetValueExW(hk, L"Lang", 0, REG_DWORD, (const BYTE *)&v, sizeof v);
        RegCloseKey(hk);
    }
#else
    const char *home = std::getenv("HOME");
    if (home) {
        plat_mkdir(std::string(home) + "/.config");
        std::ofstream f(std::string(home) + "/.config/1337cmc_lang");
        f << lg;
    }
#endif
}

#endif /* CMC_PLATFORM_H */
