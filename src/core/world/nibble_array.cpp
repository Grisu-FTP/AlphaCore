#include "core/world/nibble_array.hpp"

#include <cassert>
#include <cstring>

namespace mc::world {
namespace {

// Whether a plane holds one nibble throughout. **The plane is compared with
// itself four bytes further on**, which is all equal exactly when its bytes
// repeat every four, so the first four say the rest. Both sides are then word
// aligned and memcmp goes a word at a time, where a loop over the bytes -- or
// over words put together from them with shifts, which GCC does not turn into
// one load on the ARM11 -- goes one at a time.
bool isOneNibble(const u8* bytes)
{
    const u8 first = bytes[0];
    return first == nibblePair(first) && bytes[1] == first && bytes[2] == first
           && bytes[3] == first
           && std::memcmp(bytes, bytes + 4, usize(NibbleArray::kBytes - 4)) == 0;
}

}  // namespace

u8* NibbleArray::materialise()
{
    if (!data_) {
        data_.reset(new u8[kBytes]);
        std::memset(data_.get(), nibblePair(uniform_), kBytes);
    }
    return data_.get();
}

NibbleArray NibbleArray::clone() const
{
    NibbleArray copy(uniform_);
    if (data_) {
        std::memcpy(copy.materialise(), data_.get(), kBytes);
    }
    return copy;
}

void NibbleArray::set(int index, u8 value)
{
    assert(index >= 0 && index < kCount);
    value = u8(value & 0x0F);
    // Writing the value a uniform plane already holds must not allocate --
    // relighting rewrites whole sections with the value they already have.
    if (!data_ && value == uniform_) {
        return;
    }
    nibbleSet(materialise(), index, value);
}

void NibbleArray::fill(u8 value)
{
    data_.reset();
    uniform_ = u8(value & 0x0F);
}

bool NibbleArray::assign(ConstByteSpan packed)
{
    if (packed.size() != usize(kBytes)) {
        return false;
    }

    if (isOneNibble(packed.data())) {
        fill(packed[0]);
        return true;
    }

    data_.reset(new u8[kBytes]);
    std::memcpy(data_.get(), packed.data(), kBytes);
    return true;
}

void NibbleArray::compact()
{
    if (!data_) {
        return;
    }

    // The value is read out first: fill() releases the array it came from.
    const u8 value = data_[0];
    if (isOneNibble(data_.get())) {
        fill(value);
    }
}

void NibbleArray::writeTo(u8* dst) const
{
    if (data_) {
        std::memcpy(dst, data_.get(), kBytes);
    } else {
        std::memset(dst, nibblePair(uniform_), kBytes);
    }
}

}  // namespace mc::world
