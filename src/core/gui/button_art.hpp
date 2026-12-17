#pragma once

// **The A, B, X and Y buttons, and what they do, as small pictures**: ours,
// written as rows of characters for a port to draw with its own rectangles
// (pixel_art.hpp). A button is 12 x 12 in the menus' greys; an action is
// 16 x 16, the size of an item, and shaded like one.

#include "core/gui/pixel_art.hpp"
#include "core/util/types.hpp"

namespace mc::gui {

inline constexpr int kButtonArtEdge = 12;
inline constexpr int kActionArtEdge = 16;

inline constexpr const char* kButtonA[] = {
    "...######...", "..#LLLLLL#..", ".#LBBBBBBB#.", "#LBBBooBBBD#",
    "#LBBooooBBD#", "#LBooBBooBD#", "#LBooooooBD#", "#LBooBBooBD#",
    "#BBooBBooBD#", ".#BBBBBBBD#.", "..#DDDDDD#..", "...######...",
};
inline constexpr const char* kButtonB[] = {
    "...######...", "..#LLLLLL#..", ".#LBBBBBBB#.", "#LBoooooBBD#",
    "#LBooBBooBD#", "#LBoooooBBD#", "#LBooBBooBD#", "#LBooBBooBD#",
    "#BBoooooBBD#", ".#BBBBBBBD#.", "..#DDDDDD#..", "...######...",
};
inline constexpr const char* kButtonX[] = {
    "...######...", "..#LLLLLL#..", ".#LBBBBBBB#.", "#LBooBBooBD#",
    "#LBBooooBBD#", "#LBBBooBBBD#", "#LBBBooBBBD#", "#LBBooooBBD#",
    "#BBooBBooBD#", ".#BBBBBBBD#.", "..#DDDDDD#..", "...######...",
};
inline constexpr const char* kButtonY[] = {
    "...######...", "..#LLLLLL#..", ".#LBBBBBBB#.", "#LBooBBooBD#",
    "#LBooBBooBD#", "#LBBooooBBD#", "#LBBBooBBBD#", "#LBBBooBBBD#",
    "#BBBBooBBBD#", ".#BBBBBBBD#.", "..#DDDDDD#..", "...######...",
};

// On, in green, and back, in red.
inline constexpr const char* kActionContinue[] = {
    "................", "................", "........##......", "........#g#.....",
    "........#gg#....", ".########Ggg#...", ".#gggggggGGgg#..", ".#GGGGGGGGGGGg#.",
    ".#GGGGGGGGGGGe#.", ".#eeeeeeeGGee#..", ".########Gee#...", "........#ee#....",
    "........#e#.....", "........##......", "................", "................",
};
inline constexpr const char* kActionBack[] = {
    "................", "................", "......##........", ".....#r#........",
    "....#rr#........", "...#rrR########.", "..#rrRRrrrrrrr#.", ".#rRRRRRRRRRRR#.",
    ".#qRRRRRRRRRRR#.", "..#qqRRqqqqqqq#.", "...#qqR########.", "....#qq#........",
    ".....#q#........", "......##........", "................", "................",
};
// A hammer: an iron head on a wooden handle, lying as the tools do.
inline constexpr const char* kActionFixes[] = {
    "......###.......", ".....#iiI#......", "....#iIIII#.....", "...#iIIIIIk#....",
    "..#iIIIIIk#.....", ".#iIIIIIk#......", "#iIIIIIkw#......", "#IIIIIk#wW#.....",
    ".#IIIk#.#wW#....", "..#kk#...#wW#...", "...##.....#wW#..", "...........#wW#.",
    "............#wW#", ".............#W#", "..............#.", "................",
};
// Two blocks of grass, one behind the other.
inline constexpr const char* kActionCopy[] = {
    "###########.....", "#gGgGGgGgG#.....", "#GGeGGGeGG#.....", "#eteTetTet#.....",
    "#TtTTtTTTT#.....", "#TTTT###########", "#tTTT#gGGgGgGGg#", "#TTtT#GGeGGGeGG#",
    "#TTTT#eteTeteTe#", "#tTTT#TTtTTTTtT#", "######TTTTtTTTT#", ".....#tTTTTTTtT#",
    ".....#TTtTTtTTT#", ".....#TTTTTTTTt#", ".....#tTTtTTTTT#", ".....###########",
};

// The menus' own greys, as the - button beside the controller wears them.
constexpr u32 buttonArtPalette(char c)
{
    switch (c) {
    case '#': return 0xFF141414u;
    case 'L': return 0xFFA8A8A8u;
    case 'B': return 0xFF7A7A7Au;
    case 'D': return 0xFF565656u;
    case 'o': return 0xFFF0F0F0u;
    default:  return 0u;
    }
}

constexpr u32 actionArtPalette(char c)
{
    switch (c) {
    case '#': return 0xFF141414u;
    case 'g': return 0xFF8CE06Au;  // green: lit, flat, shaded
    case 'G': return 0xFF58A83Cu;
    case 'e': return 0xFF357524u;
    case 'r': return 0xFFFF8A7Au;  // red
    case 'R': return 0xFFC83228u;
    case 'q': return 0xFF7E1A14u;
    case 'i': return 0xFFFFFFFFu;  // iron
    case 'I': return 0xFFC8C8C8u;
    case 'k': return 0xFF7E7E7Eu;
    case 'w': return 0xFF9A7440u;  // wood
    case 'W': return 0xFF5E4222u;
    case 't': return 0xFFA87C56u;  // dirt
    case 'T': return 0xFF805A3Au;
    default:  return 0u;
    }
}

}  // namespace mc::gui
