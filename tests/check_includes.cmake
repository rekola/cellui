cmake_minimum_required(VERSION 3.12)

# Fails if a file in this repository includes a header by a path that leaves the
# library (a "../" that climbs out of it, or anything under src/).
file(GLOB_RECURSE files ${DIR}/include/*.h ${DIR}/src/*.cpp ${DIR}/src/*.h ${DIR}/tests/*.cpp ${DIR}/tests/*.h)
set(bad "")
foreach(f ${files})
  file(STRINGS ${f} lines REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]*(\\.\\./|src/)")
  if(lines)
    list(APPEND bad "${f}: ${lines}")
  endif()
endforeach()
if(bad)
  string(REPLACE ";" "\n" bad "${bad}")
  message(FATAL_ERROR "cellui must not include anything outside the repository:\n${bad}")
endif()

# The scene/compositor's complete in-repository include closure is data-only.
# An explicit list also catches an indirect dependency through a newly added
# widget/service header (not just headers whose names contain "Plane").
set(visual_headers
  include/cellui/Backdrop.h
  include/cellui/BackdropLayer.h
  include/cellui/BlendMode.h
  include/cellui/CellBorder.h
  include/cellui/CellBuffer.h
  include/cellui/Color.h
  include/cellui/Glide.h # a value and the time, nothing else
  include/cellui/Hatch.h
  include/cellui/FrameRequester.h
  include/cellui/Graphics.h
  include/cellui/Image.h
  include/cellui/MouseCursor.h
  include/cellui/OptionalFeature.h # data-only producer attribution carried by Image
  include/cellui/PictureData.h # value-only raster output data, no Plane dependency
  include/cellui/SlotGeometry.h
  include/cellui/TextStyle.h
  include/cellui/Utf8.h
  src/CellGridSize.h)
file(GLOB_RECURSE scene_files ${DIR}/src/scene/*.cpp ${DIR}/src/scene/*.h ${DIR}/include/cellui/scene/*.h)
set(pending ${scene_files}
  ${DIR}/src/BlendMode.cpp ${DIR}/src/CellBuffer.cpp ${DIR}/src/Color.cpp
  ${DIR}/src/FrameRequester.cpp ${DIR}/src/Utf8.cpp)
set(visited "")
while(pending)
  list(GET pending 0 f)
  list(REMOVE_AT pending 0)
  if(f IN_LIST visited)
    continue()
  endif()
  list(APPEND visited "${f}")
  get_filename_component(parent "${f}" DIRECTORY)
  file(STRINGS "${f}" includes REGEX "^[ \t]*#[ \t]*include[ \t]*[<\"]")
  foreach(line IN LISTS includes)
    string(REGEX MATCH "[<\"]([^>\"]+)[>\"]" matched "${line}")
    if(NOT matched)
      continue()
    endif()
    set(header "${CMAKE_MATCH_1}")
    foreach(path "${parent}/${header}" "${DIR}/include/${header}" "${DIR}/src/${header}" "${DIR}/src/scene/${header}")
      if(EXISTS "${path}" AND NOT IS_DIRECTORY "${path}")
        get_filename_component(path "${path}" REALPATH)
        file(RELATIVE_PATH rel "${DIR}" "${path}")
        if(NOT path IN_LIST scene_files AND NOT rel IN_LIST visual_headers)
          message(FATAL_ERROR "scene dependency forbidden: ${f} includes ${rel}")
        endif()
        list(APPEND pending "${path}")
        break()
      endif()
    endforeach()
  endforeach()
endwhile()

# Chart representation belongs to the backend. No shared or native renderer
# may depend on the terminal's glyph chart implementation.
file(GLOB_RECURSE chart_boundary_files ${DIR}/include/cellui/*.h ${DIR}/src/*.h ${DIR}/src/*.cpp)
foreach(f IN LISTS chart_boundary_files)
  if(f MATCHES "/(src|include/cellui)/term/" OR f MATCHES "/src/TestBackend.cpp$")
    continue()
  endif()
  file(STRINGS "${f}" forbidden REGEX "(term/(CellCharts|GlyphMeter|SubcellGlyphs)\\.h|term::(cellCharts|terminalCharts|drawCellSparkline|drawCellTrace|drawCellWaveformRow)|\\.(sextants|octants))")
  if(forbidden)
    message(FATAL_ERROR "terminal chart dependency outside terminal backend: ${f}: ${forbidden}")
  endif()
endforeach()
