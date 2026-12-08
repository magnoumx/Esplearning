// 渟雲. Released to public domain
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#pragma comment(lib, "ntdll.lib")
#pragma warning(push)
#pragma warning(disable : 4005)
#include <ntstatus.h>
#pragma warning(pop)
#include <tlhelp32.h>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <limits>
#include <cstring>
#include <cstdint>
#include "../Internal/game/offsets/robrun_build_config.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")

#define DRIVER_SYMBOLIC_LINK L"\\\\.\\mLnUcWtv9IaZf8LBiMXD"
#define IOCTL_INJECT_DLL     0x00222004 
#define VERIFICATION_CODE    721140700

#pragma pack(push, 1)
struct DriverInjectionData {
    DWORD process_id;
    DWORD unknown1;
    DWORD data_size;
    DWORD unknown2;   
    PVOID data_buffer;  
    DWORD verify_code;
};
#pragma pack(pop)
static_assert(sizeof(void*) == 8, "Build the injector for x64.");
static_assert(sizeof(DriverInjectionData) == 28, "Driver request ABI changed.");
static_assert(offsetof(DriverInjectionData, data_buffer) == 16);
static_assert(offsetof(DriverInjectionData, verify_code) == 24);

static std::wstring ErrorText(DWORD code) {
    wchar_t* text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
        reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    std::wstring result = text ? text : L"No system description";
    if (text) LocalFree(text);
    return std::to_wstring(code) + L": " + result;
}

static std::filesystem::path ExecutableDirectory() {
    std::vector<wchar_t> path(32768);
    DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n >= path.size()) throw std::runtime_error("Cannot resolve executable path");
    return std::filesystem::path(std::wstring(path.data(), n)).parent_path();
}

static std::string cachedDriverName;

static std::wstring GetDriverNameW() {
    if (cachedDriverName.empty()) {
        srand((unsigned)GetTickCount());
        char buffer[100]{};
        static const char alphanum[] =
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
        int len = rand() % 20 + 10;
        for (int i = 0; i < len; ++i)
            buffer[i] = alphanum[rand() % (sizeof(alphanum) - 1)];
        cachedDriverName = buffer;
    }
    return std::wstring(cachedDriverName.begin(), cachedDriverName.end());
}

static bool ReadDllFile(const std::wstring& path, std::vector<BYTE>& out, DWORD& sz) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        std::wcerr << L"Open failed: " << path << L": " << ErrorText(GetLastError());
        return false;
    }
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(h, &length) || length.QuadPart <= 0 ||
        length.QuadPart > 256LL * 1024 * 1024) {
        std::wcerr << L"Invalid file size (allowed: 1..256 MiB): " << path << L"\n";
        CloseHandle(h);
        return false;
    }
    sz = static_cast<DWORD>(length.QuadPart);
    out.resize(sz);
    DWORD got = 0;
    BOOL ok = ReadFile(h, out.data(), sz, &got, NULL);
    CloseHandle(h);
    return ok && got == sz;
}

