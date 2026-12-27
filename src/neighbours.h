#pragma once
// Neighbouring cities drawn around the open city (zooms and view rotations with a CityScope map; test18: rotations).
//
// The pictures come from the CityScope map (layers\<x>_<z>\<tx>_<ty>.png, 512 px tiles of the region pixel grid).
// Each tile becomes a textured quad lying on the ground plane (altitude 0, or `altitude` metres) of the open city's
// world: the camera being orthographic, the quad projects exactly onto the place of the tile in the region picture.
// The quads are drawn by two "view objects" of the game renderer (cISC43DRender::AddViewObject):
//   layer 0 (before the city scene, depth-tested): neighbours behind the city,
//   layer 2 (after the city scene, no depth test): neighbours in front of the city.
// Both layers belong to the game's static scene, which is kept in its backing store (redrawn when needed).
#include "common.h"

namespace Neighbours {

struct City { int32_t x, z, size; char name[96]; };  // region position, size (1, 2 or 4) and name of a city

// Checks the game code used (renderer, draw context) and hooks the thumbnail writer so that the neighbours never
// appear in the game's thumbnails nor in CityScope exports. Returns false (feature off) when anything is unexpected.
bool Install();

// A CityScope map: zoom (1-4), view rotation (0-3, the game's camera +0x10C; test18), resolution (% of the zoom size) and
// folder "...\CityScope\<Region>_zoom<z>_res<R>\" (rotation 0) or "..._zoom<z>_rot<n>_res<R>\" (n = rotation + 1).
struct Map { int32_t zoom, resolution; char folder[600]; int32_t rotation; };

// maps: the maps found for the region (one per zoom and rotation, at most 16); the neighbours of each are shown at that zoom
// and rotation. Only one rotation is loaded at a time: the view's if it has maps (else the default view's).
// choice: "auto" (one neighbour behind the city), "all" (every adjacent city) or "x z".
// halfPixel: the centre of pixel n of the export is at n (Direct3D 7 rule, default) rather than at n + 0.5.
// distance: city tiles (16 m) of the neighbours kept beyond the open city (cut sharp), 0 = everything;
//   a neighbour that fits in it is shown whole.
// terrainAltitude: usual altitude of the land (m), used to measure that distance and to cut the edge cliffs
//   (except on the border of the region, where they are kept).
void OnCityOpened(const Map* maps, int32_t mapCount, const City& open, const City* cities, int32_t count,
	const char* choice, int32_t altitude, bool halfPixel, int32_t distance, int32_t terrainAltitude);
void OnCityClosing();
// test18: the view turned to another rotation that has maps (its neighbours not loaded yet)? test19: or zooms of the
// rotation are still to load.
bool RotationChanged();
// test19: one step: the view turned -> the previous rotation's pictures freed, the zoom on screen loaded; then one more
// zoom of the rotation per call (the one on screen first).
void FollowRotation();

// Query tool over a neighbour: its name in the cursor text and a coloured overlay (additive, 0-1 per channel).
// A click on a neighbour calls onClick (from the mouse handler: it must only note the request).
// makeString: creates a game string (cRZString), freed by Release.
typedef void* (*StringFactory)(const char* text);
typedef void (*ClickHandler)(const City& city);
// 0.9.13: full-resolution pictures drawn texel for texel (nearest filtering) instead of smoothed.
void SetSharp(bool sharp);
// 0.9.14: zoom 4 map: only the texture tiles within `tiles` tiles of 512 px of the open city's outline (0 = all);
// zoom5FromZoom4: the zoom 5 and 6 views show the zoom 4 pictures (same pitch, twice / four times the scale), nearest.
void SetZoom45(int32_t tiles, bool zoom5FromZoom4);
// 0.9.15: tiles < 0 above = automatic ring (what the screen can reach with the camera held).
// 0.9.18: camera held near the city (test18: in the rotations that have maps) at the zoom indices of the mask (3, 4, 5 = zooms 4, 5, 6):
// limits[z - 3][size] = left, up, right, down: how far the screen may show beyond the city outline on that side, in
// screen pixels of that zoom (negative: the screen edge stays inside the city); size 0/1/2 = small/medium/large city
// (0.9.19). Mask 0 = never held. Before Install().
void SetCameraLimit(uint32_t zoomIndexMask, const int32_t limits[3][3][4]);
// 0.9.19: size (1, 2, 4) of the open city whose neighbours are shown, 0 if none.
int32_t OpenCitySize();
// 0.9.24 ("CityScope reload"): the camera / query tool detours were put at start-up (else changing them needs a restart)
bool CameraHooked();
bool MouseHooked();
// 0.9.21: off = nothing drawn, not clickable, camera free (the loaded pictures are kept for "on").
void SetActive(bool on);
bool IsActive();
// 0.9.18: live tuning (cheat code): new limits of zoom index 3-5 for the open city's size (applied at the next move;
// 0.9.19: the zoom 4 tiles are reloaded for them when the ring is automatic). jumpSide 0-3: if the view
// is at that zoom, the camera is moved against the limit of that side (horizontally or vertically only), -1 = no move.
// Returns true if the camera was moved.
bool SetCameraLimitLive(int32_t zoomIndex, const int32_t limits[4], int32_t jumpSide);
void ConfigureMouse(bool clickable, const float overlay[3], StringFactory makeString, ClickHandler onClick);

// 1.1.0: zoom 3: only `tiles` city tiles (16 m) of the neighbours kept beyond the open city (cut sharp, unless `distance`
// of OnCityOpened is shorter), and the camera held there so that the screen never shows past them; 0 = whole neighbours,
// camera free at zoom 3. Before Install(), after SetCameraLimit().
void SetZoom3Band(int32_t tiles);
// 1.1.0: no more pictures loaded below floorMB of free address space (0 = no floor); shownZoomOnly: only the zoom on
// screen kept in memory, the others loaded when the view changes zoom (else every zoom of the view rotation).
void SetMemory(int32_t floorMB, bool shownZoomOnly);
// 1.1.0: the haze view (pictures paler and bluish, to tell the city played from its neighbours): strength 0-100, and on/off.
// Switching it loads the pictures again (through FollowRotation, i.e. while on). Returns true if a reload was started.
void SetHazeStrength(int32_t strength);
bool SetHaze(bool on);
// 1.1.0: the neighbours' textures compressed (DXT1, or DXT5 for pictures the card smooths) if the driver takes them, or
// 32-bit (NeighborTextures=full); either way the empty parts of the cells are left out. From the next pictures loaded.
void SetTextures(bool dxt, bool allCores);
bool HazeOn();

}  // namespace Neighbours
