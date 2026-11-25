# GPIO pin with its active level, shared by the puppies. Header only; the puppy supplies
# <device/hal.h>.
add_library(puppy_shared_gpio INTERFACE)
target_include_directories(puppy_shared_gpio INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