// Parse as data only. Never LoadLibrary an untrusted DLL during preflight.
static bool ValidateDll(const std::vector<BYTE>& bytes) {
    auto fail = [](const wchar_t* why) {
        std::wcerr << L"PE validation failed: " << why << L"\n";
        return false;
    };
    if (bytes.size() < sizeof(IMAGE_DOS_HEADER)) return fail(L"truncated DOS header");
    IMAGE_DOS_HEADER dos{};
    memcpy(&dos, bytes.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0)
        return fail(L"invalid DOS header");
    const size_t off = static_cast<size_t>(dos.e_lfanew);
    if (off > bytes.size() || sizeof(IMAGE_NT_HEADERS64) > bytes.size() - off)
        return fail(L"truncated NT header");
    IMAGE_NT_HEADERS64 nt{};
    memcpy(&nt, bytes.data() + off, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL))
        return fail(L"expected AMD64 PE32+ DLL");
    if (nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64) ||
        nt.FileHeader.NumberOfSections == 0 || nt.FileHeader.NumberOfSections > 96)
        return fail(L"invalid optional header or section count");
    const auto& opt = nt.OptionalHeader;
    if (!opt.SizeOfImage || !opt.SizeOfHeaders || opt.SizeOfHeaders > bytes.size() ||
        opt.SizeOfHeaders > opt.SizeOfImage || !opt.AddressOfEntryPoint ||
        opt.AddressOfEntryPoint >= opt.SizeOfImage)
        return fail(L"invalid image bounds or missing PE entry point");
    const size_t sections = off + sizeof(nt);
    const size_t sectionBytes = size_t(nt.FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER);
    if (sectionBytes > bytes.size() - sections ||
        sections + sectionBytes > opt.SizeOfHeaders)
        return fail(L"truncated section table");
    bool executableEntry = false;
    for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER s{};
        memcpy(&s, bytes.data() + sections + i * sizeof(s), sizeof(s));
        if (s.SizeOfRawData &&
            (s.PointerToRawData > bytes.size() ||
             s.SizeOfRawData > bytes.size() - s.PointerToRawData))
            return fail(L"section raw data outside file");
        const uint64_t span = (std::max)(s.Misc.VirtualSize, s.SizeOfRawData);
        if (uint64_t(s.VirtualAddress) + span > opt.SizeOfImage)
            return fail(L"section outside image");
        if (opt.AddressOfEntryPoint >= s.VirtualAddress &&
            uint64_t(opt.AddressOfEntryPoint) < uint64_t(s.VirtualAddress) + s.SizeOfRawData &&
            (s.Characteristics & IMAGE_SCN_MEM_EXECUTE))
            executableEntry = true;
    }
    if (!executableEntry) return fail(L"entry point is not in executable file-backed data");
    std::wcout << L"PE OK: AMD64 DLL, image size=" << opt.SizeOfImage
        << L", PE entry RVA=0x" << std::hex << opt.AddressOfEntryPoint << std::dec << L"\n";
    return true;
}

static bool ValidateAssemblyFile(const std::filesystem::path& assembly) {
    HANDLE file = CreateFileW(assembly.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::wcerr << L"Cannot inspect " << assembly.wstring() << L": "
            << ErrorText(GetLastError()) << L"\n";
        return false;
    }
    BYTE header[4096]{};
    DWORD read = 0;
    const bool ok = ReadFile(file, header, sizeof(header), &read, nullptr) != 0;
    CloseHandle(file);
    if (!ok || read < sizeof(IMAGE_DOS_HEADER)) {
        std::wcerr << L"Cannot read GameAssembly.dll PE header.\n";
        return false;
    }
    IMAGE_DOS_HEADER dos{};
    memcpy(&dos, header, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<size_t>(dos.e_lfanew) > read ||
        sizeof(IMAGE_NT_HEADERS64) > read - static_cast<size_t>(dos.e_lfanew)) {
        std::wcerr << L"Invalid GameAssembly.dll PE header.\n";
        return false;
    }
    IMAGE_NT_HEADERS64 nt{};
    memcpy(&nt, header + dos.e_lfanew, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.TimeDateStamp != RR_BUILD_GAMEASSEMBLY_TIME ||
        nt.OptionalHeader.SizeOfImage != RR_BUILD_GAMEASSEMBLY_SIZE) {
        std::wcerr << L"Unsupported GameAssembly.dll: PE time=0x" << std::hex
            << nt.FileHeader.TimeDateStamp << L", image size=0x"
            << nt.OptionalHeader.SizeOfImage << L"; expected build "
            << std::dec << RR_BUILD_STEAM_ID << L" (time=0x" << std::hex
            << RR_BUILD_GAMEASSEMBLY_TIME << L", size=0x"
            << RR_BUILD_GAMEASSEMBLY_SIZE << std::dec
            << L"). No driver request sent.\n";
        return false;
    }
    return true;
}

static bool ValidateTargetBuild(HANDLE target) {
    std::vector<wchar_t> path(32768);
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(target, 0, path.data(), &length)) {
        std::wcerr << L"Cannot query game path: " << ErrorText(GetLastError()) << L"\n";
        return false;
    }
    const auto assembly = std::filesystem::path(std::wstring(path.data(), length))
        .parent_path() / L"GameAssembly.dll";
    return ValidateAssemblyFile(assembly);
}

