#include "core/util/math_helper.hpp"

#include <cmath>

namespace mc {

const float* MathHelper::table_ = nullptr;

void MathHelper::ensureBuilt()
{
    if (table_ != nullptr) {
        return;
    }
    // Never freed, and deliberately: it is one allocation for the life of the
    // process, the same 256 KB whenever it is asked for, and handing it back
    // would only give the heap a hole to fragment around.
    float* table = new float[65536];
    for (int i = 0; i < 65536; ++i) {
        // The original's expression, in the original's order: i * PI, then * 2,
        // then / 65536. Reassociating it -- (i * 2 * PI) / 65536, or
        // i * (2*PI/65536) -- changes the last bits of some entries, and those
        // bits reach the cave carver.
        table[i] = float(std::sin(double(i) * 3.141592653589793 * 2.0 / 65536.0));
    }
    // Last: a non-null pointer is what `sin` and `cos` take for a full table.
    table_ = table;
}

const float* MathHelper::table()
{
    ensureBuilt();
    return table_;
}

}  // namespace mc
