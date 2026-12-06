#pragma once

// **The furnace** -- TileEntityFurnace (`TileEntityFurnace`), the one tile entity in the
// column's own list that ticks, and BlockFurnace's lit/unlit swap (`BlockFurnace`'s field).
//
// `TileEntityFurnace`'s method a tick, in its order:
//
//   * a burning furnace spends a tick of its fire;
//   * a cold one with something it can smelt takes its fuel -- the burn time
//     and `currentItemBurnTime` both become the fuel's value, and one item of
//     fuel is used up if there was any;
//   * while it burns and can smelt, the cook clock runs, and at 200 the input
//     becomes one of its result; otherwise the clock is reset to zero;
//   * and if it was burning and is not, or the other way round, the block is
//     swapped between the furnace and the lit furnace **keeping its metadata
//     and its tile entity** -- `setBlockWithNotify` would re-orient the mouth
//     and drop the entry, so both are put back, which is `BlockFurnace`'s field's own order.
//
// The smelting results and burn times are the jar's, asked of `TileEntityFurnace`'s method and
// `TileEntityFurnace`'s method for every id by `tools/genref.java --recipes`. Two consequences
// fall out of them and are not bugs: **a lava bucket burns as a whole item and
// leaves no bucket**, because the fuel slot is decremented like any other; and
// **the output slot is an ordinary slot** on the screen, so a player can put
// anything into it and a furnace whose output holds the wrong item stops.

#include "core/item/item_def.hpp"
#include "core/item/item_stack.hpp"
#include "core/util/types.hpp"

namespace mc::world {
struct TileEntity;
}

namespace mc::tick {

class TickWorld;

inline constexpr int kFurnaceInputSlot = 0;
inline constexpr int kFurnaceFuelSlot = 1;
inline constexpr int kFurnaceOutputSlot = 2;
inline constexpr int kFurnaceSlotCount = 3;

// the test for the value 200.
inline constexpr int kFurnaceCookTicks = 200;

// `TileEntityFurnace`'s method -- what an input smelts into, or -1.
int smeltingResult(item::ItemId input);

// `TileEntityFurnace`'s method -- how many ticks an item burns for, or 0.
int fuelTicks(item::ItemId item);

// The sparse `Items` list as a dense array and back. Slots past `slots` are
// ignored on the way in and never written on the way out.
void tileItems(const world::TileEntity& tile, item::ItemStack* out, int slots);
void setTileItems(world::TileEntity& tile, const item::ItemStack* in, int slots);

// `TileEntityFurnace`'s method and `TileEntityFurnace`'s method over the three slots.
bool furnaceCanSmelt(const item::ItemStack slots[kFurnaceSlotCount]);
void furnaceSmelt(item::ItemStack slots[kFurnaceSlotCount]);

// **The tail of `TileEntityFurnace`'s readFromNBT.** `currentItemBurnTime` is not saved, so a
// load asks the fuel slot what it burns for, as the jar does -- and then, where
// the jar does not, makes it no less than the fire has left. The jar's answer
// is wrong whenever what is burning is not what sits in the slot, and a lava
// bucket never is: it burns as a whole item and leaves the slot empty, so the
// fire has 20,000 ticks left against the 200 the screen assumes for nothing,
// and its flame (`burnTime * 12 / currentItemBurnTime`) is drawn 1,200 pixels
// tall -- a strip of the furnace sheet up the screen. Taking what is left as
// the whole draws a full flame that burns down with it instead. Only the
// screen reads the value; the next fuel taken replaces it.
void furnaceLoaded(world::TileEntity& tile);

// `TileEntityFurnace`'s method for the furnace at a position, found by that position in the
// column's list. Returns true when `onInventoryChanged` would have run -- fuel
// taken, an item smelted, the fire lit or out -- which is when the column wants
// saving.
bool furnaceTickAt(TickWorld& world, i32 x, int y, i32 z);

}  // namespace mc::tick