static DWORD FindProcessId(const std::wstring& name) {
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{ sizeof(pe) };
        std::wstring withExe = name + L".exe";
        if (Process32FirstW(snap, &pe)) {
            do {
                if (!_wcsicmp(pe.szExeFile, name.c_str()) ||
                    !_wcsicmp(pe.szExeFile, withExe.c_str())) {
                    pid = pe.th32ProcessID;
                    break;
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    return pid;
}

static HANDLE OpenDriverDevice() {
    return CreateFileW(DRIVER_SYMBOLIC_LINK, GENERIC_READ | GENERIC_WRITE,
        0, NULL, OPEN_EXISTING, 0, NULL);
}

extern "C" NTSTATUS __stdcall RtlAdjustPrivilege(ULONG, BOOLEAN, BOOLEAN, PBOOLEAN);
extern "C" NTSTATUS __stdcall NtLoadDriver(PUNICODE_STRING);

static bool TryLoadDriverOnce(const std::wstring& driver_path,
    const std::wstring& serviceName) {
    BOOLEAN was = FALSE;
    NTSTATUS privilege = RtlAdjustPrivilege(10 /* SeLoadDriverPrivilege */, TRUE, FALSE, &was);
    if (!NT_SUCCESS(privilege)) {
        std::wcerr << L"SeLoadDriverPrivilege failed, NTSTATUS=0x"
            << std::hex << static_cast<ULONG>(privilege) << std::dec << L"\n";
        return false;
    }

    const std::wstring regPath =
        L"SYSTEM\\CurrentControlSet\\Services\\" + serviceName;
    HKEY key = NULL;
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, regPath.c_str(), 0, NULL,
        REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL,
        &key, &disposition) != ERROR_SUCCESS) {
        BOOLEAN ignored;
        RtlAdjustPrivilege(10, was, FALSE, &ignored);
        return false;
    }
    if (disposition != REG_CREATED_NEW_KEY) {
        RegCloseKey(key);
        BOOLEAN ignored;
        RtlAdjustPrivilege(10, was, FALSE, &ignored);
        std::wcerr << L"Refusing to overwrite an existing driver service.\n";
        return false;
    }

    const std::wstring nPath = L"\\??\\" + driver_path;
    const DWORD type = 1, start = 3, errctl = 1;

    LSTATUS settings = RegSetValueExW(key, L"ImagePath", 0, REG_EXPAND_SZ,
        (const BYTE*)nPath.c_str(),
        (DWORD)((nPath.size() + 1) * sizeof(wchar_t)));
    if (settings == ERROR_SUCCESS)
        settings = RegSetValueExW(key, L"Type", 0, REG_DWORD, (const BYTE*)&type, sizeof(type));
    if (settings == ERROR_SUCCESS)
        settings = RegSetValueExW(key, L"Start", 0, REG_DWORD, (const BYTE*)&start, sizeof(start));
    if (settings == ERROR_SUCCESS)
        settings = RegSetValueExW(key, L"ErrorControl", 0, REG_DWORD, (const BYTE*)&errctl, sizeof(errctl));
    RegCloseKey(key);

    std::wstring nt = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\" + serviceName;
    UNICODE_STRING us;
    RtlInitUnicodeString(&us, nt.c_str());
    NTSTATUS st = settings == ERROR_SUCCESS ? NtLoadDriver(&us) : STATUS_UNSUCCESSFUL;
    BOOLEAN ignored;
    RtlAdjustPrivilege(10, was, FALSE, &ignored);
    std::wcout << L"Driver service: " << serviceName << L"\nDriver path: " << driver_path
        << L"\nNtLoadDriver status: 0x" << std::hex << static_cast<ULONG>(st) << std::dec << L"\n";
    if (!NT_SUCCESS(st)) {
        // This key was created by this invocation; never remove a preexisting service.
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, regPath.c_str());
    }

    if (NT_SUCCESS(st) || st == (NTSTATUS)0xC000010EL) {
        for (int i = 0; i < 40; ++i) {
            Sleep(25);
            HANDLE h = OpenDriverDevice();
            if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return true; }
        }
    }
    return false;
}


