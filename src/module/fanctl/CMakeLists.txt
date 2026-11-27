add_library(fanctl STATIC src/CFanCtl3Wire.cpp src/CFanCtl3WireDynamic.cpp src/CFanCtlCommon.cpp)
target_include_directories(fanctl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(fanctl PRIVATE SG14 random random_sw)
