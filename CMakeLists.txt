cmake_minimum_required(VERSION 3.12)

# Cell UI: what the terminal (and later a window) UI is built from. It builds
# on its own and includes nothing from the application: everything it needs
# is under this directory.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(cellui LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED True)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
  endif()
  # C++ only: volk, a C file, is built without them.
  string(REPLACE "\n" " " cellui_warning_flags "-Wall -Wextra
    -Werror=return-local-addr -Werror=multichar -Werror=enum-compare -Werror=return-type
    -Werror=conversion-null -Werror=parentheses -Werror=switch -Werror=address -Werror=trigraphs
    -Werror=pointer-arith -Werror=cast-qual -Werror=non-virtual-dtor -Werror=write-strings
    -Werror=sign-conversion -Werror=sign-compare -Werror=sign-promo -Werror=duplicated-cond
    -Werror=duplicated-branches -Werror=logical-op -Werror=redundant-decls -Werror=cast-align
    -Wformat=2 -Werror=format -Werror=shadow -Werror=missing-declarations")
  separate_arguments(cellui_warning_flags)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${cellui_warning_flags}>")
  enable_testing()
  # Compile through ccache where it is installed; -DCMAKE_CXX_COMPILER_LAUNCHER= turns it off.
  find_program(CCACHE_PROGRAM ccache)
  if(CCACHE_PROGRAM)
    foreach(lang C CXX)
      if(NOT DEFINED CMAKE_${lang}_COMPILER_LAUNCHER)
        set(CMAKE_${lang}_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
      endif()
    endforeach()
  endif()
  set(CELLUI_STANDALONE ON)
endif()

# ThreadSanitizer for cellui's own build (an application that fetches cellui
# sets the flags for the whole build, as synth's SYNTH_ENABLE_TSAN does). TSan
# cannot be combined with ASan, so it is a configuration of its own. canvas is
# built with it too (the flags are directory-wide); the system's Cairo and
# Pango are not, so TSan sees their locks but not their internals.
option(CELLUI_ENABLE_TSAN "Build with -fsanitize=thread (standalone only)" OFF)
if(CELLUI_ENABLE_TSAN AND CELLUI_STANDALONE)
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

# AddressSanitizer and UBSan for cellui's own build (an application sets the flags for the whole build). Cannot be
# combined with TSan.
option(CELLUI_ENABLE_SANITIZERS "Build with -fsanitize=address,undefined (standalone only)" OFF)
if(CELLUI_ENABLE_SANITIZERS AND CELLUI_STANDALONE)
  if(CELLUI_ENABLE_TSAN)
    message(FATAL_ERROR "CELLUI_ENABLE_SANITIZERS cannot be combined with CELLUI_ENABLE_TSAN")
  endif()
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# Tests, the gallery and the tools: on when built on its own, off when an
# application pulls cellui in (cellui's own CI runs them).
option(CELLUI_BUILD_TESTS "Build cellui's tests, gallery and tools" ${CELLUI_STANDALONE})

# cellui/Utf8.h's grapheme-cluster-aware width and truncation come from
# utf8proc (MIT): the installed one or, where there is none (MSYS2 has no
# package), a pinned release built here, static.
find_library(UTF8PROC_LIBRARY utf8proc)
find_path(UTF8PROC_INCLUDE_DIR utf8proc.h)
if(UTF8PROC_LIBRARY AND UTF8PROC_INCLUDE_DIR)
  message(STATUS "cellui Unicode: installed utf8proc")
else()
  include(FetchContent)
  FetchContent_Declare(utf8proc
    GIT_REPOSITORY https://github.com/JuliaStrings/utf8proc
    GIT_TAG v2.9.0)
  set(BUILD_SHARED_LIBS_SAVED "${BUILD_SHARED_LIBS}")
  set(BUILD_SHARED_LIBS OFF)
  # Its CMakeLists asks for a minimum CMake that CMake 4 no longer accepts.
  set(CMAKE_POLICY_VERSION_MINIMUM_SAVED "${CMAKE_POLICY_VERSION_MINIMUM}")
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
  FetchContent_MakeAvailable(utf8proc)
  set(CMAKE_POLICY_VERSION_MINIMUM "${CMAKE_POLICY_VERSION_MINIMUM_SAVED}")
  set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVED}")
  set(CELLUI_UTF8PROC_FETCHED ON)
  message(STATUS "cellui Unicode: fetched utf8proc")
endif()

# canvas draws the scopes' pixel versions. Its warnings are its own, so it is
# built from a plain checkout outside this project's flag set (an including
# project may give the flags in CELLUI_CANVAS_CXX_FLAGS).
if(NOT TARGET canvas)
  include(FetchContent)
  FetchContent_Declare(canvas
    GIT_REPOSITORY https://github.com/rekola/canvas
    GIT_TAG 8d747cee3b53af2716cc6ecd233bed06f4ce5aea
    # No CMakeLists there: MakeAvailable only downloads, and the
    # add_subdirectory below applies our flags.
    SOURCE_SUBDIR cellui_no_add_subdirectory)
  FetchContent_MakeAvailable(canvas)
  if(NOT DEFINED CELLUI_CANVAS_CXX_FLAGS)
    set(CELLUI_CANVAS_CXX_FLAGS "${CMAKE_CXX_FLAGS} -w")
  endif()
  set(CANVAS_CXX_FLAGS_SAVED "${CMAKE_CXX_FLAGS}")
  set(CMAKE_CXX_FLAGS "${CELLUI_CANVAS_CXX_FLAGS}")
  set(CANVAS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  if(WIN32)
    set(CANVAS_BACKEND_CAIRO OFF CACHE BOOL "" FORCE)
    set(CANVAS_BACKEND_GDIPLUS ON CACHE BOOL "" FORCE)
  endif()
  if(APPLE)
    set(CANVAS_BACKEND_CAIRO OFF CACHE BOOL "" FORCE)
    set(CANVAS_BACKEND_QUARTZ ON CACHE BOOL "" FORCE)
  endif()
  add_subdirectory(${canvas_SOURCE_DIR} ${canvas_BINARY_DIR} EXCLUDE_FROM_ALL)
  set(CMAKE_CXX_FLAGS "${CANVAS_CXX_FLAGS_SAVED}")
endif()

# cellui tells a number from a NaN or an infinity (what a model gives, what is typed), which -ffast-math takes not to occur:
# an application's own flags come with CMAKE_CXX_FLAGS, and this is after them.
if(NOT MSVC)
  add_compile_options(-fno-finite-math-only)
endif()

# The scene and its compositor can be built and tested without the UI toolkit.
add_library(cellui_scene STATIC
  src/scene/Scene.cpp
  src/ImageVersion.cpp
  src/CellBuffer.cpp
  src/BlendMode.cpp
  src/Color.cpp
  src/Utf8.cpp
  src/FrameRequester.cpp)
add_library(cellui::scene ALIAS cellui_scene)
target_compile_features(cellui_scene PUBLIC cxx_std_20)
target_include_directories(cellui_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(cellui_scene PUBLIC Threads::Threads)
endif()
add_library(cellui_compositor STATIC src/scene/SceneCompositor.cpp src/CoveragePainter.cpp src/GraphicsRasterizer.cpp src/PlainTraceRasterizer.cpp src/NativeContext.cpp
  src/ApplicationFonts.cpp)
add_library(cellui::compositor ALIAS cellui_compositor)
target_link_libraries(cellui_compositor PUBLIC cellui_scene PRIVATE canvas)
target_include_directories(cellui_compositor SYSTEM PRIVATE ${canvas_SOURCE_DIR}/include)
target_include_directories(cellui_compositor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/scene)
# An application's font files are registered with the platform's font library; fontconfig also finds the font for a
# character the one asked for lacks (Core Text falls back by itself).
if(APPLE)
  target_link_libraries(cellui_compositor PRIVATE "-framework CoreText" "-framework CoreFoundation" "-framework CoreGraphics")
elseif(NOT WIN32)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(CELLUI_FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
  pkg_check_modules(CELLUI_FREETYPE REQUIRED IMPORTED_TARGET freetype2)
  target_link_libraries(cellui_compositor PRIVATE PkgConfig::CELLUI_FONTCONFIG PkgConfig::CELLUI_FREETYPE)
endif()

# UI-thread widget and surface code that can run against the real scene alone.
add_library(cellui_widgets STATIC
  src/Scrim.cpp
  src/Wakeup.cpp
  src/EventLoop.cpp
  src/ModalDialog.cpp
  src/Widget.cpp
  src/SurfacePlane.cpp
  src/SurfaceScene.cpp
  src/SurfaceFreeze.cpp
  src/StyleProvider.cpp
  src/Spinner.cpp
  src/Reader.cpp
  src/LineEditor.cpp
  src/TextField.cpp
  src/LineSyntax.cpp
  src/KeyStrokeNames.cpp
  src/TagBar.cpp
  src/Button.cpp
  src/DropDown.cpp
  src/ImageSlot.cpp
  src/CellSlot.cpp
  src/Slot.cpp
  src/ImageScale.cpp
  src/StyledText.cpp
  src/Completion.cpp
)
target_include_directories(cellui_widgets PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(cellui_widgets SYSTEM PUBLIC ${canvas_SOURCE_DIR}/include)
target_link_libraries(cellui_widgets PUBLIC cellui_scene canvas)

# The opt-in test driver (cellui/testing/Driver.h): the real application on a synthetic display, found and operated by
# role and name. Not part of the library an application ships.
# The text provider that replaces canvas' text (plans/canvas-replacement.md): built where its libraries are, and required
# with the Vulkan window, which shows what it sets.
if(UNIX AND NOT APPLE)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(CELLUI_TEXT QUIET IMPORTED_TARGET freetype2 harfbuzz fribidi fontconfig)
  endif()
  if(CELLUI_TEXT_FOUND)
    add_library(cellui_text STATIC EXCLUDE_FROM_ALL src/text/FreeTypeProvider.cpp src/text/Shaped.cpp)
    add_library(cellui::text ALIAS cellui_text)
    target_compile_features(cellui_text PUBLIC cxx_std_20)
    target_include_directories(cellui_text PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    # The compositor has the fonts an application ships (ApplicationFonts.h).
    target_link_libraries(cellui_text PRIVATE PkgConfig::CELLUI_TEXT utf8proc cellui_compositor)
  else()
    message(STATUS "cellui text provider: not built (FreeType, HarfBuzz, FriBidi or fontconfig not found)")
  endif()
endif()
# On Windows it is DirectWrite's, and draws the text of Graphics recordings; the window sets its own.
if(WIN32)
  add_library(cellui_text STATIC EXCLUDE_FROM_ALL src/text/DirectWriteProvider.cpp src/text/Shaped.cpp
              src/win32/ApplicationFontCollections.cpp src/win32/Win32Util.cpp)
  add_library(cellui::text ALIAS cellui_text)
  target_compile_features(cellui_text PUBLIC cxx_std_20)
  target_include_directories(cellui_text PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_link_libraries(cellui_text PRIVATE utf8proc cellui_compositor dwrite)
endif()
# On macOS it is Core Text's. Nothing draws with it yet.
if(APPLE)
  add_library(cellui_text STATIC EXCLUDE_FROM_ALL src/text/CoreTextProvider.cpp src/text/Shaped.cpp)
  add_library(cellui::text ALIAS cellui_text)
  target_compile_features(cellui_text PUBLIC cxx_std_20)
  target_include_directories(cellui_text PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  if(NOT CELLUI_UTF8PROC_FETCHED)
    target_include_directories(cellui_text SYSTEM PRIVATE ${UTF8PROC_INCLUDE_DIR})
  endif()
  # utf8proc comes with the scene, which the compositor links.
  target_link_libraries(cellui_text PRIVATE cellui_compositor "-framework CoreText" "-framework CoreFoundation" "-framework CoreGraphics")
endif()

# The geometry rasteriser that is to replace canvas' (plans/canvas-replacement.md), and with the text provider what
# draws Graphics recordings where CELLUI_RASTER=cellui asks for it.
add_library(cellui_raster STATIC src/raster/PathRasterizer.cpp)
target_compile_features(cellui_raster PUBLIC cxx_std_20)
target_link_libraries(cellui_compositor PRIVATE cellui_raster)
target_include_directories(cellui_compositor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(TARGET cellui_text AND NOT APPLE)
  target_link_libraries(cellui_compositor PRIVATE cellui_text)
  target_compile_definitions(cellui_compositor PRIVATE CELLUI_TEXT_PROVIDER)
endif()

add_library(cellui_testing STATIC EXCLUDE_FROM_ALL src/testing/Driver.cpp)
add_library(cellui::testing ALIAS cellui_testing)
target_link_libraries(cellui_testing PUBLIC cellui)

add_library(cellui STATIC
  src/ImageLoader.cpp
  src/Application.cpp
  src/Backend.cpp
  src/BackendChoice.cpp
  src/SystemInfo.cpp
  src/Daemon.cpp
  src/LinePrompt.cpp
  src/LineShell.cpp
  src/NoScreenBackend.cpp
  src/PlainConsole.cpp
  src/PlainText.cpp
  src/Terminfo.cpp
  src/Version.cpp
  src/PresentationHost.cpp
  src/FrameRenderer.cpp
  src/RenderWorker.cpp
  
  src/ChoiceDialog.cpp
  src/ChoiceModal.cpp
  src/PlaneScroll.cpp
  src/ScrollBody.cpp
  src/TreeView.cpp
  src/Cards.cpp
  src/Card.cpp
  src/CardView.cpp
  src/PopupMenu.cpp
  src/CommandPalette.cpp
  src/FuzzyMatch.cpp
  src/Gallery.cpp
  src/InfoDialog.cpp
  src/InfoModal.cpp
  src/ChartModal.cpp
  src/Graph.cpp
  src/GraphImage.cpp
  src/GraphLayout.cpp
  src/FormModal.cpp
  src/InlineEditor.cpp
  src/EscapeCoalescer.cpp
  src/FrameRequest.cpp
  src/ThreadPosts.cpp
  src/LinkStatus.cpp
  src/KeyReader.cpp
  src/Markdown.cpp
  src/MenuBar.cpp
  src/MenuBarWidget.cpp
  src/Table.cpp
  src/TableIcon.cpp
  src/Tooltip.cpp
  src/TooltipService.cpp
  src/Charts.cpp
  src/term/CellCharts.cpp
  src/term/CellGraphics.cpp
  src/LineChart.cpp
  src/term/SubcellGlyphs.cpp
  src/term/BackdropEmulation.cpp
  src/term/Discovery.cpp
  src/term/FrameEncoder.cpp
  src/term/FramePacer.cpp
  src/term/Deflate.cpp
  src/term/ImageEncoder.cpp
  src/term/PictureSettle.cpp
  src/term/KittyImages.cpp
  src/term/InputParser.cpp
  src/term/Sgr.cpp
  src/term/TextBlocks.cpp
  src/term/TermEvent.cpp
  src/TestBackend.cpp)
# The revision `version` says the toolkit was built from.
execute_process(COMMAND git -C ${CMAKE_CURRENT_SOURCE_DIR} rev-parse --short HEAD
  OUTPUT_VARIABLE CELLUI_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT CELLUI_REVISION)
  set(CELLUI_REVISION "unknown")
endif()
set_source_files_properties(src/Version.cpp PROPERTIES COMPILE_DEFINITIONS "CELLUI_REVISION=\"${CELLUI_REVISION}\"")
if(NOT WIN32)
  target_sources(cellui PRIVATE src/LineBackend.cpp src/PollEventLoop.cpp src/term/OutputQueue.cpp src/term/Restoration.cpp
                 src/term/TerminalInput.cpp src/term/TerminalOutput.cpp src/term/TerminalSession.cpp)
  find_package(Threads REQUIRED)
  target_link_libraries(cellui PUBLIC Threads::Threads)
  if(APPLE)
    target_link_libraries(cellui PUBLIC iconv)  # Charset.cpp: macOS keeps iconv in its own library
  endif()
endif()
# The GTK 4 window backend (cellui/gtk/): CELLUI_ENABLE_GTK, set by the
# including project (SYNTH_ENABLE_GTK) or, standalone, found here.
if(CELLUI_STANDALONE AND NOT DEFINED CELLUI_ENABLE_GTK AND NOT WIN32 AND NOT APPLE)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(CELLUI_GTK4_PROBE QUIET gtk4>=4.10)
  endif()
  if(CELLUI_GTK4_PROBE_FOUND)
    set(CELLUI_ENABLE_GTK ON)
  endif()
endif()
if(CELLUI_ENABLE_GTK)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(CELLUI_GTK4 REQUIRED IMPORTED_TARGET gtk4>=4.10)
  target_sources(cellui PRIVATE src/gtk/GlibEventLoop.cpp src/gtk/Window.cpp src/gtk/X11CapsLock.cpp)
  target_link_libraries(cellui PRIVATE PkgConfig::CELLUI_GTK4)
  target_compile_definitions(cellui PUBLIC CELLUI_HAS_GTK)
  # Xlib's XKB, to clear Caps Lock again on X11 (Window::setCapsLockAsKey); without it the lock toggles as usual.
  pkg_check_modules(CELLUI_X11 QUIET IMPORTED_TARGET x11)
  if(CELLUI_X11_FOUND)
    target_link_libraries(cellui PRIVATE PkgConfig::CELLUI_X11)
    target_compile_definitions(cellui PRIVATE CELLUI_HAS_X11)
  endif()
  # Needs a display: run under Xvfb (xvfb-run) when there is none, skipped
  # when neither exists.
  if(CELLUI_BUILD_TESTS)
    add_executable(cellui_gtk_tests tests/test_main.cpp tests/GtkWindowTests.cpp)
    target_link_libraries(cellui_gtk_tests PRIVATE cellui PkgConfig::CELLUI_GTK4)
    if(CELLUI_X11_FOUND)
      target_compile_definitions(cellui_gtk_tests PRIVATE CELLUI_HAS_X11)
    endif()
    find_program(CELLUI_XVFB_RUN xvfb-run)
    if(CELLUI_XVFB_RUN)
      add_test(NAME cellui_gtk_tests COMMAND ${CELLUI_XVFB_RUN} -a $<TARGET_FILE:cellui_gtk_tests>)
    else()
      add_test(NAME cellui_gtk_tests COMMAND cellui_gtk_tests)
    endif()
    set_tests_properties(cellui_gtk_tests PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: no display")
    if(CELLUI_ENABLE_TSAN AND CELLUI_STANDALONE)
      # GTK, Pango, fontconfig and Mesa are not instrumented either (tools/tsan_gtk.supp).
      set_tests_properties(cellui_gtk_tests PROPERTIES ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tools/tsan_gtk.supp")
    endif()
  endif()
endif()
# The Vulkan layer (cellui/vulkan/): CELLUI_ENABLE_VULKAN, set by the
# including project or, by default, on when the Vulkan headers and glslang are
# found. The shaders are compiled to SPIR-V here and embedded as headers; the
# loader is linked, so a machine without a Vulkan driver reports "no device"
# instead of failing to start.
if(NOT DEFINED CELLUI_ENABLE_VULKAN)
  find_package(Vulkan QUIET)
  find_program(CELLUI_GLSLANG glslangValidator)
  if(Vulkan_FOUND AND CELLUI_GLSLANG)
    set(CELLUI_ENABLE_VULKAN ON)
  endif()
endif()
if(CELLUI_ENABLE_VULKAN)
  find_package(Vulkan REQUIRED)
  find_program(CELLUI_GLSLANG glslangValidator REQUIRED)
  # volk loads the Vulkan loader at run time, so a machine with no driver
  # reports "no device" and nothing links libvulkan; VMA allocates the memory.
  # Both are fetched at pinned commits, as canvas is, and compiled here
  # without our warning flags.
  enable_language(C)
  include(FetchContent)
  FetchContent_Declare(volk
    GIT_REPOSITORY https://github.com/zeux/volk
    GIT_TAG f2a16e3e19c2349b873343b2dc38a1d4c25af23a  # vulkan-sdk-1.3.275.0
    SOURCE_SUBDIR cellui_no_add_subdirectory)
  FetchContent_Declare(vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator
    GIT_TAG 009ecd192c1289c7529bff248a16cfe896254816  # v3.1.0
    SOURCE_SUBDIR cellui_no_add_subdirectory)
  FetchContent_MakeAvailable(volk vma)
  # The window the Vulkan backend opens: the system's SDL3 (libsdl3-dev), never built from source. AUTO (the
  # default) uses it where it is found, on Linux; ON insists on it; OFF leaves the backend with no window host
  # (the offscreen one still works).
  set(CELLUI_ENABLE_SDL AUTO CACHE STRING "Use SDL3 for the window of the Vulkan backend: AUTO, ON or OFF")
  set_property(CACHE CELLUI_ENABLE_SDL PROPERTY STRINGS AUTO ON OFF)
  set(CELLUI_USE_SDL OFF)
  if(NOT CELLUI_ENABLE_SDL STREQUAL "OFF" AND NOT CELLUI_ENABLE_SDL STREQUAL "0")
    if(WIN32 OR APPLE)
      if(NOT CELLUI_ENABLE_SDL STREQUAL "AUTO")
        message(FATAL_ERROR "CELLUI_ENABLE_SDL: the SDL3 window host is Linux only")
      endif()
    elseif(CELLUI_ENABLE_SDL STREQUAL "AUTO")
      find_package(SDL3 QUIET CONFIG)
      if(SDL3_FOUND)
        set(CELLUI_USE_SDL ON)
      else()
        message(STATUS "Vulkan window: SDL3 not found (install libsdl3-dev); --ui vulkan has no window host")
      endif()
    else()
      find_package(SDL3 REQUIRED CONFIG)
      set(CELLUI_USE_SDL ON)
    endif()
  endif()
  set_source_files_properties(${volk_SOURCE_DIR}/volk.c PROPERTIES COMPILE_OPTIONS "-w")
  set_source_files_properties(src/vulkan/VmaImpl.cpp PROPERTIES COMPILE_OPTIONS "-w")
  set(CELLUI_SHADER_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
  file(MAKE_DIRECTORY ${CELLUI_SHADER_DIR})
  set(CELLUI_SHADER_HEADERS)
  foreach(shader solid.vert solid.frag sample.frag cells.vert cells.frag glyphs.vert glyphs.frag pictures.vert pictures.frag shadow.vert shadow.frag shape.vert shape.frag blur.vert blur.frag blend.frag bloom_extract.frag bloom_composite.frag downsample.frag bloom_compare.comp output.frag output_hdr10.frag runs.vert runs.frag)
    string(REPLACE "." "_" shader_var ${shader})
    set(header ${CELLUI_SHADER_DIR}/${shader}.h)
    # Fixed compute workgroups need no optional maintenance4 feature.
    set(shader_env vulkan1.3)
    if(shader STREQUAL "bloom_compare.comp")
      set(shader_env vulkan1.1)
    endif()
    add_custom_command(OUTPUT ${header}
      COMMAND ${CELLUI_GLSLANG} -V --target-env ${shader_env} --vn ${shader_var}_spv -o ${header}
              ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/${shader}
      DEPENDS src/vulkan/shaders/${shader}
      COMMENT "SPIR-V ${shader}")
    list(APPEND CELLUI_SHADER_HEADERS ${header})
  endforeach()
  add_library(cellui_vulkan STATIC src/vulkan/Context.cpp src/vulkan/Device.cpp src/vulkan/AtlasImage.cpp src/vulkan/BloomReuse.cpp src/vulkan/Renderer.cpp src/vulkan/Backend.cpp src/vulkan/OffscreenHost.cpp src/vulkan/Open.cpp src/vulkan/VmaImpl.cpp ${volk_SOURCE_DIR}/volk.c ${CELLUI_SHADER_HEADERS})
  target_include_directories(cellui_vulkan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include PRIVATE ${CELLUI_SHADER_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_include_directories(cellui_vulkan SYSTEM PRIVATE ${Vulkan_INCLUDE_DIRS} ${volk_SOURCE_DIR} ${vma_SOURCE_DIR}/include)
  # Every Vulkan function comes from volk; VMA asks it for them at run time.
  target_compile_definitions(cellui_vulkan PRIVATE VK_NO_PROTOTYPES VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
  target_link_libraries(cellui_vulkan PUBLIC cellui PRIVATE ${CMAKE_DL_LIBS})
  target_compile_definitions(cellui_vulkan PUBLIC CELLUI_HAS_VULKAN)
  if(CELLUI_USE_SDL)
    target_sources(cellui_vulkan PRIVATE src/vulkan/SdlHost.cpp)
    target_link_libraries(cellui_vulkan PRIVATE SDL3::SDL3)
    target_compile_definitions(cellui_vulkan PRIVATE CELLUI_HAS_SDL)
  endif()
  # cellui opens and probes it (`--ui vulkan`, the probe `auto` uses); the two static libraries need each other.
  target_link_libraries(cellui PRIVATE cellui_vulkan)
  target_compile_definitions(cellui PRIVATE CELLUI_HAS_VULKAN)
  # What the gallery (and a program) may ask for: the backend opens through cellui/vulkan/Open.h.
  target_compile_definitions(cellui PUBLIC CELLUI_VULKAN_BACKEND)
  if(CELLUI_BUILD_TESTS)
    # What the machine's Vulkan offers, for a person to run on real hardware.
    add_executable(cellui_vulkan_probe tools/vulkan_probe.cpp)
    target_link_libraries(cellui_vulkan_probe PRIVATE cellui_vulkan)
    if(CELLUI_USE_SDL)
      target_compile_definitions(cellui_vulkan_probe PRIVATE CELLUI_HAS_SDL VK_NO_PROTOTYPES)
      target_include_directories(cellui_vulkan_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
      target_include_directories(cellui_vulkan_probe SYSTEM PRIVATE ${Vulkan_INCLUDE_DIRS} ${volk_SOURCE_DIR} ${vma_SOURCE_DIR}/include)
    endif()
    add_executable(cellui_vulkan_tests tests/test_main.cpp tests/VulkanTests.cpp tests/VulkanDeviceTests.cpp tests/VulkanBlurKernelTests.cpp tests/VulkanRendererTests.cpp tests/VulkanBackendTests.cpp tests/VulkanOutputTests.cpp tests/VulkanWorkerTests.cpp)
    target_link_libraries(cellui_vulkan_tests PRIVATE cellui_vulkan)
    # The tests use the layer below Context.
    target_include_directories(cellui_vulkan_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan ${CELLUI_SHADER_DIR})
    target_include_directories(cellui_vulkan_tests SYSTEM PRIVATE ${Vulkan_INCLUDE_DIRS} ${volk_SOURCE_DIR} ${vma_SOURCE_DIR}/include)
    target_compile_definitions(cellui_vulkan_tests PRIVATE VK_NO_PROTOTYPES)
    if(CELLUI_USE_SDL)
      # A window needs a display: where there is none the tests say so and pass.
      target_sources(cellui_vulkan_tests PRIVATE tests/VulkanWindowTests.cpp tests/VulkanPresentTests.cpp tests/VulkanWindowWorkerTests.cpp)
      target_link_libraries(cellui_vulkan_tests PRIVATE SDL3::SDL3)
    endif()
    # The window tests need a display; xvfb gives one, and without either they say so and pass.
    find_program(CELLUI_XVFB_RUN xvfb-run)
    if(CELLUI_USE_SDL AND CELLUI_XVFB_RUN)
      add_test(NAME cellui_vulkan_tests COMMAND ${CELLUI_XVFB_RUN} -a $<TARGET_FILE:cellui_vulkan_tests>)
    else()
      add_test(NAME cellui_vulkan_tests COMMAND cellui_vulkan_tests)
    endif()
    # With the Khronos validation layer installed it checks every call (and the
    # barriers), and anything it reports fails the test; without it, nothing changes.
    set_tests_properties(cellui_vulkan_tests PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: no Vulkan"
      FAIL_REGULAR_EXPRESSION "Validation Error"
      ENVIRONMENT "VK_LOADER_LAYERS_ENABLE=*validation*;VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT")
  endif()
endif()
# The Windows window backend (cellui/win32/): a Win32 window drawn with
# Direct2D and DirectWrite, on a loop that waits on the message queue. All of
# it is part of Windows, so there is nothing to find.
if(WIN32)
  target_sources(cellui PRIVATE src/win32/Win32EventLoop.cpp src/win32/Window.cpp src/win32/WindowState.cpp
                 src/win32/WindowThread.cpp src/win32/Painter.cpp src/win32/TextFormats.cpp)
  # The DirectWrite helpers the window shares with the text provider are the provider library's.
  target_link_libraries(cellui PRIVATE cellui_text)
  target_link_libraries(cellui PRIVATE user32 gdi32 d2d1 dwrite dwmapi ole32 uuid)
  target_compile_definitions(cellui PUBLIC CELLUI_HAS_WIN32)
endif()
# The pixel versions draw with canvas' Cairo backend, its Quartz 2D one on
# Apple platforms or its GDI+ one on Windows. The cell rasterizer (the GTK
# window's, the terminal's backdrops) is not built on Windows, whose window
# draws cells itself.
target_sources(cellui PRIVATE src/AtlasSheet.cpp src/GlyphSheet.cpp src/TextRunRasterizer.cpp src/TextRunSheet.cpp src/Charset.cpp src/Dial.cpp src/DialImage.cpp src/Gauge.cpp src/ControlDrawing.cpp src/ControlSkin.cpp src/CurveView.cpp src/Fader.cpp src/Knob.cpp src/LevelBar.cpp src/PolarPad.cpp src/RangeBar.cpp src/SegmentedControl.cpp src/Stepper.cpp src/ToggleControl.cpp src/ValueControl.cpp src/ValueScale.cpp src/HeatmapImage.cpp src/HeatmapChart.cpp src/LatencyStats.cpp src/PixelCharts.cpp src/Lamp.cpp src/HdrSplit.cpp src/HdrBloom.cpp src/SparklineImage.cpp src/TraceImage.cpp src/WaveformImage.cpp)
if(NOT WIN32)
  target_sources(cellui PRIVATE src/CanvasRasterizer.cpp)
  target_compile_definitions(cellui PRIVATE CELLUI_CANVAS_RASTERIZER)
endif()
if(NOT WIN32 AND NOT APPLE)
  # FontFallback.h.
  target_link_libraries(cellui PRIVATE PkgConfig::CELLUI_FONTCONFIG)
  if(TARGET cellui_text)
    target_link_libraries(cellui PRIVATE cellui_text)
    target_compile_definitions(cellui PRIVATE CELLUI_TEXT_PROVIDER)
  elseif(TARGET cellui_vulkan)
    message(FATAL_ERROR "cellui's Vulkan window sets text with FreeType, HarfBuzz, FriBidi and fontconfig: install "
                        "libfreetype-dev, libharfbuzz-dev, libfribidi-dev and libfontconfig1-dev, or their equivalents")
  endif()
  if(TARGET cellui_vulkan)
    target_link_libraries(cellui_vulkan PRIVATE PkgConfig::CELLUI_FONTCONFIG)
    if(TARGET cellui_vulkan_tests)
      target_link_libraries(cellui_vulkan_tests PRIVATE PkgConfig::CELLUI_FONTCONFIG)
    endif()
  endif()
endif()
target_compile_definitions(cellui PRIVATE CELLUI_PIXEL_SCOPES)
# canvas' headers are reached as SYSTEM includes.
target_include_directories(cellui SYSTEM PUBLIC ${canvas_SOURCE_DIR}/include)
target_link_libraries(cellui PUBLIC cellui_widgets canvas cellui_compositor)
# The headers use C++20 (std::span): a program that links cellui gets it whatever it sets itself.
target_compile_features(cellui PUBLIC cxx_std_20)
target_include_directories(cellui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(cellui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(cellui SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
if(CELLUI_UTF8PROC_FETCHED)
  # The fetched target carries its include directory and UTF8PROC_STATIC.
  target_link_libraries(cellui_scene PUBLIC utf8proc)
else()
  target_include_directories(cellui_scene PRIVATE ${UTF8PROC_INCLUDE_DIR})
  target_link_libraries(cellui_scene PUBLIC ${UTF8PROC_LIBRARY})
  # utf8proc's header declares dllimport symbols unless told it is static.
  if(WIN32 AND UTF8PROC_LIBRARY MATCHES "\\.a$" AND NOT UTF8PROC_LIBRARY MATCHES "\\.dll\\.a$")
    target_compile_definitions(cellui_scene PRIVATE UTF8PROC_STATIC=1)
  endif()
endif()

if(CELLUI_BUILD_TESTS)
# Compile the README example itself so it stays usable as the public API evolves.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/README.md" cellui_readme)
string(REPLACE "\r\n" "\n" cellui_readme "${cellui_readme}")
string(REGEX MATCH "### A small application\n\n```cpp\n([^`]*)```" cellui_die_example "${cellui_readme}")
if(NOT cellui_die_example)
  message(FATAL_ERROR "README.md is missing the small application example")
endif()
set(cellui_die_source "${CMAKE_MATCH_1}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/readme_die.cpp" CONTENT "${cellui_die_source}")
add_executable(cellui_die "${CMAKE_CURRENT_BINARY_DIR}/readme_die.cpp")
target_link_libraries(cellui_die PRIVATE cellui)
# The same program on a TestBackend (tests/ReadmeDie.h).
set(cellui_die_tested "${cellui_die_source}")
foreach(line IN ITEMS "cellui::Application app(argc, argv)" "return app.run()")
  string(FIND "${cellui_die_source}" "${line}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "the README example no longer has: ${line}")
  endif()
endforeach()
string(REPLACE "cellui::Application app(argc, argv);" "auto owned = testedApplication();\n  cellui::Application &app = *owned;"
       cellui_die_tested "${cellui_die_tested}")
string(REPLACE "return app.run();" "return driveDie(app, button);" cellui_die_tested "${cellui_die_tested}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/readme_die_tested.cpp" CONTENT "#include \"ReadmeDie.h\"\n${cellui_die_tested}")
add_executable(cellui_die_tested "${CMAKE_CURRENT_BINARY_DIR}/readme_die_tested.cpp")
if(NOT MSVC)
  target_compile_options(cellui_die_tested PRIVATE -Wno-unused-parameter)
endif()
target_include_directories(cellui_die_tested PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(cellui_die_tested PRIVATE cellui)
add_test(NAME cellui_readme_die_screen COMMAND cellui_die_tested)
set_tests_properties(cellui_readme_die_screen PROPERTIES TIMEOUT 30)

# Prints the gallery page (every style and widget the library has).
add_subdirectory(examples)
add_executable(cellui_gallery gallery/main.cpp)
target_link_libraries(cellui_gallery PRIVATE cellui)
if(NOT WIN32)
  # Driven by tools/pacing/run_assertions.py.
  add_executable(cellui_pacing_probe tools/pacing_probe.cpp)
  target_link_libraries(cellui_pacing_probe PRIVATE cellui)
  # Times the deflate encoder on raw pictures (see the file's top comment).
  add_executable(cellui_deflate_bench tools/deflate_bench.cpp)
  target_link_libraries(cellui_deflate_bench PRIVATE cellui)
  # Times the picture encoder and hashes its bytes, so a speed-up can be shown to leave them alone.
  add_executable(cellui_sixel_bench tools/sixel_bench.cpp)
  target_link_libraries(cellui_sixel_bench PRIVATE cellui)
  # Driven by tools/dumb/run_assertions.py: the dumb and headless platforms through pipes, a pty and signals.
  add_executable(cellui_dumb_probe tools/dumb_probe.cpp)
  target_link_libraries(cellui_dumb_probe PRIVATE cellui)
  # The frame pacer against shaped ptys (bandwidth, latency, a silent terminal).
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME cellui_pacing_harness
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/pacing/run_assertions.py $<TARGET_FILE:cellui_pacing_probe>)
    # The checks that depend on when a reply is read, with the frames on a thread of their own.
    add_test(NAME cellui_pacing_harness_worker
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/pacing/run_assertions.py $<TARGET_FILE:cellui_pacing_probe>
              --only=1 --only=3 --only=7 --only=10 --probe-arg=--worker --probe-arg=1)
    set_tests_properties(cellui_pacing_harness_worker PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
    add_test(NAME cellui_dumb_platform
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/dumb/run_assertions.py $<TARGET_FILE:cellui_dumb_probe>)
    set_tests_properties(cellui_dumb_platform PROPERTIES TIMEOUT 120)
    add_test(NAME cellui_readme_die
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/dumb/check_die.py $<TARGET_FILE:cellui_die>
              ${CMAKE_CURRENT_BINARY_DIR}/readme_die.cpp)
    set_tests_properties(cellui_readme_die PROPERTIES TIMEOUT 30)
    # Timing-based: parallel load on a busy machine would fail its checks.
    set_tests_properties(cellui_pacing_harness PROPERTIES TIMEOUT 400 RUN_SERIAL TRUE)
    # tools/e2e/ptyscreen.py, the pty screen reader applications' end-to-end
    # scripts use; skipped (77) where pyte is not installed.
    add_test(NAME cellui_ptyscreen
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/e2e/selftest.py)
    set_tests_properties(cellui_ptyscreen PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
  endif()
endif()

# A consumer that sets its own standard, below the one the headers need, to check the target carries the requirement.
add_library(cellui_consumer_smoke OBJECT tests/ConsumerSmoke.cpp)
set_target_properties(cellui_consumer_smoke PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_link_libraries(cellui_consumer_smoke PRIVATE cellui)

# The library's own tests: plain functions registered with TEST(), run by
# tests/test_main.cpp; no framework dependency.
add_executable(cellui_scene_tests tests/test_main.cpp tests/SceneTests.cpp)
target_link_libraries(cellui_scene_tests PRIVATE cellui::scene)
set_target_properties(cellui_scene_tests PROPERTIES CXX_STANDARD 17)
add_test(NAME cellui_scene_tests COMMAND cellui_scene_tests)
if(TARGET cellui_text)
  add_executable(cellui_text_tests tests/test_main.cpp tests/TextProviderTests.cpp)
  target_include_directories(cellui_text_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(cellui_text_tests PRIVATE cellui_text cellui_compositor)
  target_compile_definitions(cellui_text_tests PRIVATE CELLUI_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  add_test(NAME cellui_text_tests COMMAND cellui_text_tests)
endif()
add_executable(cellui_raster_tests tests/test_main.cpp tests/PathRasterizerTests.cpp)
target_include_directories(cellui_raster_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(cellui_raster_tests PRIVATE cellui_raster)
add_test(NAME cellui_raster_tests COMMAND cellui_raster_tests)
add_executable(cellui_compositor_tests tests/test_main.cpp tests/SceneCompositorTests.cpp tests/SceneFuzzTests.cpp)
target_include_directories(cellui_compositor_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(cellui_compositor_tests PRIVATE cellui::compositor)
set_target_properties(cellui_compositor_tests PROPERTIES CXX_STANDARD 17)
add_test(NAME cellui_compositor_tests COMMAND cellui_compositor_tests)
add_executable(cellui_widget_tests tests/test_main.cpp tests/SemanticsTests.cpp tests/SurfaceCommitTests.cpp)
target_link_libraries(cellui_widget_tests PRIVATE cellui_widgets)
add_test(NAME cellui_widget_tests COMMAND cellui_widget_tests)
add_executable(cellui_tests
  tests/test_main.cpp
  tests/BackendChoiceTests.cpp
  tests/CompletionTests.cpp
  tests/CharsetTests.cpp
  tests/StyledTextTests.cpp
  tests/LinePromptTests.cpp
  tests/LineShellTests.cpp
  tests/LineSyntaxTests.cpp
  tests/PlainTextTests.cpp
  tests/TerminfoTests.cpp
  tests/SurfacePlaneTests.cpp
  tests/SurfaceSceneTests.cpp
  tests/SurfaceCommitTests.cpp
  tests/UiClockTests.cpp
  tests/DriverTests.cpp
  tests/SceneReplayTests.cpp
  tests/CellBufferTests.cpp
  tests/ChoiceDialogTests.cpp
  tests/ModalDialogTests.cpp
  tests/TextCursorTests.cpp
  tests/FormModalTests.cpp
  tests/ChartModalTests.cpp
  tests/ChoiceListTests.cpp
  tests/ScrollBodyTests.cpp
  tests/TreeViewTests.cpp
  tests/PlanePositionTests.cpp
  tests/CardTests.cpp
  tests/CommandPaletteTests.cpp
  tests/ColorTests.cpp
  tests/DiscoveryTests.cpp
  tests/TextBlocksTests.cpp
  tests/KittyImagesTests.cpp
  tests/EventTests.cpp
  tests/InputTests.cpp
  tests/SignalTests.cpp
  tests/WidgetTests.cpp
  tests/FadeTests.cpp
  tests/FrameEncoderTests.cpp
  tests/FramePacerTests.cpp
  tests/DeflateTests.cpp
  tests/LinkStatusTests.cpp
  tests/RenderingCostTests.cpp
  tests/FrameGateTests.cpp
  tests/FramesApartTests.cpp
  tests/RenderWorkerTests.cpp
  tests/WorkerScrollTests.cpp
  tests/ImageEncoderTests.cpp
  tests/PictureSettleTests.cpp
  tests/GalleryTests.cpp
  tests/HeatmapChartTests.cpp
  tests/InfoDialogTests.cpp
  tests/MarkdownTests.cpp
  tests/ThemeTests.cpp
  tests/SpinnerTests.cpp
  tests/ButtonTests.cpp
  tests/CheckboxTests.cpp
  tests/TextInputTests.cpp tests/NumberInputTests.cpp tests/DropDownTests.cpp
  tests/TreeTests.cpp
  tests/GraphTests.cpp
  tests/WheelAccelerationTests.cpp
  tests/SubcellGlyphsTests.cpp
  tests/ViewportTests.cpp
  tests/InlineEditorTests.cpp
  tests/InputParserTests.cpp
  tests/KeymapTests.cpp
  tests/GlyphMeterTests.cpp
  tests/EscapeCoalescerTests.cpp
  tests/KeyReaderTests.cpp
  tests/LineEditorTests.cpp
  tests/TextFieldTests.cpp
  tests/MenuBarTests.cpp
  tests/TableTests.cpp
  tests/TooltipTests.cpp
  tests/TooltipServiceTests.cpp
  tests/LayoutTests.cpp
  tests/StatusLineTests.cpp
  tests/TestBackendTests.cpp
  tests/ApplicationTests.cpp
  tests/FrameRequestTests.cpp
  tests/ImageSlotTests.cpp
  tests/GraphicsImageTests.cpp
  tests/CoverageGraphicsTests.cpp
  tests/TerminalGraphicsTests.cpp
  tests/CellSlotTests.cpp
  tests/SystemInfoTests.cpp
  tests/MeterTests.cpp
  tests/ImageLoaderTests.cpp
  tests/Utf8Tests.cpp)
if(TARGET cellui_text AND NOT APPLE)
  target_compile_definitions(cellui_tests PRIVATE CELLUI_TEXT_PROVIDER CELLUI_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
endif()
if(NOT WIN32)
  target_sources(cellui_tests PRIVATE tests/BackdropEmulationTests.cpp tests/CanvasRasterizerTests.cpp tests/TextSheetTests.cpp tests/EventLoopTests.cpp tests/ThreadPostsTests.cpp tests/TerminalSessionTests.cpp tests/TerminalWorkerTests.cpp tests/HeatmapImageTests.cpp tests/HdrSplitTests.cpp tests/HdrBloomTests.cpp tests/LampTests.cpp tests/GaugeTests.cpp tests/ControlTests.cpp
    tests/SparklineTests.cpp
  tests/CanvasThreadsTests.cpp
  tests/LatencyStatsTests.cpp
  tests/StageStatsTests.cpp tests/DialTests.cpp tests/ApplicationFontTests.cpp)
endif()
if(WIN32)
  target_sources(cellui_tests PRIVATE tests/Win32LoopTests.cpp)
endif()
target_link_libraries(cellui_tests PRIVATE cellui cellui_testing)
target_include_directories(cellui_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(NOT WIN32 AND NOT APPLE)
  target_link_libraries(cellui_tests PRIVATE PkgConfig::CELLUI_FONTCONFIG)
endif()
target_compile_definitions(cellui_tests PRIVATE CELLUI_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
add_test(NAME cellui_tests COMMAND cellui_tests)
if(WIN32)
  # The window tests need a desktop; ctest reports them skipped where there is none.
  add_executable(cellui_win32_tests tests/test_main.cpp tests/Win32WindowTests.cpp tests/Win32WorkerTests.cpp
                 tests/Win32TextTests.cpp)
  target_link_libraries(cellui_win32_tests PRIVATE cellui)
  target_include_directories(cellui_win32_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  add_test(NAME cellui_win32_tests COMMAND cellui_win32_tests)
  set_tests_properties(cellui_win32_tests PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: no display")
endif()
if(CELLUI_ENABLE_TSAN AND CELLUI_STANDALONE)
  set_tests_properties(cellui_tests cellui_scene_tests cellui_compositor_tests cellui_widget_tests PROPERTIES ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tools/tsan.supp")
endif()
if(CELLUI_ENABLE_SANITIZERS AND CELLUI_STANDALONE)
  # fontconfig and cairo keep caches for the life of the process; leaks inside them are not ours to report.
  set_tests_properties(cellui_tests cellui_scene_tests cellui_compositor_tests cellui_widget_tests PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
endif()

# No text-to-float conversion that consults the locale (strtod, atof, scanf %f ...): use std::from_chars.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME cellui_no_locale_numbers
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_no_locale_numbers.py)
endif()

# Nothing in the library may reach into the application.
add_test(NAME cellui_includes_nothing_from_src
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_includes.cmake)
endif()

option(CELLUI_TEXT_TRIALS "Probes of the candidate Linux text providers (plans/canvas-replacement.md)" OFF)
if(CELLUI_TEXT_TRIALS)
  add_subdirectory(tools/text_trial)
  if(TARGET cellui_text AND NOT WIN32 AND NOT APPLE)
    add_subdirectory(tools/text_compare)
  endif()
endif()

option(CELLUI_PRESENT_TRIALS "Standalone SDL worker presentation trials (Linux)" OFF)
if(CELLUI_PRESENT_TRIALS)
  add_subdirectory(tools/present)
endif()
