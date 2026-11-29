# libmpv

ZuraPlayer loads `libmpv-2.dll` **at runtime**. Nothing here is required to
build the app: without these files the player starts with the built-in
`NullPlayer` backend (simulated timeline) so the UI and composition pipeline
can still be exercised.

## Layout expected by CMake

```
third_party/mpv/
  include/mpv/client.h        <- enables the ZURA_WITH_MPV build
  include/mpv/render.h
  include/mpv/render_d3d11.h  <- D3D11 zero-copy backend
  bin/libmpv-2.dll            <- copied next to ZuraPlayer.exe after build
  bin/vulkan-1.dll            <- optional, only when the system loader is too old
```

CMake auto-detects `include/mpv/client.h`. If it is present, the mpv backend
is compiled in and any runtime DLLs found in `bin/` are copied to the output
directory.

## Getting a build

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-mpv.ps1
```

The script downloads the latest `mpv-dev-x86_64-*.7z` from
[shinchiro/mpv-winbuild-cmake](https://github.com/shinchiro/mpv-winbuild-cmake),
installs the headers, extracts `libmpv-2.dll`, fetches `render_d3d11.h` if the
package omits it, and makes sure a Vulkan 1.1+ loader is available (libmpv
statically imports `vulkan-1.dll`).

## Video path

Primary path is zero-copy:

1. Create the render context with `MPV_RENDER_API_TYPE_D3D11` on our
   `ID3D11Device`.
2. Allocate an `ID3D11Texture2D` (`BIND_RENDER_TARGET | BIND_SHADER_RESOURCE`,
   `USAGE_DEFAULT`, BGRA8) at the video size.
3. `mpv_render_context_render()` with `MPV_RENDER_PARAM_D3D11_FBO` writes the
   decoded frame straight into that texture (hardware decoding stays on the
   GPU).
4. The renderer wraps the texture as an `ID2D1Bitmap1` and draws it letterboxed
   into the composition video layer.

If the D3D11 render context cannot be created, the backend falls back to
`MPV_RENDER_API_TYPE_SW` and CPU `bgr0` frames.
