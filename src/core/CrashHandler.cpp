#include "core/CrashHandler.hpp"
#include "core/BuildVersion.hpp"

#if defined(_WIN32) || defined(_WIN64)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4091)
#endif

#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <tlhelp32.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

// MSVC auto-links these via #pragma. MinGW links version.dll dynamically
// at runtime in DumpModules() so no extra -l flags are required.
#if defined(_MSC_VER)
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "version.lib")
#endif

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <ctime>
#include <exception>
#include <atomic>
#include <vector>

namespace core {

namespace {

std::atomic_flag g_crashHandling = ATOMIC_FLAG_INIT;

// ---------------------------------------------------------------------------
// Portable SEH wrapper. MSVC gets real SEH; GCC/Clang get C++ try/catch,
// which is enough for protecting against a throwing what().
// ---------------------------------------------------------------------------
#if defined(_MSC_VER)
#define CRASH_TRY     __try
#define CRASH_EXCEPT  __except (EXCEPTION_EXECUTE_HANDLER)
#else
#define CRASH_TRY     try
#define CRASH_EXCEPT  catch (...)
#endif

// ---------------------------------------------------------------------------
// Exception code -> human readable string
// ---------------------------------------------------------------------------
const char* GetExceptionCodeString(DWORD code) noexcept {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DENORMAL_OPERAND:     return "EXCEPTION_FLT_DENORMAL_OPERAND";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_INEXACT_RESULT:       return "EXCEPTION_FLT_INEXACT_RESULT";
        case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
        case EXCEPTION_FLT_OVERFLOW:             return "EXCEPTION_FLT_OVERFLOW";
        case EXCEPTION_FLT_STACK_CHECK:          return "EXCEPTION_FLT_STACK_CHECK";
        case EXCEPTION_FLT_UNDERFLOW:            return "EXCEPTION_FLT_UNDERFLOW";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_INT_OVERFLOW:             return "EXCEPTION_INT_OVERFLOW";
        case EXCEPTION_INVALID_DISPOSITION:      return "EXCEPTION_INVALID_DISPOSITION";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
        case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
        case EXCEPTION_SINGLE_STEP:              return "EXCEPTION_SINGLE_STEP";
        case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
        case 0xE06D7363:                         return "UNHANDLED_CPP_EXCEPTION (0xE06D7363)";
        default:                                 return "UNKNOWN_EXCEPTION";
    }
}

// ---------------------------------------------------------------------------
// Async-safe logger: no iostreams, no allocation, no locks.
// ---------------------------------------------------------------------------
void WriteLogFormatted(HANDLE hLogFile, const char* format, ...) noexcept {
    char buffer[2048];
    va_list args;
    va_start(args, format);
    int written = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (written <= 0) {
        return;
    }

    const size_t len = (static_cast<size_t>(written) < sizeof(buffer))
                       ? static_cast<size_t>(written)
                       : sizeof(buffer) - 1;

    HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
    if (hErr != nullptr && hErr != INVALID_HANDLE_VALUE) {
        DWORD dummy = 0;
        WriteFile(hErr, buffer, static_cast<DWORD>(len), &dummy, nullptr);
    }

    if (hLogFile != INVALID_HANDLE_VALUE && hLogFile != nullptr) {
        DWORD bytesWritten = 0;
        WriteFile(hLogFile, buffer, static_cast<DWORD>(len), &bytesWritten, nullptr);
    }
}

// ---------------------------------------------------------------------------
// Output path helper: writes next to the exe, not into CWD.
// ---------------------------------------------------------------------------
bool BuildOutputPath(const char* leaf, char (&out)[MAX_PATH]) noexcept {
    char dir[MAX_PATH] = {0};
    if (GetModuleFileNameA(nullptr, dir, MAX_PATH) == 0) {
        return false;
    }
    char* slash = std::strrchr(dir, '\\');
    if (slash == nullptr) {
        return false;
    }
    *slash = '\0';
    const int n = std::snprintf(out, MAX_PATH, "%s\\%s", dir, leaf);
    return n > 0 && n < MAX_PATH;
}

// ---------------------------------------------------------------------------
// Address -> "module.dll+0x1234"
// ---------------------------------------------------------------------------
void ResolveAddressToModule(HANDLE hProcess, DWORD64 address,
                            char* out, size_t outLen) noexcept {
    IMAGEHLP_MODULE64 modInfo;
    ZeroMemory(&modInfo, sizeof(modInfo));
    modInfo.SizeOfStruct = sizeof(modInfo);

    if (SymGetModuleInfo64(hProcess, address, &modInfo)) {
        const DWORD64 base = modInfo.BaseOfImage;
        std::snprintf(out, outLen, "%s+0x%llX",
                      modInfo.ImageName,
                      static_cast<unsigned long long>(address - base));
    } else {
        std::snprintf(out, outLen, "<unmapped>");
    }
}

// ---------------------------------------------------------------------------
// Dynamically-loaded version.dll entry points.
// Avoids requiring -lversion at link time (relevant for MinGW/GCC).
// ---------------------------------------------------------------------------
typedef struct tagVS_FIXEDFILEINFO_LOCAL {
    DWORD dwSignature;
    DWORD dwStrucVersion;
    DWORD dwFileVersionMS;
    DWORD dwFileVersionLS;
    DWORD dwProductVersionMS;
    DWORD dwProductVersionLS;
    DWORD dwFileFlagsMask;
    DWORD dwFileFlags;
    DWORD dwFileOS;
    DWORD dwFileType;
    DWORD dwFileSubtype;
    DWORD dwFileDateMS;
    DWORD dwFileDateLS;
} VS_FIXEDFILEINFO_LOCAL;

typedef BOOL  (WINAPI *PFN_GetFileVersionInfoA)(LPCSTR, DWORD, DWORD, LPVOID);
typedef DWORD (WINAPI *PFN_GetFileVersionInfoSizeA)(LPCSTR, LPDWORD);
typedef BOOL  (WINAPI *PFN_VerQueryValueA)(LPCVOID, LPCSTR, LPVOID*, PUINT);

struct VersionApi {
    PFN_GetFileVersionInfoA     GetFileVersionInfoA     = nullptr;
    PFN_GetFileVersionInfoSizeA GetFileVersionInfoSizeA = nullptr;
    PFN_VerQueryValueA          VerQueryValueA          = nullptr;
    bool loaded = false;
};

const VersionApi& GetVersionApi() noexcept {
    static VersionApi api;
    static std::atomic_flag loading = ATOMIC_FLAG_INIT;
    if (api.loaded) {
        return api;
    }
    if (loading.test_and_set()) {
        return api; // another thread is loading; return empty
    }

    HMODULE h = LoadLibraryA("version.dll");
    if (h != nullptr) {
        FARPROC p1 = GetProcAddress(h, "GetFileVersionInfoA");
        FARPROC p2 = GetProcAddress(h, "GetFileVersionInfoSizeA");
        FARPROC p3 = GetProcAddress(h, "VerQueryValueA");
        if (p1 != nullptr) std::memcpy(&api.GetFileVersionInfoA,     &p1, sizeof(p1));
        if (p2 != nullptr) std::memcpy(&api.GetFileVersionInfoSizeA, &p2, sizeof(p2));
        if (p3 != nullptr) std::memcpy(&api.VerQueryValueA,          &p3, sizeof(p3));
    }
    api.loaded = true;
    return api;
}

// ---------------------------------------------------------------------------
// C++ exception info extraction (MSVC EH ABI).
// ---------------------------------------------------------------------------
struct MSVC_TypeDescriptor {
    void* vftable;
    void* spare;
    char name[1];
};

struct MSVC_CatchableType {
    unsigned int properties;
    void* pType;
};

struct MSVC_CTArray {
    int count;
    MSVC_CatchableType* types[1];
};

struct MSVC_ThrowInfo {
    unsigned int attributes;
    void* pmfnUnwind;
    void* pForwardCompat;
    MSVC_CTArray* pCatchableTypeArray;
};

bool ExtractCppExceptionInfo(const EXCEPTION_RECORD* rec,
                             char* typeOut, size_t typeOutLen,
                             char* msgOut,  size_t msgOutLen) noexcept {
    if (typeOut && typeOutLen) typeOut[0] = '\0';
    if (msgOut  && msgOutLen)  msgOut[0]  = '\0';

    if (rec == nullptr || rec->ExceptionCode != 0xE06D7363) {
        return false;
    }
    if (rec->NumberParameters < 3) {
        return false;
    }

    const ULONG_PTR magic = rec->ExceptionInformation[0];
    if (magic != 0x19930520 && magic != 0x19930521 && magic != 0x19930522) {
        return false;
    }

    void* obj = reinterpret_cast<void*>(rec->ExceptionInformation[1]);
    auto* throwInfo = reinterpret_cast<MSVC_ThrowInfo*>(rec->ExceptionInformation[2]);
    if (throwInfo == nullptr || throwInfo->pCatchableTypeArray == nullptr) {
        return false;
    }
    if (throwInfo->pCatchableTypeArray->count <= 0) {
        return false;
    }

    auto* td = reinterpret_cast<MSVC_TypeDescriptor*>(
        throwInfo->pCatchableTypeArray->types[0]->pType);
    if (td == nullptr || td->name[0] == '\0') {
        return false;
    }

    char demangled[256] = {0};
    if (UnDecorateSymbolName(td->name, demangled, sizeof(demangled),
                             UNDNAME_NAME_ONLY) == 0) {
        std::snprintf(demangled, sizeof(demangled), "%s", td->name);
    }
    std::snprintf(typeOut, typeOutLen, "%s", demangled);

    bool isStdException = false;
    for (int i = 0; i < throwInfo->pCatchableTypeArray->count; ++i) {
        MSVC_CatchableType* ct = throwInfo->pCatchableTypeArray->types[i];
        if (ct == nullptr) continue;
        auto* ctd = reinterpret_cast<MSVC_TypeDescriptor*>(ct->pType);
        if (ctd == nullptr) continue;
        if (std::strstr(ctd->name, "AVexception@std@@") != nullptr ||
            std::strstr(ctd->name, "AVbad_alloc@std@@") != nullptr) {
            isStdException = true;
            break;
        }
    }

    if (isStdException && obj != nullptr) {
        CRASH_TRY {
            auto* ex = reinterpret_cast<std::exception*>(obj);
            std::snprintf(msgOut, msgOutLen, "%s", ex->what());
        }
        CRASH_EXCEPT {
            std::snprintf(msgOut, msgOutLen, "(what() raised)");
        }
    }

    return true;
}

// ---------------------------------------------------------------------------
// Register dump
// ---------------------------------------------------------------------------
void DumpRegisters(HANDLE hLog, const CONTEXT& c) noexcept {
#if defined(_M_X64) || defined(__x86_64__)
    WriteLogFormatted(hLog, "Registers:\n");
    WriteLogFormatted(hLog, "  RAX=%016llX RBX=%016llX RCX=%016llX RDX=%016llX\n",
                      static_cast<unsigned long long>(c.Rax),
                      static_cast<unsigned long long>(c.Rbx),
                      static_cast<unsigned long long>(c.Rcx),
                      static_cast<unsigned long long>(c.Rdx));
    WriteLogFormatted(hLog, "  RSI=%016llX RDI=%016llX RBP=%016llX RSP=%016llX\n",
                      static_cast<unsigned long long>(c.Rsi),
                      static_cast<unsigned long long>(c.Rdi),
                      static_cast<unsigned long long>(c.Rbp),
                      static_cast<unsigned long long>(c.Rsp));
    WriteLogFormatted(hLog, "  R8 =%016llX R9 =%016llX R10=%016llX R11=%016llX\n",
                      static_cast<unsigned long long>(c.R8),
                      static_cast<unsigned long long>(c.R9),
                      static_cast<unsigned long long>(c.R10),
                      static_cast<unsigned long long>(c.R11));
    WriteLogFormatted(hLog, "  R12=%016llX R13=%016llX R14=%016llX R15=%016llX\n",
                      static_cast<unsigned long long>(c.R12),
                      static_cast<unsigned long long>(c.R13),
                      static_cast<unsigned long long>(c.R14),
                      static_cast<unsigned long long>(c.R15));
    WriteLogFormatted(hLog, "  RIP=%016llX EFLAGS=%08lX\n",
                      static_cast<unsigned long long>(c.Rip),
                      static_cast<unsigned long>(c.EFlags));
#elif defined(_M_IX86) || defined(__i386__)
    WriteLogFormatted(hLog, "Registers:\n");
    WriteLogFormatted(hLog, "  EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX\n",
                      static_cast<unsigned long>(c.Eax),
                      static_cast<unsigned long>(c.Ebx),
                      static_cast<unsigned long>(c.Ecx),
                      static_cast<unsigned long>(c.Edx));
    WriteLogFormatted(hLog, "  ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX\n",
                      static_cast<unsigned long>(c.Esi),
                      static_cast<unsigned long>(c.Edi),
                      static_cast<unsigned long>(c.Ebp),
                      static_cast<unsigned long>(c.Esp));
    WriteLogFormatted(hLog, "  EIP=%08lX EFLAGS=%08lX\n",
                      static_cast<unsigned long>(c.Eip),
                      static_cast<unsigned long>(c.EFlags));
#elif defined(_M_ARM64) || defined(__aarch64__)
    WriteLogFormatted(hLog, "Registers:\n");
    WriteLogFormatted(hLog, "  X0 =%016llX X1 =%016llX X2 =%016llX X3 =%016llX\n",
                      static_cast<unsigned long long>(c.X0),
                      static_cast<unsigned long long>(c.X1),
                      static_cast<unsigned long long>(c.X2),
                      static_cast<unsigned long long>(c.X3));
    WriteLogFormatted(hLog, "  X28=%016llX FP =%016llX LR =%016llX SP =%016llX\n",
                      static_cast<unsigned long long>(c.X28),
                      static_cast<unsigned long long>(c.Fp),
                      static_cast<unsigned long long>(c.Lr),
                      static_cast<unsigned long long>(c.Sp));
    WriteLogFormatted(hLog, "  PC =%016llX\n",
                      static_cast<unsigned long long>(c.Pc));
#endif
}

// ---------------------------------------------------------------------------
// Code bytes around a given address
// ---------------------------------------------------------------------------
void DumpCodeBytes(HANDLE hProcess, HANDLE hLog, DWORD64 rip) noexcept {
    const DWORD64 base = rip & ~0xFULL;
    unsigned char buf[64] = {0};
    SIZE_T got = 0;
    if (!ReadProcessMemory(hProcess, reinterpret_cast<LPCVOID>(base),
                           buf, sizeof(buf), &got) || got == 0) {
        WriteLogFormatted(hLog, "Code bytes: (unreadable at 0x%016llX)\n",
                          static_cast<unsigned long long>(base));
        return;
    }

    WriteLogFormatted(hLog, "Code at 0x%016llX:\n",
                      static_cast<unsigned long long>(base));
    for (size_t i = 0; i < got; i += 16) {
        char line[160] = {0};
        int off = std::snprintf(line, sizeof(line), "  %016llX ",
            static_cast<unsigned long long>(base + i));
        for (size_t j = 0; j < 16 && (i + j) < got; ++j) {
            off += std::snprintf(line + off, sizeof(line) - static_cast<size_t>(off),
                                 "%02X ", buf[i + j]);
        }
        std::snprintf(line + off, sizeof(line) - static_cast<size_t>(off), "\n");
        WriteLogFormatted(hLog, "%s", line);
    }
}

// ---------------------------------------------------------------------------
// Memory region info around the faulting address
// ---------------------------------------------------------------------------
void DumpMemoryInfo(HANDLE hLog, ULONG_PTR targetAddr) noexcept {
    MEMORY_BASIC_INFORMATION mbi;
    ZeroMemory(&mbi, sizeof(mbi));
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(targetAddr),
                      &mbi, sizeof(mbi))) {
        WriteLogFormatted(hLog, "  Target memory: <VirtualQuery failed>\n");
        return;
    }

    const char* state =
        mbi.State == MEM_COMMIT  ? "committed" :
        mbi.State == MEM_RESERVE ? "reserved"  :
        mbi.State == MEM_FREE    ? "free"      : "unknown";

    const char* protect = "unknown";
    if (mbi.Protect & PAGE_GUARD)                     protect = "guard";
    else if (mbi.Protect & PAGE_NOACCESS)             protect = "noaccess";
    else if (mbi.Protect & PAGE_READONLY)             protect = "readonly";
    else if (mbi.Protect & PAGE_READWRITE)            protect = "readwrite";
    else if (mbi.Protect & PAGE_WRITECOPY)            protect = "writecopy";
    else if (mbi.Protect & PAGE_EXECUTE)              protect = "execute";
    else if (mbi.Protect & PAGE_EXECUTE_READ)         protect = "execute_read";
    else if (mbi.Protect & PAGE_EXECUTE_READWRITE)    protect = "execute_readwrite";
    else if (mbi.Protect & PAGE_EXECUTE_WRITECOPY)    protect = "execute_writecopy";

    WriteLogFormatted(hLog,
        "  Target memory: %s / %s / base=0x%p size=0x%llX\n",
        state, protect, mbi.BaseAddress,
        static_cast<unsigned long long>(mbi.RegionSize));
}

