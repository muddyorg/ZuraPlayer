#pragma once

#include <string>
#include <vector>

// Given one media file, returns the files in the same folder that look like the
// same series, naturally sorted by file name. Always contains at least the input.
//
// Similarity is computed by stripping episode/season markers, resolution,
// codec and release tags from the file stem and comparing the remainder.
// Files whose names are purely numeric are grouped by folder instead.
std::vector<std::wstring> findSeriesFiles(const std::wstring& path);
