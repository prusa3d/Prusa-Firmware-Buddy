target_sources(firmware PRIVATE screen_gantry_squareness.cpp)

if(HAS_GANTRY_SQUARENESS_FIXTURE)
  target_sources(firmware PRIVATE fixture_gantry_squareness.cpp)
else()
  target_sources(firmware PRIVATE indx_gantry_squareness.cpp)
endif()
