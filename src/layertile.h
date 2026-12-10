#pragma once
// 0.9.28: files of one tile of a city photo (layers\<cx>_<cz>\), 512 x 512 px, straight (not premultiplied) colours:
//   "<x>_<y>.png"                       RGBA (TileFormat=png, and the photos of the earlier versions)
//   "<x>_<y>.jpg" + "<x>_<y>.mask.png"  TileFormat=jpg: colour, and transparency in 8-bit grey (no mask when the whole
//                                       tile is opaque)
//   "<x>_<y>.raw"                       a tile set aside while a photo is taken (more tiles than memory slots): RGBA,
//                                       uncompressed (fast; it may be read again), finished as .png or .jpg after the
//                                       photo, then deleted
// Read in that order of priority: .raw, .png, .jpg (a step cut short, e.g. by the game quitting, leaves a readable file).
#include "common.h"

namespace LayerTile {

static const int32_t kSize = 512;
static const int32_t kBytes = kSize * kSize * 4;

// "<x>_<y>.png", "<x>_<y>.jpg" or "<x>_<y>.raw" (not a mask) -> x, y
bool ParseName(const char* fileName, int32_t* x, int32_t* y);

// base = "<folder>\<x>_<y>" (no extension); base + "*.png|.jpg|.mask.png" must fit in 760 characters.
bool Load(const char* base, uint8_t* rgba);                     // false (and zeros) when missing or unreadable
bool SavePng(const char* base, const uint8_t* rgba);            // then the .raw deleted
bool SaveJpg(const char* base, const uint8_t* rgba, int32_t quality);  // mask, then colour, then the .png and .raw deleted
bool SaveRaw(const char* base, const uint8_t* rgba);
void Delete(const char* base);                                  // every file of the tile

// stb_image_write hands a JPEG over one byte at a time: written straight to the file, that was one system call per
// byte (some 80 000 per tile, very slow on Windows). The picture is gathered in memory, then written at once.
struct Encoded { uint8_t* data; uint32_t size, cap; bool failed; };
void EncodedPut(void* encoded, void* data, int size);           // stb_image_write callback (ctx = Encoded*)
bool EncodedSave(const char* path, Encoded& e);                 // writes the file, frees the buffer

}  // namespace LayerTile
