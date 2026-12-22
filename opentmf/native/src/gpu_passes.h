// OpenTMF's gpu_times for auto quality: the host's names put back to TMVS' pass names, in a fixed order (auto quality looks
// its passes up once).
#pragma once

#include "autoquality.h"

namespace tmvs {

class GpuPasses {
public:
    void clear();
    void add(const char* hostName, float ms); // "tmvs/GI", "pack/tmvs-look/fxaa", "host/casters-near"; the game's scene: ignored
    PassTimes times() const;                  // valid while this lives

private:
    static constexpr int kMax = 40;
    float m_ms[kMax] = {};
};

} // namespace tmvs
