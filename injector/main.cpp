#include <windows.h>
#include <tlhelp32.h>

#include "constants.h"
#include "path_util.h"

#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <string>

namespace {

DWORD FindPid(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;

    PROCESSENTRY32W pe{ sizeof(pe) };
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

bool IsLoaded(DWORD pid) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE)
        return false;

    MODULEENTRY32W me{ sizeof(me) };
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, kx::Constants::DLL_FILENAME) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

std::wstring DllPath() {
    return kx::moduleDirectoryForFile(nullptr, kx::Constants::DLL_FILENAME);
}

bool Inject(DWORD pid, const std::wstring& dll) {
    if (IsLoaded(pid)) {
        std::fwprintf(stderr, L"插件已加载，请先在游戏菜单中选择“卸载插件”。\n");
        return false;
    }

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                  PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                              FALSE, pid);
    if (!proc) {
        std::fwprintf(stderr, L"OpenProcess 失败（错误码 %lu）\n", GetLastError());
        return false;
    }

    const size_t bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        std::fwprintf(stderr, L"VirtualAllocEx 失败（错误码 %lu）\n", GetLastError());
        CloseHandle(proc);
        return false;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(proc, remote, dll.c_str(), bytes, &written) || written != bytes) {
        std::fwprintf(stderr, L"WriteProcessMemory 失败（错误码 %lu）\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    const auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));

    HANDLE thread = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
    if (!thread) {
        std::fwprintf(stderr, L"CreateRemoteThread 失败（错误码 %lu）\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    WaitForSingleObject(thread, INFINITE);
    DWORD code = 0;
    GetExitCodeThread(thread, &code);
    CloseHandle(thread);
    VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);

    if (!code) {
        std::fwprintf(stderr, L"加载 DLL 失败，请检查依赖文件是否齐全。\n");
        return false;
    }
    return true;
}

}

int wmain(int argc, wchar_t** argv) {
    // Keep Chinese messages readable regardless of the console code page.
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);
    const wchar_t* target = (argc >= 2) ? argv[1] : L"Gw2-64.exe";

    const DWORD pid = FindPid(target);
    if (!pid) {
        std::fwprintf(stderr, L"未找到游戏进程：%ls\n", target);
        return 1;
    }

    const std::wstring dll = DllPath();
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::fwprintf(stderr, L"未找到 DLL 文件：%ls\n", dll.c_str());
        return 1;
    }

    std::wprintf(L"正在将 %ls 加载到 %ls（进程 ID %lu）\n", dll.c_str(), target, pid);
    if (!Inject(pid, dll)) {
        std::fwprintf(stderr, L"插件加载失败。\n");
        return 1;
    }

    std::wprintf(L"加载成功。按 Insert 显示或隐藏游戏内菜单。\n");
    return 0;
}
