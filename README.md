### `Worick B. — Image Viewer`

| Worick B. — Image Viewer |
| :--- |
| A fast, single-executable hardware-accelerated image viewer designed for instant startup, smooth zooming/panning, split-screen comparison, and native support for animated formats. |

## ✨ Key Features

| Feature | Details |
| :--- | :--- |
| **Engine** | Smooth GPU rendering with real-time zoom (`5%` up to `6400%`), drag-to-pan, rotation, and fullscreen mode (`F11`). |
| **Native Static & Animated WebP Decoder** | Built-in RIFF/WebP animation composer (`ANMF` chunk parser + `libwebp`) with accurate per-frame delays, alpha premultiplication, and canvas disposal — alongside animated **GIF** support. |
| **Multi-Resolution Icon & Cursor Inspector (`.ico` / `.cur`)** | Automatically sorts embedded icon layers from largest to smallest and lets you switch between resolutions on the fly (`1/6`, `16x16` up to `256x256`). |
| **Split-Screen Comparison Mode** | View two images side-by-side in independent viewports (`50/50`), expand either panel solo, and drag-and-drop files directly onto the left or right half. |
| **Pixel Art & Smooth Filtering Toggle** | Switch instantly between **Nearest-Neighbor** (crisp pixel-art edges) and **Linear** interpolation. |
| **Auto-Hiding Floating HUD (`ShawarmaUI`)** | Minimalist translucent control bar and resolution badge that automatically fade out after 2 seconds of inactivity and sync across 5 built-in themes (`Teal Gold`, `Neon Red`, `Cyber ​​Purple`, `Rose Gold`, `Light Clean`) with Windows Registry persistence. |
| **It's** | `A personal project, don't expect a dev master blaster (12" Version)`. |

## 📂 Supported Formats

| Category | Formats |
| :--- | :--- |
| **Standard & Web** | `.jpg`, `.jpeg`, `.jpe`, `.jfif`, `.png`, `.bmp`, `.dib`, `.webp` *(static & animated)*, `.gif` *(static & animated)* |
| **Icons & Cursors** | `.ico`, `.cur` *(multi-layer resolution browser)* |
| **High-Resolution & Modern** | `.tif`, `.tiff`, `.wdp`, `.jxr`, `.heic`, `.heif`, `.avif` *(via Windows Imaging Component)* |

## Controls & Shortcuts

| Input / Shortcut | Action |
| :--- | :--- |
| **Mouse Wheel** | Zoom in/out (`5%` steps) on hovered viewport |
| **Ctrl + Mouse Wheel** | Fast zoom (`250%` steps) |
| **Left Click + Drag** | Pan image inside active viewport |
| **Left / Right Arrow** | Previous / Next image in current folder |
| **Space** or **`0`** | Fit image to window & reset pan |
| **`F11`** | Toggle Borderless Fullscreen |
| **`Esc`** | Exit solo panel -> Exit Fullscreen -> Close app |
| **Drag & Drop** | Open image directly into Left or Right viewport |

## 🚀 Building (MinGW-w64 / GCC C++17)

| Step | Details |
| :--- | :--- |
| **Instructions** | Place `ShawarmaUI.h` and `webp/` (`decode.h` + static `libwebp.a`) in the project directory, then compile into a standalone executable: |
| **Command** | `g++ -Os -pipe -msse4.2 -fno-math-errno -fno-trapping-math -fno-rtti -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-function -Wno-attributes -Wno-cast-function-type -Wno-ignored-qualifiers -s -std=c++17 -I. main.cpp resource.o webp/libwebp.a -ld2d1 -ldwrite -ldwmapi -lwindowscodecs -lole32 -lgdi32 -lmsimg32 -lcomdlg32 -lshell32 -ladvapi32 -Wl,--gc-sections -static -mwindows -o "Worick B. Viewer.exe"` |

## 🛠️ Tech Stack

| Component | Details |
| :--- | :--- |
| **Language** | Modern C++17 (`std::filesystem`, `std::array`, `std::vector` — zero C-style arrays) |
| **Graphics & Imaging** | Direct2D (`ID2D1HwndRenderTarget`), Windows Imaging Component (`IWICImagingFactory`), and `libwebp` |
| **UI Overlay** | [ShawarmaUI](https://github.com/worick-b/ShawarmaUI) (Single-header C++17 GUI library) |
