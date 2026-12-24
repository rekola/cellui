# Each example is a program of its own and, where the test driver can run it, a test: the copy that is tested has the
# driver's application in place of the one the example opens, and tests/Example<Name>.h in place of its run. The rest
# is the example's own source.
function(cellui_example name check)
  add_executable(cellui_${name} ${name}.cpp)
  target_link_libraries(cellui_${name} PRIVATE cellui)

  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp)
  file(READ ${name}.cpp source)
  foreach(line "cellui::Application app(argc, argv);" "return app.run();")
    string(FIND "${source}" "${line}" at)
    if(at EQUAL -1)
      message(FATAL_ERROR "examples/${name}.cpp no longer has: ${line}")
    endif()
  endforeach()
  string(REPLACE "cellui::Application app(argc, argv);"
         "cellui::testing::Driver driver; cellui::Application & app = driver.app(); (void)argc; (void)argv;" source "${source}")
  string(REPLACE "return app.run();" "return ${check}(driver);" source "${source}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}_tested.cpp" CONTENT "#include \"${check}.h\"\n${source}")
  add_executable(cellui_${name}_tested "${CMAKE_CURRENT_BINARY_DIR}/${name}_tested.cpp")
  target_include_directories(cellui_${name}_tested PRIVATE ${PROJECT_SOURCE_DIR}/tests)
  target_link_libraries(cellui_${name}_tested PRIVATE cellui::testing)
  add_test(NAME cellui_example_${name} COMMAND cellui_${name}_tested)
  set_tests_properties(cellui_example_${name} PROPERTIES TIMEOUT 30)
endfunction()

cellui_example(counter ExampleCounter)
cellui_example(temperature ExampleTemperature)
cellui_example(flight_booker ExampleFlightBooker)
