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

The emulator knows the outputs before it starts, and `sources/observer.c` only
simulates what they need:

- Uniform grids: the matrix of the grid is not assembled. Cosine transforms split
  the problem exactly in small independent ones, and the time steps are done on
  the transformed temperatures (`sources/modal_stepper.c`). Only the cells that
  are written to the outputs are transformed back.
- Non-uniform grids: if every slot is so long that it ends in the steady state,
  the time steps are skipped and the steady state is computed
  (`sources/equilibrium_solver.c`). This needs a proof, for the matrix that is
  being solved, that the rest of the transient is below 1e-15 of the initial
  one. If there is none, or there are outputs at every step, the next method is
  used.

Otherwise, and for the programs that use the library, all the temperatures are
computed as before. The solver is chosen from the matrix. If one does not apply,
or does not reach the required accuracy, the next one is used:

1. `sources/spectral_solver.c`, for uniform grids, with the same transforms.
2. `sources/direct_solver.c`, for any matrix (non-uniform grids).
3. SuperLU_MT, as in the previous versions.

The environment variable `TDICE_SOLVER` forces `spectral`, `multifrontal` or
`superlu`, always for all the temperatures. With `superlu` the output files are
identical, byte by byte, to the ones of 5ad4954.

## Reference results

Wall-clock time of the emulator, single thread, pinned to one CPU. Builds were
run alternately; the median is reported (3 runs before, 21 runs after).

| Case             | Cells   | Before (5ad4954), s | After, ms | Speedup |
|------------------|--------:|-------:|------:|-----:|
| stack_dram       | 129,320 | 23.913 |  15.3 | 1,561x |
| transient_long   |  40,000 | 16.600 |   8.5 | 1,946x |
| steady_4rm       |  80,800 |  3.049 |  34.5 | 88x |
| transient_4rm    |  50,250 |  2.368 |  69.1 | 34x |
| transient_solid  |  40,000 |  1.724 |   9.5 | 182x |
| nonuniform       |  17,428 |  0.536 |  45.4 | 12x |
| transient_2rm    |  20,000 |  0.487 |  11.5 | 42x |
| transient_pinfin |  20,000 |  0.338 |   9.0 | 37x |
| **Total**        |         |  49.02 |   203 | 242x |

With the fastest run of each case the total is 44.57 s before and 190 ms after
(235x). The total is dominated by the two slowest cases: the geometric mean of
the speedups is 115x, and the smallest one is 12x.

The time depends on the outputs. `transient_long` only has outputs at the end of
each slot: with outputs at every step it takes 17 ms. `nonuniform` has the
average of one floorplan element, and slots that reach the steady state.

## Accuracy

Largest difference in all the cells, in 1e-12 K, at all the steps (`nonuniform`:
after, at the end of the slots). The exact solution is the same discrete problem
solved in extended precision.

| Case             | Before vs after | Before vs exact | After vs exact |
|------------------|-----:|-----:|-----:|
| stack_dram       | 77.2 | 77.1 |  2.1 |
| transient_long   |  6.7 |  7.0 |  2.2 |
| steady_4rm       | 36.6 | 36.6 |  2.2 |
| transient_4rm    | 22.0 | 21.8 |  2.6 |
| transient_solid  | 12.2 | 11.9 |  2.9 |
| nonuniform       |  9.6 |  9.8 |  0.1 |
| transient_2rm    | 14.7 | 14.7 |  3.1 |
| transient_pinfin | 21.4 | 21.7 |  3.0 |

Results are not identical bit by bit: the difference is mostly the rounding error
of the previous version. It follows the temperature rise: with 200 steps instead of 10,
`stack_dram` reaches 1391 K and differs by 1.2e-9 K (before vs exact 1.15e-9 K,
after vs exact 1.3e-11 K).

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
