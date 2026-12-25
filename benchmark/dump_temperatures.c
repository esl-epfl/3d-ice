/* Runs a simulation and writes the raw (double) temperatures of all the cells
 * after every step, to compare two builds beyond the 3 decimals printed.
 *
 *   dump_temperatures file.stk temperatures.bin
 */
#include <stdio.h>
#include <stdlib.h>
#include "stack_file_parser.h"
#include "thermal_data.h"
#include "output.h"
#include "analysis.h"

int main (int argc, char **argv)
{
    StackDescription_t stkd ; Analysis_t analysis ; Output_t output ; ThermalData_t tdata ;
    if (argc != 3) return EXIT_FAILURE ;
    stack_description_init (&stkd) ; analysis_init (&analysis) ; output_init (&output) ;
    if (parse_stack_description_file (argv [1], &stkd, &analysis, &output) != TDICE_SUCCESS) return EXIT_FAILURE ;
    thermal_data_init (&tdata) ;
    if (thermal_data_build (&tdata, &stkd.StackElements, stkd.Dimensions, &analysis, &stkd.Materials) != TDICE_SUCCESS)
        return EXIT_FAILURE ;
    FILE *file = fopen (argv [2], "wb") ;
    if (file == NULL) return EXIT_FAILURE ;
    SimResult_t r ;
    do
    {
        r = analysis.AnalysisType == TDICE_ANALYSIS_TYPE_STEADY
            ? emulate_steady (&tdata, stkd.Dimensions, &analysis)
            : emulate_step   (&tdata, stkd.Dimensions, &analysis) ;
        fwrite (tdata.Temperatures, sizeof (double), tdata.Size, file) ;
    } while (r == TDICE_STEP_DONE || r == TDICE_SLOT_DONE) ;
    fclose (file) ;
    thermal_data_destroy (&tdata) ; stack_description_destroy (&stkd) ; output_destroy (&output) ;
    return r == TDICE_END_OF_SIMULATION ? EXIT_SUCCESS : EXIT_FAILURE ;
}
