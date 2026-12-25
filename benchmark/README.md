# Benchmark

    ./run.sh                      # time all the cases, single thread, one CPU
    ./run.sh -n 5 transient_long  # more repetitions, one case
    ./compare.sh old/bin/3D-ICE-Emulator   # check results against another build

To compare two builds alternate them (`-e` selects the emulator): timings on
shared machines can change by 50% from one minute to the next.

`cases/` contains the examples in `bin/` and the tests in `test/`, except that:

- `stack_dram` has power traces (without them nothing is simulated)
- `transient_long` is the solid test with a time step 10 times shorter
- `nonuniform` uses a finer discretization

`dump_temperatures.c` writes the raw double precision temperatures of all the
cells at all the steps, for comparisons beyond the digits that are printed.

## Solver

The linear systems are solved by `sources/direct_solver.c`. Set the environment
variable `TDICE_SOLVER=superlu` to use SuperLU_MT, as in the previous versions
(also used automatically if the other solver fails).

## Reference results

Wall-clock seconds, single thread, pinned to one CPU. Builds were run
alternately; the minimum is reported (3 runs before, 9 runs after).

| Case             | Cells   | Before (5ad4954) | After | Speedup |
|------------------|--------:|-------:|------:|------:|
| stack_dram       | 129,320 | 21.748 | 1.877 | 11.6x |
| transient_long   |  40,000 | 14.909 | 2.144 |  7.0x |
| steady_4rm       |  80,800 |  3.234 | 0.488 |  6.6x |
| transient_solid  |  40,000 |  1.611 | 0.467 |  3.5x |
| transient_4rm    |  50,250 |  2.267 | 1.081 |  2.1x |
| nonuniform       |  17,428 |  0.481 | 0.244 |  2.0x |
| transient_2rm    |  20,000 |  0.418 | 0.250 |  1.7x |
| transient_pinfin |  20,000 |  0.321 | 0.201 |  1.6x |
| **Total**        |         |  44.99 |  6.75 |  6.7x |

The geometric mean of the speedups is 3.5x.

Machine:

- CPU: Intel Xeon @ 2.30 GHz (AVX-512, AMX), 4 vCPUs, one used
- Cache: 48 KiB L1d and 2 MiB L2 per core, 504 MiB L3 as reported by the VM
- Memory: 15 GiB
- Shared KVM virtual machine: the same binary varied between 3.6 and 6.2 s in
  one test, so small differences are not significant
- Ubuntu 24.04.5 LTS, Linux 6.18.44, GCC 13.3.0 (`-O3`), OpenBLAS 0.3.26
  (SkylakeX kernels), SuperLU_MT 4.0.0

The solver selects AVX-512, AVX2 or generic code at run time. Speedups on CPUs
without AVX-512 have not been measured.
