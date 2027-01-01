# The C2 trial of Linux text providers (plans/canvas-replacement.md): probes, not linked into the library.
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(TRIAL_PANGOFT2 REQUIRED IMPORTED_TARGET pangoft2)
pkg_check_modules(TRIAL_PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(TRIAL_DIRECT REQUIRED IMPORTED_TARGET freetype2 harfbuzz fontconfig fribidi libutf8proc)

function(text_trial name source)
  add_executable(${name} main.cpp ${source})
  target_compile_features(${name} PRIVATE cxx_std_20)
  target_link_libraries(${name} PRIVATE ${ARGN} Threads::Threads)
endfunction()

text_trial(text_trial_pangoft2 pango.cpp PkgConfig::TRIAL_PANGOFT2)
text_trial(text_trial_pangocairo pango.cpp PkgConfig::TRIAL_PANGOCAIRO)
target_compile_definitions(text_trial_pangocairo PRIVATE TRIAL_CAIRO)
text_trial(text_trial_direct direct.cpp PkgConfig::TRIAL_DIRECT)
