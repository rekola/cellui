# Third-party code

## stb_image

Cellui vendors [stb_image 2.30](https://github.com/nothings/stb/blob/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_image.h)
under the MIT option for its image loader.

```
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Vulkan backend

Fetched at configure time at pinned commits (`CMakeLists.txt`), not kept in this repository:

- **volk** (Vulkan function loader): MIT, Copyright (c) 2018-2023 Arseny Kapoulkine.
- **Vulkan Memory Allocator** (VMA): MIT, Copyright (c) 2017-2024 Advanced Micro Devices, Inc.
- **SDL3** (the window of `--ui vulkan`; only with `CELLUI_ENABLE_SDL`): zlib, Copyright (C) 1997-2025 Sam Lantinga.

Each licence is in the fetched source (`LICENSE.md`, `LICENSE.txt`, `LICENSE.txt`). A program that
ships a build with any of them includes that licence text.
