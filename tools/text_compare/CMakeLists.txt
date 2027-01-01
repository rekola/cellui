# The provider beside canvas' text (plans/canvas-replacement.md).
add_executable(text_compare compare.cpp)
target_include_directories(text_compare PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(text_compare PRIVATE cellui cellui_text)
