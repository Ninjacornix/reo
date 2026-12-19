#pragma once
#include <cstdint>

namespace reo::graphics {
class ScanoutBacklog {
    unsigned consecutive_ = 0;
    bool twoBehind_ = false;

public:
    bool canRetire() const { return consecutive_ < 2; }

    // Only observe eligible progressive markers. Reset on any protected frame.
    bool retire(uint64_t now, uint64_t captured) {
        const auto lag = now > captured ? now - captured : 0;
        // React one tick earlier to a growing queue, without dropping frames
        // for a constant pipeline delay or a single three-tick spike.
        if (canRetire() && (lag > 3 || (twoBehind_ && lag == 3))) {
            twoBehind_ = false;
            ++consecutive_;
            return true;
        }
        consecutive_ = 0;
        twoBehind_ = lag == 2;
        return false;
    }
};
}
