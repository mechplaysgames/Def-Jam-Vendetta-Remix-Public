// Windows only: the standard "Open" file box for the launcher. Kept apart from launcher.cpp because windows.h
// and raylib.h define the same names (CloseWindow, ShowCursor, Rectangle, ...).
#if defined(_WIN32)
#include <windows.h>
#include <commdlg.h>
#include <urlmon.h>
#include <fstream>
#include <sstream>
#include <functional>
#include <string>

// The launcher's update check: one web page (GitHub's list of releases) into a string, empty on any failure.
// URLDownloadToFile (urlmon) needs no console window, unlike running curl.exe.
std::string ps2xWinHttpGet(const std::string &url)
{
    char dir[MAX_PATH] = "", file[MAX_PATH] = "";
    if (!GetTempPathA(MAX_PATH, dir) || !GetTempFileNameA(dir, "djv", 0, file))
        return std::string();
    std::string out;
    if (URLDownloadToFileA(nullptr, url.c_str(), file, 0, nullptr) == S_OK)
    {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
    }
    DeleteFileA(file);
    return out;
}

std::string ps2xWinChooseDisc()
{
    char file[MAX_PATH * 4] = "";
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = "Disc images (*.iso, *.chd)\0*.iso;*.chd\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof(file);
    ofn.lpstrTitle = "Choose your Def Jam Vendetta disc file";
    // NOCHANGEDIR: the launcher relies on staying in the game folder
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    return GetOpenFileNameA(&ofn) ? std::string(file) : std::string();
}

// Windows version (the real one: RtlGetVersion is not affected by compatibility settings), processor and memory,
// for the problem report.
std::string ps2xWinSystemInfo()
{
    std::string out;
    using RtlGetVersionFn = LONG(WINAPI *)(OSVERSIONINFOW *);
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof(v);
    if (HMODULE ntdll = GetModuleHandleA("ntdll.dll"))
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")))
            if (fn(&v) == 0)
                out += "System: Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + " build " +
                       std::to_string(v.dwBuildNumber) + (v.dwBuildNumber >= 22000 ? " (Windows 11)" : "") + "\n";
    char cpu[256] = {};
    DWORD size = sizeof(cpu);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString",
                     RRF_RT_REG_SZ, nullptr, cpu, &size) == ERROR_SUCCESS)
        out += std::string("Processor: ") + cpu + "\n";
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem))
        out += "Memory: " + std::to_string(mem.ullTotalPhys >> 20) + " MB\n";
    // Wine and Proton say so here, which matters for reading the report
    if (HMODULE ntdll = GetModuleHandleA("ntdll.dll"))
        if (auto wine = reinterpret_cast<const char *(*)()>(GetProcAddress(ntdll, "wine_get_version")))
            out += std::string("Wine / Proton: ") + wine() + "\n";
    return out;
}

// Run a console program without showing a console window, passing each line it prints to onLine.
// Returns its exit code, or -1 if it could not be started.
int ps2xWinRun(const std::string &commandLine, const std::function<void(const std::string &)> &onLine)
{
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0))
        return -1;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    std::string cmd = commandLine; // CreateProcess may write to it
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(readPipe);
        CloseHandle(writePipe);
        return -1;
    }
    CloseHandle(writePipe);
    std::string line;
    char buf[512];
    DWORD got = 0;
    while (ReadFile(readPipe, buf, sizeof(buf), &got, nullptr) && got > 0)
        for (DWORD i = 0; i < got; ++i)
        {
            if (buf[i] == '\n' || buf[i] == '\r')
            {
                if (!line.empty() && onLine)
                    onLine(line);
                line.clear();
            }
            else
                line += buf[i];
        }
    if (!line.empty() && onLine)
        onLine(line);
    CloseHandle(readPipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(code);
}
#endif
