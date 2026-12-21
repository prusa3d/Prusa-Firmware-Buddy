# Required puppy address-assignment regression

This standalone test executes the **unchanged production bodies** of
`run_address_assignment()` and `verify_address_assignment()` against a
small simulated bus. They are extracted at test time to isolate them from
the STM32 and RTOS dependencies of the rest of `PuppyBootstrap.cpp`.
The assignment/retry loop is not reimplemented in the test.

The bus models dynamic address broadcasts, resets of later docks, missing
devices, wrong types, conflicts and a configurable number of unacknowledged
assignment commands ignored after reset. Ignoring the first assignment is
a **fault-injection scenario**, not a claim that the electrical cause of
issue #5713 has been established.

With a C++23 host compiler and Python 3:

```sh
python3 tests/standalone/puppy_discovery/run.py --cxx g++
```

On Windows without a host C++ runtime, use Zig and Node.js:

```sh
python tests/standalone/puppy_discovery/run.py --cxx /path/to/zig --zig
```

The latter compiles a freestanding WebAssembly module. Tiny fixed-size
container/iterator stubs replace the host standard-library dependencies;
the production methods and fault-injection cases remain the same. No
firmware or UART emulator is involved. Both modes write generated sources
and results under `build/tests/puppy_discovery`, or `--output-dir`.

The `v9.2.0` baseline is expected to fail the affected cases; the candidate
must pass all eleven. Normal discovery, optional empty docks, bounded
failure for missing mandatory devices, wrong types, persistent conflicts
and final address verification are checked in addition to recovery from
one or two lost assignments. The test verifies that retrying a required
dock does not reset that same dock, and that no later address is assigned
after a required dock exhausts its retries.

This is an isolated algorithm regression, not evidence that a specific
bootloader, electrical reset or UART fault has been reproduced. New
printer tests are still required for #5713.
