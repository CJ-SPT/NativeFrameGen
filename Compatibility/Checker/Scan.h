#pragma once
#include "Probe.h"
#include <array>

namespace nfg {
enum class State { Waiting, Running, Available, Blocked, Conditional, Unknown };
struct Row {
    const wchar_t* name;
    State state = State::Waiting;
    std::wstring detail;
};
enum Index { Graphics, Fsr, XeSS, Dlss, Dynamic, Warp, Dlaa, Count };
using Rows = std::array<Row, Count>;
const wchar_t* label(State state);
std::wstring gpuName(const Adapter& adapter);
std::wstring report(const Adapter& adapter, const Rows& rows);
std::wstring executable();
int worker(int argc, wchar_t** argv);

class Scan {
    Adapter gpu{};
    Rows rows{};
    HANDLE child = nullptr, mapping = nullptr;
    ULONGLONG deadline = 0;
    int index = 0;
    void stop();
    void launch(Check check);
    void accept(Result result);
public:
    Scan() = default;
    Scan(const Scan&) = delete;
    Scan& operator=(const Scan&) = delete;
    ~Scan() { stop(); }
    void start(const Adapter& selected);
    bool tick();
    bool done() const { return index >= Count; }
    const Rows& results() const { return rows; }
    const Adapter& adapter() const { return gpu; }
};
}
