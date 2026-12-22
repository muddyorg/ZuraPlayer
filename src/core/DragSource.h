#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Starts an OLE drag-and-drop operation carrying the given files as CF_HDROP.
// Blocks until the user drops or cancels. Returns the resulting DROPEFFECT.
// `owner` is the native window handle (HWND) as void* so the caller does not
// need windows.h.
DWORD startFileDrag(void* owner, const std::vector<std::wstring>& paths);
