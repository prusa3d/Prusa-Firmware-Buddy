set(CMAKE_SYSTEM_NAME
    "Generic"
    CACHE STRING ""
    )
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM
    NEVER
    CACHE STRING ""
    )
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY
    NEVER
    CACHE STRING ""
    )
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE
    NEVER
    CACHE STRING ""
    )

include(CMakeForceCompiler)
cmake_force_c_compiler("${CROSS_PREFIX}gcc" GNU)
cmake_force_cxx_compiler("${CROSS_PREFIX}g++" GNU)

# vim: expandtab:ts=2:sw=2:smartindent
