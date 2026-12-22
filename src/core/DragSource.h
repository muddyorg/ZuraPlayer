#pragma once

#include <string>
#include <vector>

// Starts a native drag-and-drop operation carrying the given files as
// CF_HDROP (OLE). Blocks until the user drops or cancels. `owner` is the native
// window handle (HWND) as void* so the caller does not need windows.h.
// Windows-only implementation; Linux uses IWindow::beginDrag.
bool startFileDrag(void* owner, const std::vector<std::wstring>& paths);
