#include "Scan.h"
#include <bcrypt.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace nfg {
using namespace std;
wstring executable() {
    wstring path(32768, 0);
    DWORD n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (!n || n == path.size()) throw runtime_error("Could not locate checker executable.");
    path.resize(n);
    return path;
}

namespace {
struct Library { const wchar_t* file; const char* sha256; };
constexpr Library libraries[] = {
    {L"amd_fidelityfx_framegeneration_dx12.dll", "1429C91128D59A20120DD09B189A7E7DDFECF7E7B700D825BCE4C4C6E9C0D451"},
    {L"nvngx_dlssg.dll", "8D59D49B36410DD6B62FEF2503A5871D347415BD85D943FA0848563A95DD50C7"},
    {L"nvngx_latewarp.dll", "4CD075C1602458F731480DB39C8C84965FB15C36E77C5ECC3304A6C199A893D2"},
    {L"libxell.dll", "D2030DCD694FDA8F2EC7E044B13E6DB8F0B56D4BA9113A5EFAD334E3F3DED8C7"},
    {L"libxess_fg.dll", "EC5E0C65E075570C6EDE72618BB666D0BE0C2E10B2EA9762C0FE8CB8E375AB27"}
};

struct File {
    HANDLE value;
    ~File() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
struct Hash {
    BCRYPT_HASH_HANDLE value{};
    ~Hash() { if (value) BCryptDestroyHash(value); }
};
string digest(HANDLE file) {
    Hash hash;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash.value, nullptr, 0, nullptr, 0, 0) < 0)
        throw runtime_error("SHA-256 unavailable.");
    BYTE data[65536], bytes[32];
    for (;;) {
        DWORD size{};
        if (!ReadFile(file, data, sizeof data, &size, nullptr)) throw runtime_error("Could not read runtime.");
        if (!size) break;
        if (BCryptHashData(hash.value, data, size, 0) < 0) throw runtime_error("Could not check runtime.");
    }
    if (BCryptFinishHash(hash.value, bytes, sizeof bytes, 0) < 0) throw runtime_error("Could not check runtime.");
    string result;
    for (BYTE b : bytes) {
        constexpr char hex[] = "0123456789ABCDEF";
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

// A single anonymous mapping holds one request and its result. The GPU work
// runs in a disposable process so a faulty driver can't take down the UI.
struct Exchange {
    LUID luid;
    Check check;
    Status status;
    int maximum;
    wchar_t detail[384];
    bool complete;
};
struct View {
    Exchange* p;
    explicit View(HANDLE h) : p(static_cast<Exchange*>(MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Exchange)))) {}
    ~View() { if (p) UnmapViewOfFile(p); }
};
constexpr Check probes[] = {Check::Graphics, Check::Fsr, Check::XeSS, Check::Dlss,
                            Check::Dlss, Check::Warp};
wstring errorText(const exception& error) {
    string message = error.what();
    wstring text(message.begin(), message.end());
    for (auto& c : text) if (c < 32) c = L' ';
    return text;
}
}

HMODULE runtime(const wchar_t* filename) {
    auto it = find_if(begin(libraries), end(libraries), [&](auto& lib) { return !_wcsicmp(lib.file, filename); });
    if (it == end(libraries)) throw runtime_error("Unrecognized runtime.");
    const auto path = filesystem::path(executable()).parent_path() / L"runtimes" / it->file;
    File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    string name = path.filename().string();
    if (file.value == INVALID_HANDLE_VALUE) throw runtime_error("Missing " + name + ". Extract the complete checker ZIP.");
    if (digest(file.value) != it->sha256) throw runtime_error("Unexpected " + name + ". Extract a fresh checker ZIP.");
    auto handle = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    if (!handle) throw runtime_error("Cannot load " + name + " (Windows error " + to_string(GetLastError()) + ").");
    return handle;
}

int worker(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    View shared(reinterpret_cast<HANDLE>(_wcstoui64(argv[2], nullptr, 10)));
    if (!shared.p) return 2;
    auto& data = *shared.p;
    if (data.check < Check::Graphics || data.check > Check::Warp) return 2;
    Result answer;
    try {
        const auto list = adapters();
        auto found = find_if(list.begin(), list.end(), [&](auto& gpu) {
            return gpu.luid.HighPart == data.luid.HighPart && gpu.luid.LowPart == data.luid.LowPart;
        });
        if (found == list.end()) throw runtime_error("GPU disconnected. Restart the checker.");
        answer = probe(*found, data.check);
    } catch (const exception& e) {
        answer = {Status::Unknown, errorText(e)};
    }
    data.status = answer.status;
    data.maximum = answer.maximum;
    wcsncpy_s(data.detail, answer.detail.c_str(), _TRUNCATE);
    data.complete = true;
    return 0;
}

void Scan::stop() {
    if (child) {
        if (WaitForSingleObject(child, 0) == WAIT_TIMEOUT) TerminateProcess(child, ERROR_CANCELLED);
        CloseHandle(child);
        child = nullptr;
    }
    if (mapping) { CloseHandle(mapping); mapping = nullptr; }
}

void Scan::launch(Check check) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(Exchange), nullptr);
    if (!mapping) throw runtime_error("Could not prepare a GPU check.");
    View shared(mapping);
    if (!shared.p) throw runtime_error("Could not open the GPU result buffer.");
    shared.p->luid = gpu.luid;
    shared.p->check = check;
    const wstring path = executable();
    wstring command = L"\"" + path + L"\" --worker " + to_wstring(reinterpret_cast<uintptr_t>(mapping));
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi))
        throw runtime_error("Cannot start the GPU check (Windows error " + to_string(GetLastError()) + ").");
    CloseHandle(pi.hThread);
    child = pi.hProcess;
    deadline = GetTickCount64() + 30000;
    rows[index].state = State::Running;
}

