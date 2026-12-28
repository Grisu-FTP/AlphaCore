#pragma once

// The menus' colours: 3DAlpha's palette, ours and not Mojang's.

#include "core/util/types.hpp"

namespace mc::gui::palette {

inline constexpr u32 kInk = 0xFFF0F0F0u;
inline constexpr u32 kInkDim = 0xFFA0A0A0u;
inline constexpr u32 kInkTag = 0xFF707070u;  // the tag behind a name, core/net/name_tag.hpp
inline constexpr u32 kInkWarn = 0xFFFFA860u;
inline constexpr u32 kOutline = 0xFF141414u;
inline constexpr u32 kFill = 0xFF6A6A6Au;
inline constexpr u32 kFillSelected = 0xFF7A85A3u;
inline constexpr u32 kFillDisabled = 0xFF4A4A4Au;
inline constexpr u32 kBevelLight = 0x30FFFFFFu;
inline constexpr u32 kBevelDark = 0x40000000u;

// What a1.1.2 writes on a button in (`fk`): grey, pale yellow under the cursor,
// and darker on one that is off.
inline constexpr u32 buttonInk(bool selected, bool enabled = true)
{
    return !enabled ? 0xFFA0A0A0u : selected ? 0xFFFFFFA0u : 0xFFE0E0E0u;
}

}  // namespace mc::gui::palette
