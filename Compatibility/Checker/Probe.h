#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <vector>

namespace nfg {
struct Adapter {
    LUID luid{};
    unsigned vendor{}, device{};
    std::wstring name;
    unsigned long long vramMB{};
};
enum class Check { Graphics, Fsr, XeSS, Dlss, Warp };
enum class Status { Supported, Unsupported, Unknown };
struct Result {
    Status status = Status::Unknown;
    std::wstring detail;
    int maximum = 0; // Reported total multiplier, including the original frame.
};

std::vector<Adapter> adapters();
Result probe(const Adapter& adapter, Check check);
// Returns a loaded, verified module or throws std::runtime_error.
// The short filename is resolved against the checker's runtime manifest.
HMODULE runtime(const wchar_t* filename);
}
