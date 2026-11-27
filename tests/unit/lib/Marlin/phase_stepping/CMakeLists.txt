add_compile_definitions(UNITTEST)
add_executable(
  Marlin_phase_stepping_tests
  ${CMAKE_CURRENT_SOURCE_DIR}/float_vs_fixed.cpp ${CMAKE_CURRENT_SOURCE_DIR}/lut_old.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/rounding.cpp
  ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src/feature/phase_stepping/lut.cpp
  )
target_include_directories(
  Marlin_phase_stepping_tests
  PUBLIC . ${CMAKE_SOURCE_DIR}/include
         ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src/feature/phase_stepping
  )
add_catch_test(Marlin_phase_stepping_tests)

# AddressSanitizer catches a write past the fixed peak buffer; a separate target keeps it off the
# other phase stepping tests.
add_executable(find_peaks_tests ${CMAKE_CURRENT_SOURCE_DIR}/find_peaks.cpp)
target_link_libraries(find_peaks_tests SG14 sfl-library)
target_include_directories(find_peaks_tests PRIVATE ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src)
target_compile_options(find_peaks_tests PRIVATE -fsanitize=address -fno-omit-frame-pointer)
target_link_options(find_peaks_tests PRIVATE -fsanitize=address)
add_catch_test(find_peaks_tests)