// ---------------------------------------------------------------------------
// Loaded module enumeration with file versions (version.dll loaded at runtime)
// ---------------------------------------------------------------------------
void DumpModules(HANDLE hProcess, HANDLE hLog) noexcept {
    HMODULE mods[1024];
    DWORD needed = 0;
    if (!EnumProcessModules(hProcess, mods, sizeof(mods), &needed)) {
        WriteLogFormatted(hLog, "Loaded modules: <EnumProcessModules failed>\n");
        return;
    }

    const DWORD count = needed / sizeof(HMODULE);
    WriteLogFormatted(hLog, "Loaded modules (%lu):\n",
                      static_cast<unsigned long>(count));

    const VersionApi& vap = GetVersionApi();

    for (DWORD i = 0; i < count && i < 1024; ++i) {
        char path[MAX_PATH] = {0};
        GetModuleFileNameExA(hProcess, mods[i], path, MAX_PATH);

        char version[64] = "?.?.?.?";

        if (vap.GetFileVersionInfoSizeA != nullptr &&
            vap.GetFileVersionInfoA     != nullptr &&
            vap.VerQueryValueA          != nullptr) {
            DWORD dummy = 0;
            DWORD sz = vap.GetFileVersionInfoSizeA(path, &dummy);
            if (sz > 0) {
                std::vector<char> data(sz);
                if (vap.GetFileVersionInfoA(path, 0, sz, data.data())) {
                    VS_FIXEDFILEINFO_LOCAL* ffi = nullptr;
                    UINT len = 0;
                    if (vap.VerQueryValueA(data.data(), "\\",
                                           reinterpret_cast<void**>(&ffi), &len) &&
                        ffi != nullptr) {
                        std::snprintf(version, sizeof(version), "%u.%u.%u.%u",
                            static_cast<unsigned>(HIWORD(ffi->dwFileVersionMS)),
                            static_cast<unsigned>(LOWORD(ffi->dwFileVersionMS)),
                            static_cast<unsigned>(HIWORD(ffi->dwFileVersionLS)),
                            static_cast<unsigned>(LOWORD(ffi->dwFileVersionLS)));
                    }
                }
            }
        }

        WriteLogFormatted(hLog, "  0x%p  %-16s  %s\n",
                          reinterpret_cast<void*>(mods[i]), version, path);
    }
}

