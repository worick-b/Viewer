#### `~I wait for you to come around; You got me dancing in the dark`

| Worick B. — Image Viewer |
| :--- |
| A sexy, single-executable hardware-accelerated image viewer designed for instant startup, smooth zooming/panning, split-screen comparison, and native support for animated and vector formats. |

## ✨ Key Features

| Feature | Details |
| :--- | :--- |
| **Engine** | Smooth Direct2D GPU rendering with real-time zoom (`5%` up to `6400%`), drag-to-pan, rotation, and fullscreen mode (`F11`). |
| **Native Vector SVG Renderer** | Hardware-accelerated Direct2D SVG rendering (`ID2D1DeviceContext5`) with infinite resolution scaling and crisp edges at any zoom level. |
| **Native Static & Animated WebP Decoder** | Built-in RIFF/WebP animation composer, with accurate per-frame delays, alpha premultiplication, and canvas disposal — alongside animated **GIF** support. |
| **Multi-Resolution Icon & Cursor Inspector** | Automatically sorts embedded icon layers from largest to smallest and lets you switch between resolutions on the fly (`1/6`, `16x16` up to `256x256`) (`.ico` / `.cur`). |
| **Split-Screen Comparison Mode** | View two images side-by-side in independent viewports (`50/50`), expand either panel solo, and drag-and-drop files directly onto the left or right half. |
| **Pixel Art & Smooth Filtering Toggle** | Switch instantly between **Nearest-Neighbor** (crisp pixel-art edges) and **Linear** interpolation. |
| **Auto-Hiding Floating HUD** | Minimalist translucent control bar and resolution badge that automatically fade out after 2 seconds of inactivity and sync across built-in themes. |
| **It's** | `A personal project, don't expect a dev master blaster (12" Version)`. |

## 📂 Supported Formats

| Category | Formats |
| :--- | :--- |
| **Standard & Web** | `.jpg`, `.jpeg`, `.jpe`, `.jfif`, `.png`, `.bmp`, `.dib`, `.webp` *(static & animated)*, `.gif` *(static & animated)* |
| **Vector Graphics** | `.svg` *(native GPU vector rendering via Direct2D)* |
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