void Scan::start(const Adapter& selected) {
    stop();
    gpu = selected;
    rows = {{ {L"DirectX graphics"}, {L"AMD FSR 2x"}, {L"Intel XeSS"},
              {L"NVIDIA DLSS"}, {L"DLSS Dynamic"}, {L"Reflex 2 Frame Warp"}, {L"NVIDIA DLAA"} }};
    index = 0;
    tick();
}

void Scan::accept(Result r) {
    auto& row = rows[index];
    row.state = r.status == Status::Supported ? State::Available :
                r.status == Status::Unsupported ? State::Blocked : State::Unknown;
    row.detail = r.detail.empty() ? L"No result from the driver." : r.detail;
    const bool gtx = gpu.vendor == 0x10de && gpu.name.find(L"GTX") != wstring::npos;
    if (index == Fsr && row.state == State::Available && gtx) {
        row.state = State::Conditional;
        row.detail = L"FSR initialized. GTX is outside AMD’s supported range.";
    }
    if (index == XeSS && row.state == State::Available)
        row.detail = (r.maximum > 2 ? L"2x to " + to_wstring(r.maximum) + L"x" : wstring(L"2x")) +
                     (gpu.vendor == 0x10de ? L" at 1080p. Turn NVIDIA Reflex off for XeSS." :
                                            L" at 1080p with Intel Xe Low Latency.");
    if (index == Dlss) {
        auto& dyn = rows[Dynamic];
        dyn.state = row.state;
        if (row.state == State::Available) {
            row.detail = r.maximum >= 3 ? L"2x to " + to_wstring(r.maximum) + L"x frame generation."
                                        : L"2x frame generation.";
            dyn.state = r.maximum >= 3 ? State::Available : State::Blocked;
            dyn.detail = r.maximum >= 3 ? L"Adjusts the multiplier to target your refresh rate."
                                        : L"Requires DLSS frame generation at 3x or higher.";
        } else {
            dyn.detail = L"Requires DLSS frame generation at 3x or higher.";
            if (gtx) {
                row.state = dyn.state = State::Blocked;
                row.detail = L"GeForce GTX lacks DLSS frame generation.";
            }
        }
    }
    if (index == Warp) {
        if (gtx) {
            row.state = State::Blocked;
            row.detail = L"Frame Warp requires an RTX GPU.";
        } else if (row.state == State::Available) {
            row.detail = L"Enable Reflex and SeparateHUD. Use alone or with DLSS FG.";
        }
    }
    if (index == Dlaa && gpu.vendor == 0x10de) {
        row.state = gtx ? State::Blocked : State::Conditional;
        row.detail = gtx ? L"GeForce GTX lacks DLSS support." :
                            L"Select DLSS Quality, enable DLAA and check its raid tooltip.";
    }
    ++index;
    if (index == Dynamic) ++index; // Derived only from the DLSS runtime's reported limit.
}

bool Scan::tick() {
    if (done()) return false;
    if (child) {
        const DWORD wait = WaitForSingleObject(child, 0);
        if (wait == WAIT_TIMEOUT && GetTickCount64() < deadline) return false;
        Result result{Status::Unknown, L"The GPU check timed out. Try again after closing GPU-intensive apps."};
        if (wait != WAIT_TIMEOUT) {
            DWORD code{};
            View view(mapping);
            if (GetExitCodeProcess(child, &code) && !code && view.p && view.p->complete)
                result = {view.p->status, view.p->detail, view.p->maximum};
            else {
                wchar_t msg[96];
                swprintf_s(msg, L"Check stopped (0x%08lX). Check your driver and extract the full ZIP.", code);
                result.detail = msg;
            }
        }
        stop();
        accept(result);
    }
    while (!done()) {
        if (index >= Dlss && gpu.vendor != 0x10de) {
            accept({Status::Unsupported, L"Requires an NVIDIA RTX GPU."});
        } else if (index == Dlaa) {
            // The game owns the DLSS importer. This is independent of D3D12 frame generation.
            accept({Status::Unknown});
        } else if (index > Graphics && rows[Graphics].state != State::Available) {
            accept({rows[Graphics].state == State::Blocked ? Status::Unsupported : Status::Unknown,
                    L"Requires the DirectX graphics check to pass."});
        } else {
            try {
                launch(probes[index]);
                break;
            } catch (const exception& e) {
                stop();
                accept({Status::Unknown, errorText(e)});
            }
        }
    }
    return true;
}

const wchar_t* label(State state) {
    switch (state) {
        case State::Waiting: return L"Waiting";
        case State::Running: return L"Checking";
        case State::Available: return L"Available";
        case State::Blocked: return L"Unavailable";
        case State::Conditional: return L"Check in game";
        default: return L"Unverified";
    }
}

wstring gpuName(const Adapter& gpu) {
    return gpu.name + (gpu.vramMB ? L"  ·  " + to_wstring(gpu.vramMB) + L" MB dedicated" : wstring());
}

wstring report(const Adapter& gpu, const Rows& rows) {
    wstring result = L"Native Frame Generation 1.2.0 | SPT 4.1.x and 5.0.x\r\nGPU: " + gpuName(gpu) + L"\r\n";
    for (const auto& row : rows)
        result += wstring(row.name) + L": " + label(row.state) + L" — " + row.detail + L"\r\n";
    result += L"\r\nFrame generation and standalone Frame Warp require SDR, borderless or windowed mode, "
              L"and FSR 3.0 or DLSS upscaling (including DLAA).\r\n"
              L"Available means this GPU and driver passed the runtime check. Game settings, performance and "
              L"image quality are not measured. HAGS = hardware-accelerated GPU scheduling. SM = shader model.\r\n";
    return result;
}
}
