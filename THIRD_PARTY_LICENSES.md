# Third-party code the Vulkan backend fetches

Fetched at configure time at pinned commits (`CMakeLists.txt`), not kept in this repository:

- **volk** (Vulkan function loader): MIT, Copyright (c) 2018-2023 Arseny Kapoulkine.
- **Vulkan Memory Allocator** (VMA): MIT, Copyright (c) 2017-2024 Advanced Micro Devices, Inc.
- **SDL3** (the window of `--ui vulkan`; only with `CELLUI_ENABLE_SDL`): zlib, Copyright (C) 1997-2025 Sam Lantinga.

Each licence is in the fetched source (`LICENSE.md`, `LICENSE.txt`, `LICENSE.txt`). A program that
ships a build with any of them includes that licence text.
