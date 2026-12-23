#pragma once

#include <string>
#include <vector>

// X11 XDND drag source (text/uri-list + plain text). Blocks the caller until
// the drop finishes or is cancelled, like the Windows OLE drag source.
namespace platform {

bool startFileDragX11(const std::vector<std::wstring>& paths, unsigned long excludeWindow = 0);

}  // namespace platform
