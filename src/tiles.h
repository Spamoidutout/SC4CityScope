#pragma once
// Region map on disk, one folder per region / zoom / resolution of the map:
//   layers\<cx>_<cz>\<tx>_<ty>.png   picture of each city, cut in 512 px tiles of the region pixel grid at the
//                                    resolution written in resolution.txt (the map's, or lower: enlarged when shown);
//                                    0.9.28: .jpg + .mask.png with TileFormat=jpg (layertile.h)
//   tiles\<level>\<tx>_<ty>.jpg|png  the map read by the viewer, level 0 = full size, level k = 1/2^k
//   tiles.js                         list of the tiles (written when the map is complete)
//   order.txt                        painter's order of the cities (back to front)
// Since 0.9.3 the map is built only on request, whole, from the layers (no lossless copy kept).
#include "common.h"

namespace Tiles {

static const int32_t kSize = 512;
static const int32_t kMaxLevels = 16;

// Opens (creates) a map folder (ends with '\'); reloads the pending dirty tiles, if any.
// 0.9.25: layerRoot = another map folder whose layers\ are read (html map of one city: the region's photos are read where
// they are, nothing copied; the city order then lists that city only). Null = the map's own layers.
bool OpenMap(const char* folder, int32_t cacheSlots = 64, const char* layerRoot = nullptr);
// Painter's order of every city of the region: (x, z, rank) triples, rank 0 drawn first.
void SetCityOrder(const int32_t* xzRank, int32_t count);

// 0.9.28: format of the photos taken from now on (TileFormat): JPEG + transparency mask, or PNG. Both are read.
void SetPhotoFormat(bool jpeg, int32_t quality);

// Picture of one city: replaces its previous layer.
// resolution: % of this picture (written in layers\<cx>_<cz>\resolution.txt; may be lower than the map's).
void BeginCity(int32_t cityX, int32_t cityZ, int32_t resolution);
// Composites an ARGB picture (0xAARRGGBB) whose top-left pixel is at global pixel (gx, gy), "over" the layer.
void Composite(int32_t gx, int32_t gy, int32_t w, int32_t h, const uint32_t* argb);
int32_t EndCity();  // hands the layer's PNGs over to the background writer; returns its number of tiles
// Since 0.9.8 the layer PNGs are written by a background thread: anything that reads layers waits first.
uint32_t WaitWrites();          // returns the ms waited
int32_t PendingWrites();
uint32_t TakeWriteBlockedMs();
// Traversal: when the game is limited to some cores, one more core is allowed for the writer only (the game's
// main thread is kept on its cores). 1 = done, 0 = not needed (all cores allowed), -1 = failed. Undone by End.
int32_t WriterCoreBegin();
void WriterCoreEnd();  // ms the photos waited because too many tiles were queued (then reset)
// 0.9.28: while cores are lent (writer core, map assembly), every thread of the game that is not ours is kept on the game's
// cores (Windows gives a widened process mask to all its threads). Called at each idle; returns the threads put back now.
int32_t KeepGameThreadsOnTheirCores();
// test10: who the game's main thread and loader thread are (for the log), per-thread lines in Verbose
void NoteGameThreads(DWORD mainThread, HANDLE loaderThread, bool verbose);
void LogThreadsPutBack();  // threads put back more than once, since the traversal or the map assembly began
int32_t WriterFirstPutBack();      // game threads found on the lent core when the writer core was lent
int32_t ThreadsPutBack();          // game threads put back since the current lending began
int32_t AssemblyThreadsPutBack();  // during the last map assembly
bool HasLayer(int32_t cityX, int32_t cityZ);
// Every tile of every city layer is to recomposite (whole map rebuilt from the layers, without new pictures).
int32_t MarkAllLayersDirty();

int32_t DirtyCount();

// Assembly on background threads (files only, never the game): recomposites the dirty tiles and their
// parents, writes the viewer files, then tiles.js. Can resume after the game was closed.
bool FinalizeStart(bool jpeg, int32_t quality, uint32_t backgroundRgb, bool allCores, int32_t mapResolution);
bool FinalizePoll(int32_t* progressDone, int32_t* progressTotal);  // true once finished
int32_t WorkerCount();
int32_t AllowedCores();  // cores the game process may use
// 1.1.0: the computer's cores lent for a short work of the main thread (allowed: AllCores=1), the game's own
// threads kept on its cores; returns the cores usable. Keep: the game's threads made meanwhile put back. Our threads
// made meanwhile are declared (AddOurThread) before they run.
int32_t LendCoresBegin(bool allowed);
void LendCoresKeep();
void LendCoresEnd();
bool LendingCores();
void AddOurThread(DWORD id);
void RemoveOurThread(DWORD id);
int32_t SystemCores();
bool UsedAllCores();
uint32_t StageMs(int32_t level);

// Newest map folder under root (ends with '\') with a pending assembly.
bool FindPending(const char* root, char* folderOut, size_t cap);

int32_t LevelCount();
int32_t LevelTileCount(int32_t level);
void Close();
// 0.9.27: when the game quits: the html map being assembled is stopped (made again by "CityScope map"), the tiles queued
// for writing are written (10 s at most), then the writing thread ends. Returns a one-line report for the log.
void Shutdown(char* report, size_t reportSize);

}  // namespace Tiles