int wmain(int argc, wchar_t* argv[]) try {
    if (argc >= 2 && (!wcscmp(argv[1], L"--help") || !wcscmp(argv[1], L"/?"))) {
        std::wcout << L"RR-Injector [DLL [process.exe [Driver.sys]]]\n"
            L"RR-Injector --check [DLL]\n"
            L"RR-Injector --check-build GameAssembly.dll\n"
            L"Defaults resolve beside the EXE. Checks never open or load the driver.\n";
        return 0;
    }
    const bool check = argc >= 2 && !wcscmp(argv[1], L"--check");
    const bool checkBuild = argc >= 2 && !wcscmp(argv[1], L"--check-build");
    if ((!check && !checkBuild && argc > 4) ||
        (check && argc > 3) || (checkBuild && argc != 3)) {
        std::wcerr << L"Invalid arguments. Use --help.\n";
        return 1;
    }
    if (checkBuild) return ValidateAssemblyFile(argv[2]) ? 0 : 6;
    const auto base = ExecutableDirectory();
    std::wstring dll_path = (base / L"RobRunInternal.dll").wstring();
    std::wstring process_name = L"ROB RUN.exe";
    std::wstring driver_path = (base / L"Driver.sys").wstring();

    if (check) {
        if (argc == 3) dll_path = argv[2];
    } else {
        if (argc >= 2) dll_path = argv[1];
        if (argc >= 3) process_name = argv[2];
        if (argc >= 4) driver_path = argv[3];
    }
    dll_path = std::filesystem::absolute(dll_path).wstring();
    driver_path = std::filesystem::absolute(driver_path).wstring();
    std::wcout << L"DLL: " << dll_path << L"\n";

    std::vector<BYTE> dll; DWORD dll_size = 0;
    if (!ReadDllFile(dll_path, dll, dll_size) || dll_size == 0) {
        std::wcout << L"Cannot read " << dll_path << L"\n";
        return 1;
    }
    if (!ValidateDll(dll)) return 2;
    if (check) {
        std::wcout << L"PREFLIGHT_OK (file structure only; target compatibility unverified)\n";
        return 0;
    }
    DWORD pid = FindProcessId(process_name);
    if (!pid) {
        std::wcerr << L"Process \"" << process_name << L"\" not found.\n";
        return 3;
    }
    HANDLE target = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!target) {
        std::wcerr << L"Cannot query target: " << ErrorText(GetLastError());
        return 3;
    }
    USHORT processMachine = 0, nativeMachine = 0;
    BOOL queried = IsWow64Process2(target, &processMachine, &nativeMachine);
    const DWORD queryError = queried ? ERROR_SUCCESS : GetLastError();
    if (!queried || processMachine != IMAGE_FILE_MACHINE_UNKNOWN ||
        nativeMachine != IMAGE_FILE_MACHINE_AMD64) {
        std::wcerr << L"Target must be a native AMD64 process. Query status: "
            << ErrorText(queryError);
        CloseHandle(target);
        return 3;
    }
    const bool compatible = ValidateTargetBuild(target);
    CloseHandle(target);
    if (!compatible) return 6;
    std::wcout << L"Target PID: " << pid << L"\n";

    HANDLE dev = OpenDriverDevice();
    if (dev == INVALID_HANDLE_VALUE) {
        if (!std::filesystem::is_regular_file(driver_path)) {
            std::wcerr << L"Driver file missing: " << driver_path << L"\n";
            return 4;
        }
        if (!TryLoadDriverOnce(driver_path, GetDriverNameW())) {
            std::wcout << L"Failed to load driver.\n";
            return 4;
        }
        dev = OpenDriverDevice();
    }

    if (dev == INVALID_HANDLE_VALUE) {
        std::wcout << L"Driver device not available: " << GetLastError() << L"\n";
        return 4;
    }

    DriverInjectionData data{};
    data.process_id = pid;
    data.unknown1 = 0;
    data.data_size = dll_size;
    data.unknown2 = 0;
    data.data_buffer = dll.data();
    data.verify_code = VERIFICATION_CODE;

    DWORD bytes = 0;
    BOOL ok = DeviceIoControl(dev, IOCTL_INJECT_DLL,
        &data, sizeof(data),
        nullptr, 0,
        &bytes, nullptr);
    DWORD last = GetLastError();
    CloseHandle(dev);

    if (!ok)
        std::wcout << L"DeviceIoControl failed: " << ErrorText(last);
    else
        std::wcout << L"Driver accepted request (bytes=" << bytes << L"). "
            L"This does not prove DLL initialization or rendering.\n"
            L"Check %LOCALAPPDATA%\\RobRunInternal\\entry.log for fresh bootstrap messages.\n";

    return ok ? 0 : 5;
} catch (const std::exception& e) {
    std::cerr << "Injector error: " << e.what() << "\n";
    return 1;
}
