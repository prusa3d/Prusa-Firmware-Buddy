add_executable(piecewise_linear_tests piecewise_linear_tests.cpp)

target_include_directories(
  piecewise_linear_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                                 ${CMAKE_SOURCE_DIR}/src/module/modbus/htcontroller/include
  )

add_catch_test(piecewise_linear_tests)

add_executable(chamber_estimate_tests chamber_estimate_tests.cpp)

target_include_directories(
  chamber_estimate_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                                 ${CMAKE_SOURCE_DIR}/src/module/modbus/htcontroller/include
  )

add_catch_test(chamber_estimate_tests)

add_executable(
  regulator_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/regulator.cpp
                  regulator_tests.cpp
  )

target_include_directories(regulator_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src)

add_catch_test(regulator_tests)

add_executable(
  heater_monitor_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/heater_monitor.cpp
                       heater_monitor_tests.cpp
  )

target_include_directories(
  heater_monitor_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                               ${CMAKE_SOURCE_DIR}/src/module/utils/buddy_utils
  )

add_catch_test(heater_monitor_tests)

add_executable(
  tachometer_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/tachometer.cpp
                   tachometer_tests.cpp
  )

target_include_directories(tachometer_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src)

add_catch_test(tachometer_tests)

add_executable(
  fan_monitor_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/fan_monitor.cpp
                    fan_monitor_tests.cpp
  )

target_include_directories(
  fan_monitor_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                            ${CMAKE_SOURCE_DIR}/src/module/utils/buddy_utils
  )

add_catch_test(fan_monitor_tests)

add_executable(
  reference_monitor_tests
  ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/reference_monitor.cpp
  reference_monitor_tests.cpp
  )

target_include_directories(
  reference_monitor_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
  )

add_catch_test(reference_monitor_tests)

add_executable(
  sensor_report_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/sensor_report.cpp
                      sensor_report_tests.cpp
  )

target_include_directories(
  sensor_report_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
  )

add_catch_test(sensor_report_tests)

add_executable(
  current_sensor_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/current_sensor.cpp
                       current_sensor_tests.cpp
  )

target_include_directories(
  current_sensor_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                               ${CMAKE_SOURCE_DIR}/src/module/modbus/htcontroller/include
  )

target_link_libraries(current_sensor_tests safety)

add_catch_test(current_sensor_tests)

add_executable(
  heater_limiter_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/heater_limiter.cpp
                       heater_limiter_tests.cpp
  )

target_include_directories(
  heater_limiter_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
  )

target_link_libraries(heater_limiter_tests safety)

add_catch_test(heater_limiter_tests)

add_executable(dead_man_tests dead_man_tests.cpp)

target_include_directories(dead_man_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src)

add_catch_test(dead_man_tests)

add_executable(
  self_test_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/self_test.cpp
                  self_test_tests.cpp
  )

target_include_directories(
  self_test_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                          ${CMAKE_SOURCE_DIR}/src/module/modbus/htcontroller/include
  )

add_catch_test(self_test_tests)

add_executable(
  thermistor_tests ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src/control/thermistor.cpp
                   thermistor_tests.cpp
  )

target_include_directories(
  thermistor_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/puppy/htcontroller/src
                           ${CMAKE_SOURCE_DIR}/src/module/modbus/htcontroller/include
  )

add_catch_test(thermistor_tests)
