#pragma once
#include <cstddef>
#include <filesystem>

// Write `data` to `dest` via a sibling `.tmp` then rename. The data is synced to disk
// before the rename (and the rename after it), so a power cut leaves the old or the
// new file, never an empty one.
// On any failure: leave an existing `dest` untouched, remove the temp file, return false.
bool Fs_WriteFileAtomic(const std::filesystem::path& dest, const void* data, size_t size);
