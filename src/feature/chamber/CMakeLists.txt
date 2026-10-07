target_sources(firmware PRIVATE chamber.cpp)

if(XBUDDY_EXTENSION_VARIANT_IS_STANDARD OR HAS_HTCONTROLLER)
  target_sources(firmware PRIVATE fan_cooling.cpp overheating_alarm.cpp)
endif()