// ---------------------------------------------------------------------------
// Process-level context
// ---------------------------------------------------------------------------
void DumpProcessInfo(HANDLE hLog) noexcept {
    char cwd[MAX_PATH] = {0};
    char path[MAX_PATH] = {0};
    GetCurrentDirectoryA(MAX_PATH, cwd);
    GetModuleFileNameA(nullptr, path, MAX_PATH);

    WriteLogFormatted(hLog, "Executable:  %s\n", path);
    WriteLogFormatted(hLog, "CWD:         %s\n", cwd);
    WriteLogFormatted(hLog, "CommandLine: %s\n", GetCommandLineA());
    WriteLogFormatted(hLog, "LastError:   %lu\n",
                      static_cast<unsigned long>(GetLastError()));

    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (ntdll != nullptr) {
        typedef LONG (WINAPI *RtlGetVersionFn)(PRTL_OSVERSIONINFOW);

        FARPROC proc = GetProcAddress(ntdll, "RtlGetVersion");
        RtlGetVersionFn fn = nullptr;
        static_assert(sizeof(fn) == sizeof(proc),
                      "function pointer size mismatch");
        std::memcpy(&fn, &proc, sizeof(fn));

        if (fn != nullptr) {
            RTL_OSVERSIONINFOW vi;
            ZeroMemory(&vi, sizeof(vi));
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (fn(&vi) == 0) {
                WriteLogFormatted(hLog, "OS:          %lu.%lu.%lu\n",
                                  static_cast<unsigned long>(vi.dwMajorVersion),
                                  static_cast<unsigned long>(vi.dwMinorVersion),
                                  static_cast<unsigned long>(vi.dwBuildNumber));
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Stack walking helper
// ---------------------------------------------------------------------------
void WalkStack(HANDLE hProcess, HANDLE hThread, CONTEXT* ctx,
               HANDLE hLog) noexcept {
    if (ctx == nullptr) {
        WriteLogFormatted(hLog, "  (no context)\n");
        return;
    }

    STACKFRAME64 frame;
    ZeroMemory(&frame, sizeof(frame));

    DWORD machineType = IMAGE_FILE_MACHINE_UNKNOWN;

#if defined(_M_X64) || defined(__x86_64__)
    machineType = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset    = ctx->Rip;
    frame.AddrPC.Mode      = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Rbp;
    frame.AddrFrame.Mode   = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Rsp;
    frame.AddrStack.Mode   = AddrModeFlat;
#elif defined(_M_IX86) || defined(__i386__)
    machineType = IMAGE_FILE_MACHINE_I386;
    frame.AddrPC.Offset    = ctx->Eip;
    frame.AddrPC.Mode      = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Ebp;
    frame.AddrFrame.Mode   = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Esp;
    frame.AddrStack.Mode   = AddrModeFlat;
#elif defined(_M_ARM64) || defined(__aarch64__)
    machineType = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset    = ctx->Pc;
    frame.AddrPC.Mode      = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Fp;
    frame.AddrFrame.Mode   = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Sp;
    frame.AddrStack.Mode   = AddrModeFlat;
#else
    (void)machineType;
    WriteLogFormatted(hLog, "  (unsupported machine type)\n");
    return;
#endif

    alignas(SYMBOL_INFO) char symbolBuffer[sizeof(SYMBOL_INFO) + 512 * sizeof(char)];
    PSYMBOL_INFO pSymbol = reinterpret_cast<PSYMBOL_INFO>(symbolBuffer);
    ZeroMemory(pSymbol, sizeof(symbolBuffer));
    pSymbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    pSymbol->MaxNameLen   = 512;

    IMAGEHLP_LINE64 lineInfo;
    ZeroMemory(&lineInfo, sizeof(lineInfo));
    lineInfo.SizeOfStruct = sizeof(IMAGEHLP_LINE64);

    int frameIndex = 0;
    constexpr int MAX_FRAMES = 64;

    while (frameIndex < MAX_FRAMES) {
        BOOL ok = StackWalk64(
            machineType,
            hProcess,
            hThread,
            &frame,
            ctx,
            nullptr,
            SymFunctionTableAccess64,
            SymGetModuleBase64,
            nullptr);

        if (!ok || frame.AddrPC.Offset == 0) {
            break;
        }

        const DWORD64 address = frame.AddrPC.Offset;
        DWORD64 symbolDisplacement = 0;
        DWORD lineDisplacement = 0;

        const char* symbolName = "(Unknown Function)";
        if (SymFromAddr(hProcess, address, &symbolDisplacement, pSymbol)) {
            symbolName = pSymbol->Name;
        }

        char moduleAddr[280] = {0};
        ResolveAddressToModule(hProcess, address, moduleAddr, sizeof(moduleAddr));

        BOOL hasLine = SymGetLineFromAddr64(hProcess, address,
                                            &lineDisplacement, &lineInfo);

        if (hasLine) {
            WriteLogFormatted(hLog,
                "  [%02d] 0x%016llX  %-50s  (%s)\n"
                "       Source: %s:%lu\n",
                frameIndex,
                static_cast<unsigned long long>(address),
                symbolName,
                moduleAddr,
                lineInfo.FileName,
                static_cast<unsigned long>(lineInfo.LineNumber));
        } else {
            WriteLogFormatted(hLog,
                "  [%02d] 0x%016llX  %-50s  (%s +0x%llX)\n",
                frameIndex,
                static_cast<unsigned long long>(address),
                symbolName,
                moduleAddr,
                static_cast<unsigned long long>(symbolDisplacement));
        }

        ++frameIndex;
    }

    if (frameIndex == 0) {
        WriteLogFormatted(hLog, "  (no stack frames could be walked)\n");
    }
}

// ---------------------------------------------------------------------------
// Enumerate every thread in the process and walk its stack.
// ---------------------------------------------------------------------------
void DumpAllThreads(HANDLE hProcess, HANDLE hLog, DWORD crashingTid) noexcept {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        WriteLogFormatted(hLog, "(could not enumerate threads)\n");
        return;
    }

    THREADENTRY32 te;
    ZeroMemory(&te, sizeof(te));
    te.dwSize = sizeof(te);

    const DWORD pid = GetCurrentProcessId();

    if (Thread32First(snapshot, &te)) {
        do {
            if (te.th32OwnerProcessID != pid) continue;
            if (te.th32ThreadID == crashingTid) continue;

            HANDLE th = OpenThread(
                THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
                THREAD_QUERY_INFORMATION,
                FALSE, te.th32ThreadID);
            if (th == nullptr) continue;

            if (SuspendThread(th) == static_cast<DWORD>(-1)) {
                CloseHandle(th);
                continue;
            }

            CONTEXT ctx;
            ZeroMemory(&ctx, sizeof(ctx));
            ctx.ContextFlags = CONTEXT_FULL;

            if (GetThreadContext(th, &ctx)) {
                WriteLogFormatted(hLog,
                    "\n--- Thread %lu (suspended) ---\n",
                    static_cast<unsigned long>(te.th32ThreadID));
                WalkStack(hProcess, th, &ctx, hLog);
            }

            ResumeThread(th);
            CloseHandle(th);
        } while (Thread32Next(snapshot, &te));
    }

    CloseHandle(snapshot);
}

// ---------------------------------------------------------------------------
// The top-level exception filter
// ---------------------------------------------------------------------------
LONG WINAPI TopLevelExceptionFilter(EXCEPTION_POINTERS* pException) noexcept {
    if (g_crashHandling.test_and_set()) {
        TerminateProcess(GetCurrentProcess(), 1);
    }

    HANDLE hProcess = GetCurrentProcess();
    HANDLE hThread  = GetCurrentThread();

    char logPath[MAX_PATH] = {0};
    if (!BuildOutputPath("crash_log.txt", logPath)) {
        std::snprintf(logPath, sizeof(logPath), "crash_log.txt");
    }

    HANDLE hLogFile = CreateFileA(
        logPath,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    // ---- Header -----------------------------------------------------------
    std::time_t now = std::time(nullptr);
    std::tm tmBuf;
    ZeroMemory(&tmBuf, sizeof(tmBuf));
    gmtime_s(&tmBuf, &now);

    char timeStr[64] = {0};
    std::strftime(timeStr, sizeof(timeStr), "%Y-%m-%d %H:%M:%S UTC", &tmBuf);

    WriteLogFormatted(hLogFile, "======================================================================\n");
    WriteLogFormatted(hLogFile, "                      CRASH REPORT DETECTED                           \n");
    WriteLogFormatted(hLogFile, "======================================================================\n");
    const auto fullVer = core::version::GetFullString();
    const auto commitHash = core::version::GetCommitHash();
    WriteLogFormatted(hLogFile, "Build:       %.*s\n", static_cast<int>(fullVer.size()), fullVer.data());
    WriteLogFormatted(hLogFile, "Git Commit:  %.*s (Dirty: %s)\n", static_cast<int>(commitHash.size()), commitHash.data(), core::version::IsDirty() ? "true" : "false");
    WriteLogFormatted(hLogFile, "Time:        %s\n", timeStr);
    WriteLogFormatted(hLogFile, "Process ID:  %lu\n",
                      static_cast<unsigned long>(GetCurrentProcessId()));
    WriteLogFormatted(hLogFile, "Thread ID:   %lu\n",
                      static_cast<unsigned long>(GetCurrentThreadId()));

    DumpProcessInfo(hLogFile);

    // ---- Exception details ------------------------------------------------
    DWORD exceptionCode = 0;
    void* exceptionAddr = nullptr;
    const EXCEPTION_RECORD* rec = nullptr;

    if (pException != nullptr && pException->ExceptionRecord != nullptr) {
        rec = pException->ExceptionRecord;
        exceptionCode = rec->ExceptionCode;
        exceptionAddr = rec->ExceptionAddress;
    }

    WriteLogFormatted(hLogFile, "\n");
    WriteLogFormatted(hLogFile, "Exception:   0x%08lX (%s)\n",
                      static_cast<unsigned long>(exceptionCode),
                      GetExceptionCodeString(exceptionCode));

    if (exceptionCode == 0xE06D7363 && rec != nullptr) {
        char cppType[256] = {0};
        char cppMsg[1024] = {0};
        if (ExtractCppExceptionInfo(rec, cppType, sizeof(cppType),
                                    cppMsg, sizeof(cppMsg))) {
            WriteLogFormatted(hLogFile, "C++ type:    %s\n", cppType);
            if (cppMsg[0] != '\0') {
                WriteLogFormatted(hLogFile, "C++ message: %s\n", cppMsg);
            }
        }
    }

    if (exceptionAddr != nullptr) {
        char moduleAddr[280] = {0};
        ResolveAddressToModule(hProcess,
                               reinterpret_cast<DWORD64>(exceptionAddr),
                               moduleAddr, sizeof(moduleAddr));
        WriteLogFormatted(hLogFile, "Offending:   0x%p  (%s)\n",
                          exceptionAddr, moduleAddr);
    }

    if (rec != nullptr && rec->ExceptionRecord != nullptr) {
        WriteLogFormatted(hLogFile, "Exception chain:\n");
        for (const EXCEPTION_RECORD* r = rec->ExceptionRecord;
             r != nullptr; r = r->ExceptionRecord) {
            WriteLogFormatted(hLogFile,
                "  code=0x%08lX addr=0x%p params=%lu\n",
                static_cast<unsigned long>(r->ExceptionCode),
                r->ExceptionAddress,
                static_cast<unsigned long>(r->NumberParameters));
        }
    }

    if (rec != nullptr) {
        if ((exceptionCode == EXCEPTION_ACCESS_VIOLATION ||
             exceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
            rec->NumberParameters >= 2) {
            const ULONG_PTR accessType = rec->ExceptionInformation[0];
            const ULONG_PTR targetAddr = rec->ExceptionInformation[1];
            const char* op = (accessType == 0) ? "Read from" :
                             (accessType == 1) ? "Write to" :
                             (accessType == 8) ? "Execute at" : "Access";
            WriteLogFormatted(hLogFile,
                "Details:     Access Violation: %s memory address 0x%016llX\n",
                op, static_cast<unsigned long long>(targetAddr));
            DumpMemoryInfo(hLogFile, targetAddr);
        } else if (exceptionCode == EXCEPTION_STACK_OVERFLOW) {
            WriteLogFormatted(hLogFile, "Details:     Thread stack exhausted (Stack Overflow)\n");
        } else if (exceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION) {
            WriteLogFormatted(hLogFile, "Details:     CPU executed an invalid or undefined opcode\n");
        } else if (exceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO) {
            WriteLogFormatted(hLogFile, "Details:     Integer division by zero\n");
        } else if (exceptionCode == EXCEPTION_FLT_DIVIDE_BY_ZERO) {
            WriteLogFormatted(hLogFile, "Details:     Floating-point division by zero\n");
        }
    }

    // ---- Registers and code bytes ----------------------------------------
    if (pException != nullptr && pException->ContextRecord != nullptr) {
        WriteLogFormatted(hLogFile, "\n");
        DumpRegisters(hLogFile, *pException->ContextRecord);

        DWORD64 ip = 0;
#if defined(_M_X64) || defined(__x86_64__)
        ip = pException->ContextRecord->Rip;
#elif defined(_M_IX86) || defined(__i386__)
        ip = pException->ContextRecord->Eip;
#elif defined(_M_ARM64) || defined(__aarch64__)
        ip = pException->ContextRecord->Pc;
#endif
        if (ip != 0) {
            DumpCodeBytes(hProcess, hLogFile, ip);
        }
    }

    // ---- Loaded modules ---------------------------------------------------
    WriteLogFormatted(hLogFile, "\n");
    DumpModules(hProcess, hLogFile);

    // ---- Call stack (crashing thread) ------------------------------------
    WriteLogFormatted(hLogFile, "\n----------------------------------------------------------------------\n");
    WriteLogFormatted(hLogFile, "                 CALL STACK (CRASHING THREAD %lu)                     \n",
                      static_cast<unsigned long>(GetCurrentThreadId()));
    WriteLogFormatted(hLogFile, "----------------------------------------------------------------------\n");

    if (pException != nullptr && pException->ContextRecord != nullptr) {
        CONTEXT contextCopy = *pException->ContextRecord;
        WalkStack(hProcess, hThread, &contextCopy, hLogFile);
    } else {
        WriteLogFormatted(hLogFile, "  (Exception context record unavailable)\n");
    }

    // ---- All other threads ------------------------------------------------
    WriteLogFormatted(hLogFile, "\n----------------------------------------------------------------------\n");
    WriteLogFormatted(hLogFile, "                            ALL THREADS                               \n");
    WriteLogFormatted(hLogFile, "----------------------------------------------------------------------\n");
    DumpAllThreads(hProcess, hLogFile, GetCurrentThreadId());

    WriteLogFormatted(hLogFile, "\n----------------------------------------------------------------------\n\n");

    // ---- Minidump ---------------------------------------------------------
    char dumpPath[MAX_PATH] = {0};
    if (!BuildOutputPath("crash_dump.dmp", dumpPath)) {
        std::snprintf(dumpPath, sizeof(dumpPath), "crash_dump.dmp");
    }

    HANDLE hDumpFile = CreateFileA(
        dumpPath,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (hDumpFile != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION dumpExceptionInfo;
        dumpExceptionInfo.ThreadId          = GetCurrentThreadId();
        dumpExceptionInfo.ExceptionPointers = pException;
        dumpExceptionInfo.ClientPointers    = FALSE;

        const MINIDUMP_TYPE dumpFlags = static_cast<MINIDUMP_TYPE>(
            MiniDumpWithDataSegs                   |
            MiniDumpWithFullMemory                 |
            MiniDumpWithFullMemoryInfo             |
            MiniDumpWithHandleData                 |
            MiniDumpWithThreadInfo                 |
            MiniDumpWithUnloadedModules            |
            MiniDumpWithProcessThreadData          |
            MiniDumpWithIndirectlyReferencedMemory |
            MiniDumpWithTokenInformation);

        BOOL dumpSuccess = MiniDumpWriteDump(
            hProcess,
            GetCurrentProcessId(),
            hDumpFile,
            dumpFlags,
            (pException != nullptr ? &dumpExceptionInfo : nullptr),
            nullptr,
            nullptr);

        if (dumpSuccess) {
            WriteLogFormatted(hLogFile,
                "Minidump written successfully to %s\n", dumpPath);
        } else {
            WriteLogFormatted(hLogFile,
                "MiniDumpWriteDump failed with error code: %lu\n",
                static_cast<unsigned long>(GetLastError()));
        }

        FlushFileBuffers(hDumpFile);
        CloseHandle(hDumpFile);
    } else {
        WriteLogFormatted(hLogFile,
            "Failed to create minidump file: %lu\n",
            static_cast<unsigned long>(GetLastError()));
    }

    // ---- Footer -----------------------------------------------------------
    WriteLogFormatted(hLogFile, "======================================================================\n");
    WriteLogFormatted(hLogFile, "                      END OF CRASH REPORT                             \n");
    WriteLogFormatted(hLogFile, "======================================================================\n");

    if (hLogFile != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(hLogFile);
        CloseHandle(hLogFile);
    }

    return EXCEPTION_EXECUTE_HANDLER;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------
void CrashHandler::Init() noexcept {
    ULONG stackGuarantee = 64 * 1024;
    SetThreadStackGuarantee(&stackGuarantee);

    SymSetOptions(SYMOPT_DEFERRED_LOADS |
                  SYMOPT_UNDNAME        |
                  SYMOPT_LOAD_LINES     |
                  SYMOPT_FAIL_CRITICAL_ERRORS);

    char exeDir[MAX_PATH] = {0};
    if (GetModuleFileNameA(nullptr, exeDir, MAX_PATH) != 0) {
        char* slash = std::strrchr(exeDir, '\\');
        if (slash != nullptr) {
            *slash = '\0';
        }
    }

    SymInitialize(GetCurrentProcess(),
                  (exeDir[0] != '\0' ? exeDir : nullptr),
                  TRUE);

    SetUnhandledExceptionFilter(TopLevelExceptionFilter);

    std::set_terminate([]() noexcept {
        auto ex = std::current_exception();
        if (ex) {
            try {
                std::rethrow_exception(ex);
            } catch (const std::exception& e) {
                WriteLogFormatted(INVALID_HANDLE_VALUE,
                    "\n[CrashHandler] std::terminate: %s\n", e.what());
            } catch (...) {
                WriteLogFormatted(INVALID_HANDLE_VALUE,
                    "\n[CrashHandler] std::terminate: unknown C++ exception\n");
            }
        } else {
            WriteLogFormatted(INVALID_HANDLE_VALUE,
                "\n[CrashHandler] std::terminate (no active exception)\n");
        }

        RaiseException(EXCEPTION_NONCONTINUABLE_EXCEPTION,
                       EXCEPTION_NONCONTINUABLE, 0, nullptr);
    });
}

} // namespace core

#else // Non-Windows

namespace core {

void CrashHandler::Init() noexcept {
    // Non-Windows stub.
}

} // namespace core

#endif