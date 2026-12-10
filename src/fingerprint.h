#pragma once
// What really changed in a city's .sc4 file since its picture (0.7.3).
// A .sc4 file is a DBPF archive; each entry (type, group, instance) gets a fingerprint (size + FNV-1a hash of its
// bytes), kept in "<map folder>fingerprints\<x>_<z>.txt". The game rewrites the files of the neighbours of a saved city:
// their directory entry (0xE86B1EEF) changes, nothing else, unless a connection was made (entry "Region View",
// 0xCA027EDB, among others). So a city is "modified" when any entry other than the directory changed.
#include "common.h"

namespace Fingerprint {

bool Has(const char* mapFolder, int32_t x, int32_t z);
// Compares `sc4Path` with the saved fingerprint. Returns 1 when the content changed (logged, with the types of entries),
// 0 when only the directory changed (or nothing; not logged), -2 when there is no saved fingerprint yet (not logged:
// counted by the caller), -1 when the file cannot be read (logged).
int32_t Compare(const char* mapFolder, int32_t x, int32_t z, const char* cityName, const char* sc4Path);
// Saves the current fingerprint of `sc4Path` (after the city was photographed).
bool Save(const char* mapFolder, int32_t x, int32_t z, const char* sc4Path);

}  // namespace Fingerprint
