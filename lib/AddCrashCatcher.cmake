add_library(CrashCatcher INTERFACE)

target_include_directories(CrashCatcher INTERFACE CrashCatcher/include)

# Dereferencing PC is not guaranteed to be safe during a crash: it can be stale and trigger a second
# HardFault with lockup
target_compile_definitions(CrashCatcher INTERFACE CRASH_CATCHER_ISBKPT_SUPPORT=0)
