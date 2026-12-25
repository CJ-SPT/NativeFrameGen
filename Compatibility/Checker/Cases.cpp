// Run the production scan state machine and child process protocol with
// deterministic adapter responses. This target does not load vendor DLLs.
#include "Scan.h"
#include <cassert>
#include <cstdio>
#include <stdexcept>

using namespace nfg;

namespace nfg {
std::vector<Adapter> adapters() {
    return {
        {{1,0},0x10de,1,L"GeForce GTX example"},
        {{2,0},0x1002,2,L"Radeon example"},
        {{3,0},0x8086,3,L"Intel example"},
        {{4,0},0x10de,4,L"GeForce RTX example"},
        {{5,0},0x10de,4,L"GeForce RTX example"},
        {{6,0},0x1002,6,L"No D3D12"},
        {{7,0},0x10de,7,L"Driver error"},
    };
}
Result probe(const Adapter& gpu, Check check) {
    unsigned id=gpu.luid.LowPart;
    if(id==6 && check==Check::Graphics) return {Status::Unsupported,L"No DirectX 12"};
    if(id==7 && check==Check::Fsr) ExitProcess(57);
    if(id==7 && check==Check::Dlss) throw std::runtime_error("Driver unavailable");
    if(id==1 && (check==Check::Dlss || check==Check::Warp)) return {Status::Unsupported,L"GTX"};
    if(id==2 && check==Check::XeSS) return {Status::Unsupported,L"Old driver"};
    if(check==Check::Dlss) return {Status::Supported,L"DLSS",id==4 ? 2 : 6};
    if(check==Check::XeSS) return {Status::Supported,L"XeSS",id==3 ? 4 : 2};
    return {Status::Supported,L"Supported",2};
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc>1) return worker(argc,argv);
    auto list=adapters();
    Scan scan;
    scan.start(list[4]); // Switching adapters abandons a pending worker.
    for (const auto& gpu:list) {
        scan.start(gpu);
        while (!scan.done()) { Sleep(5); scan.tick(); }
        auto& rows=scan.results();
        for (const auto& r:rows) assert(r.state!=State::Waiting && r.state!=State::Running);
        switch (gpu.luid.LowPart) {
        case 1:
            assert(rows[Fsr].state==State::Conditional && rows[XeSS].state==State::Available);
            for(int i=Dlss;i<Count;++i) assert(rows[i].state==State::Blocked);
            break;
        case 2:
            assert(rows[Fsr].state==State::Available && rows[XeSS].state==State::Blocked);
            for(int i=Dlss;i<Count;++i) assert(rows[i].state==State::Blocked);
            break;
        case 3:
            assert(rows[XeSS].detail.find(L"4x")!=std::wstring::npos && rows[Warp].state==State::Blocked);
            break;
        case 4:
            assert(rows[Dlss].state==State::Available && rows[Dynamic].state==State::Blocked);
            assert(rows[Dlaa].state==State::Conditional);
            break;
        case 5:
            assert(rows[Dlss].detail.find(L"6x")!=std::wstring::npos && rows[Dynamic].state==State::Available);
            break;
        case 6: for(const auto& r:rows) assert(r.state==State::Blocked); break;
        case 7:
            assert(rows[Fsr].state==State::Unknown && rows[Dlss].state==State::Unknown);
            assert(rows[Dynamic].state==State::Unknown && rows[Warp].state==State::Available);
            break;
        }
        printf("Passed scenario %u\n",gpu.luid.LowPart);
    }
}
