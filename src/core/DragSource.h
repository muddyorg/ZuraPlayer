#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Starts an OLE drag-and-drop operation carrying the given files as CF_HDROP.
// Blocks until the user drops or cancels. Returns the resulting DROPEFFECT.
DWORD startFileDrag(HWND owner, const std::vector<std::wstring>& paths);
