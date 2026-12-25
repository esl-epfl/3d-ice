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

## Solvers

The solver is chosen from the matrix. If one does not apply, or does not reach
the required accuracy, the next one is used:

1. `sources/spectral_solver.c`, for uniform grids. Cosine transforms split the
   system exactly in small independent ones, without a sparse factorization. If
   the layers are homogeneous (no channels) `emulate_slot` computes all the
   steps of a slot at once, with the same result as the single steps. The
   emulator does this if no output is requested at every step.
2. `sources/direct_solver.c`, for any matrix (non-uniform grids).
3. SuperLU_MT, as in the previous versions.

The environment variable `TDICE_SOLVER` forces `spectral`, `multifrontal` or
`superlu`. With `superlu` the output files are identical, byte by byte, to the
ones of 5ad4954.

## Reference results

Wall-clock seconds, single thread, pinned to one CPU. Builds were run
alternately; the minimum is reported (3 runs before, 21 runs after).

| Case             | Cells   | Before (5ad4954) | After | Speedup |
|------------------|--------:|-------:|-------:|-----:|
| stack_dram       | 129,320 | 27.526 | 0.0767 | 359x |
| transient_long   |  40,000 | 16.619 | 0.0339 | 490x |
| steady_4rm       |  80,800 |  3.396 | 0.0608 |  56x |
| transient_4rm    |  50,250 |  2.560 | 0.1687 |  15x |
| transient_solid  |  40,000 |  1.997 | 0.0499 |  40x |
| nonuniform       |  17,428 |  0.693 | 0.2536 | 2.7x |
| transient_2rm    |  20,000 |  0.511 | 0.0355 |  14x |
| transient_pinfin |  20,000 |  0.455 | 0.0348 |  13x |
| **Total**        |         |  53.76 |  0.714 |  75x |

The geometric mean of the speedups is 36x. The total is dominated by the two
slowest cases. In a previous session, with a less loaded machine, the total
before was 44.99 s (63x).

`transient_long` only has outputs at the end of each slot. With outputs at every
step it takes about 0.3 s.

## Accuracy

Largest difference in all the cells at all the steps, in 1e-12 K. The exact
solution is the same discrete problem solved in extended precision.

| Case             | Before vs after | Before vs exact | After vs exact |
|------------------|-----:|-----:|-----:|
| stack_dram       | 88.8 | 77.1 | 16.0 |
| transient_long   |  7.6 |  7.0 |  1.8 |
| steady_4rm       | 36.4 | 36.6 |  1.6 |
| transient_4rm    | 22.2 | 21.8 |  2.2 |
| transient_solid  | 12.4 | 11.9 |  1.8 |
| nonuniform       | 12.6 |  9.8 |  6.4 |
| transient_2rm    | 16.7 | 14.7 |  4.4 |
| transient_pinfin | 25.4 | 21.7 |  7.5 |

Results are not identical bit by bit. The difference follows the temperature
rise: with 200 steps instead of 10, `stack_dram` reaches 1391 K and differs by
1.2e-9 K (before vs exact 1.15e-9 K, after vs exact 4.3e-11 K).

Machine:

- CPU: Intel Xeon @ 2.30 GHz (AVX-512, AMX), 4 vCPUs, one used
- Cache: 48 KiB L1d and 2 MiB L2 per core, 504 MiB L3 as reported by the VM
- Memory: 15 GiB
- Shared KVM virtual machine: the same binary varied between 3.6 and 6.2 s in
  one test, so small differences are not significant
- Ubuntu 24.04.5 LTS, Linux 6.18.44, GCC 13.3.0 (`-O3`), OpenBLAS 0.3.26
  (SkylakeX kernels), SuperLU_MT 4.0.0

The solvers select AVX-512, AVX2 or generic code at run time. Speedups on CPUs
without AVX-512 have not been measured.
