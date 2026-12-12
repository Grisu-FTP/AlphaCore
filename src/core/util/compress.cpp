#include "core/util/compress.hpp"

#include <zlib.h>

namespace mc::zip {

namespace {

// zlib selects the framing through the windowBits argument: the base window
// size, negated for raw deflate, or +16 for a gzip wrapper.
int windowBits(Wrapper wrapper)
{
    switch (wrapper) {
        case Wrapper::Gzip: return MAX_WBITS + 16;
        case Wrapper::Zlib: return MAX_WBITS;
        case Wrapper::Raw: return -MAX_WBITS;
    }
    return MAX_WBITS;
}

// Decompressed output is written in blocks of this size. Large enough that a
// typical 80 KB chunk column finishes in a handful of iterations, small enough
// that a truncated stream does not commit megabytes before failing.
constexpr usize kOutputBlock = 64 * 1024;

// How large an output a gzip trailer is believed about. A chunk column is 80 KB
// plus its entities, so this covers every one of them; a stream that claims more
// grows in blocks like any other, because a corrupt trailer must not be able to
// commit megabytes of a console's heap before a single byte is decoded.
constexpr usize kMaxHintedOutput = 512 * 1024;

// Deflate cannot expand further than this, so a claim past it is a lie.
constexpr usize kMaxDeflateRatio = 1032;

// The size the last four bytes of a gzip stream say it inflates to, or 0 when
// there is no answer worth acting on. **Only ever a guess at how much room to
// make**: bytes after the stream, a second member or a damaged file all put
// something else there, and `decompress` carries on correctly from a wrong one.
usize gzipSizeHint(ConstByteSpan in, usize maxOutput)
{
    constexpr usize kHeaderAndTrailer = 18;
    if (in.size() < kHeaderAndTrailer) {
        return 0;
    }
    const u8* tail = in.data() + in.size() - 4;
    const u32 size = u32(tail[0]) | (u32(tail[1]) << 8) | (u32(tail[2]) << 16)
                     | (u32(tail[3]) << 24);
    const bool credible = size <= maxOutput && size <= kMaxHintedOutput
                          && size / kMaxDeflateRatio <= in.size();
    return credible ? usize(size) : 0;
}

}  // namespace

bool decompress(ConstByteSpan in, std::vector<u8>& out, Wrapper wrapper, usize maxOutput)
{
    if (in.empty()) {
        return false;
    }

    z_stream stream = {};
    if (inflateInit2(&stream, windowBits(wrapper)) != Z_OK) {
        return false;
    }

    stream.next_in = const_cast<Bytef*>(in.data());
    stream.avail_in = static_cast<uInt>(in.size());

    const usize startSize = out.size();
    int status = Z_OK;

    // **The whole stream in one call, when the trailer says how big it is.** The
    // output is then allocated once at its final size, and Z_FINISH tells zlib
    // it will not be asked to go on, so it never allocates or fills its 32 KB
    // window. When the size was wrong the loop below takes over from here:
    // Z_BUF_ERROR is not fatal, and zlib keeps the window in that case.
    if (const usize hint = wrapper == Wrapper::Gzip ? gzipSizeHint(in, maxOutput) : 0) {
        out.resize(startSize + hint);
        stream.next_out = out.data() + startSize;
        stream.avail_out = static_cast<uInt>(hint);

        status = inflate(&stream, Z_FINISH);
        out.resize(out.size() - stream.avail_out);

        const bool needsRoom = status == Z_BUF_ERROR && stream.avail_out == 0;
        if (status != Z_STREAM_END && !needsRoom) {
            inflateEnd(&stream);
            out.resize(startSize);
            return false;
        }
    }

    while (status != Z_STREAM_END) {
        if (out.size() - startSize >= maxOutput) {
            inflateEnd(&stream);
            out.resize(startSize);
            return false;
        }

        const usize before = out.size();
        const usize block = kOutputBlock;
        out.resize(before + block);

        stream.next_out = out.data() + before;
        stream.avail_out = static_cast<uInt>(block);

        status = inflate(&stream, Z_NO_FLUSH);
        out.resize(out.size() - stream.avail_out);

        if (status == Z_OK || status == Z_STREAM_END) {
            continue;
        }
        // Z_BUF_ERROR with no input left means the stream was truncated; any
        // other code means it was corrupt. Both are unusable.
        inflateEnd(&stream);
        out.resize(startSize);
        return false;
    }

    inflateEnd(&stream);
    return true;
}

bool compress(ConstByteSpan in, std::vector<u8>& out, Wrapper wrapper, int level)
{
    z_stream stream = {};
    if (deflateInit2(&stream, level, Z_DEFLATED, windowBits(wrapper), 8, Z_DEFAULT_STRATEGY) !=
        Z_OK) {
        return false;
    }

    stream.next_in = const_cast<Bytef*>(in.data());
    stream.avail_in = static_cast<uInt>(in.size());

    const usize startSize = out.size();
    out.resize(startSize + deflateBound(&stream, static_cast<uLong>(in.size())));

    stream.next_out = out.data() + startSize;
    stream.avail_out = static_cast<uInt>(out.size() - startSize);

    // deflateBound guarantees one pass is enough, so anything short of
    // Z_STREAM_END here is a real failure rather than a full output buffer.
    const int status = deflate(&stream, Z_FINISH);
    const usize produced = (out.size() - startSize) - stream.avail_out;
    deflateEnd(&stream);

    if (status != Z_STREAM_END) {
        out.resize(startSize);
        return false;
    }
    out.resize(startSize + produced);
    return true;
}

}  // namespace mc::zip
