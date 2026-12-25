/******************************************************************************
 * This file is part of 3D-ICE, version 4.0 .                                 *
 *                                                                            *
 * 3D-ICE is free software: you can  redistribute it and/or  modify it  under *
 * the terms of the  GNU General  Public  License as  published by  the  Free *
 * Software  Foundation, either  version  3  of  the License,  or  any  later *
 * version.                                                                   *
 *                                                                            *
 * 3D-ICE is  distributed  in the hope  that it will  be useful, but  WITHOUT *
 * ANY  WARRANTY; without  even the  implied warranty  of MERCHANTABILITY  or *
 * FITNESS  FOR A PARTICULAR  PURPOSE. See the GNU General Public License for *
 * more details.                                                              *
 *                                                                            *
 * You should have  received a copy of  the GNU General  Public License along *
 * with 3D-ICE. If not, see <http://www.gnu.org/licenses/>.                   *
 *                                                                            *
 *                             Copyright (C) 2021                             *
 *   Embedded Systems Laboratory - Ecole Polytechnique Federale de Lausanne   *
 *                            All Rights Reserved.                            *
 *                                                                            *
 * Authors: Arvind Sridhar              Alessandro Vincenzi                   *
 *          Giseong Bak                 Martino Ruggiero                      *
 *          Thomas Brunschwiler         Eder Zulian                           *
 *          Federico Terraneo           Darong Huang                          *
 *          Kai Zhu                     Luis Costero                          *
 *          Marina Zapater              David Atienza                         *
 *                                                                            *
 * For any comment, suggestion or request  about 3D-ICE, please  register and *
 * write to the mailing list (see http://listes.epfl.ch/doc.cgi?liste=3d-ice) *
 * Any usage  of 3D-ICE  for research,  commercial or other  purposes must be *
 * properly acknowledged in the resulting products or publications.           *
 *                                                                            *
 * EPFL-STI-IEL-ESL                     Mail : 3d-ice@listes.epfl.ch          *
 * Batiment ELG, ELG 130                       (SUBSCRIPTION IS NECESSARY)    *
 * Station 11                                                                 *
 * 1015 Lausanne, Switzerland           Url  : http://esl.epfl.ch/3d-ice      *
 ******************************************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "observer.h"
#include "modal_stepper.h"
#include "spectral_internal.h"
#include "macros.h"

/* Tolerance to check that the cells of a layer have the same properties */

#define STRUCTURE_TOLERANCE 1e-11

struct Observer_t
{
    ModalStepper_t *Stepper ;

    CellIndex_t     Layers, Area ;      /* number of layers, cells in a layer */
    Temperature_t   Initial ;           /* temperature of all the cells       */

    /* Net heat of a cell before the first step due to the initial temperature:
     * [Layers][even / odd][side]. Side is the direction without transform */

    double         *Profile ;
    int             Side, AlongRows ;

    Source_t       *Previous ;          /* sources of the last slot */
    int             Started ;

    /* What is observed at every instant. The first StepProbes are the cells
     * observed at every step */

    int             Probes, StepProbes ;
    CellIndex_t   (*Cells) [3] ;
    char           *Wanted [3] ;        /* [Layers], for each instant */
    int             WantsLayers [3] ;

    int             Block ;             /* steps that are simulated at once */
    int             Left ;              /* steps already simulated, not given */
    double         *Observed ;          /* [Block x Probes] */
} ;

enum { FINAL, SLOT, STEP } ;

/******************************************************************************/

/* The matrix of a grid with a few rows and columns. All the coefficients of the
 * whole matrix appear in it, because they only depend on the layer and on the
 * position of the cell with respect to the borders and (columns) its parity. */

typedef struct
{
    Dimensions_t   Dimensions ;
    SystemMatrix_t Matrix ;
    double        *Rates ;      /* capacity / step time, 0 if steady */
    double        *Balance ;    /* rates - sum of the row of the matrix */

} Twin_t ;

static void destroy_twin (Twin_t *twin)
{
    free (twin->Matrix.ColumnPointers) ;
    free (twin->Matrix.RowIndices) ;
    free (twin->Matrix.Values) ;
    free (twin->Rates) ;
    free (twin->Balance) ;
}

static Error_t build_twin
    (Twin_t *twin, ThermalGrid_t *tgrid, Dimensions_t *dimensions, Analysis_t *analysis)
{
    Dimensions_t   *d = &twin->Dimensions ;
    SystemMatrix_t *m = &twin->Matrix ;

    memset (twin, 0, sizeof *twin) ;

    *d = *dimensions ;
    d->Grid.NRows    = (CellIndex_t) spectral_twin_size ((int) get_number_of_rows    (dimensions)) ;
    d->Grid.NColumns = (CellIndex_t) spectral_twin_size ((int) get_number_of_columns (dimensions)) ;
    d->Grid.NCells   = d->Grid.NLayers * d->Grid.NRows * d->Grid.NColumns ;

    size_t cells = d->Grid.NCells ;

    m->Size = (LUIndex_t) cells ;
    m->NNz  = (LUIndex_t) (7u * cells) ;

    m->ColumnPointers = (LUIndex_t *)           malloc (sizeof (LUIndex_t) * (cells + 1u)) ;
    m->RowIndices     = (LUIndex_t *)           malloc (sizeof (LUIndex_t) * 7u * cells) ;
    m->Values         = (SystemMatrixCoeff_t *) malloc (sizeof (SystemMatrixCoeff_t) * 7u * cells) ;
    twin->Rates       = (double *)              calloc (cells, sizeof (double)) ;
    twin->Balance     = (double *)              calloc (cells, sizeof (double)) ;
    long double *sum  = (long double *)         calloc (cells, sizeof (long double)) ;

    if (   !m->ColumnPointers || !m->RowIndices || !m->Values
        || !twin->Rates || !twin->Balance || !sum)
    {
        free (sum) ;
        return TDICE_FAILURE ;
    }

    fill_system_matrix (m, tgrid, analysis, d) ;

    for (size_t j = 0 ; j < cells ; j++)

        for (LUIndex_t e = m->ColumnPointers [j] ; e < m->ColumnPointers [j + 1] ; e++)

            sum [m->RowIndices [e]] += m->Values [e] ;

    CellIndex_t layer, row, column ;
    size_t i = 0 ;

    for (layer = 0u ; layer < d->Grid.NLayers ; layer++)

        for (row = 0u ; row < d->Grid.NRows ; row++)

            for (column = 0u ; column < d->Grid.NColumns ; column++, i++)
            {
                if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)

                    twin->Rates [i] = get_capacity (tgrid, d, layer, row, column) / analysis->StepTime ;

                twin->Balance [i] = (double) (twin->Rates [i] - sum [i]) ;
            }

    free (sum) ;
    return TDICE_SUCCESS ;
}

/******************************************************************************/

/* Reads which cells and which layers are used by the outputs */

static Error_t add_cell (Observer_t *o, CellIndex_t layer, CellIndex_t row, CellIndex_t column)
{
    for (int i = 0 ; i < o->Probes ; i++)

        if (o->Cells [i][0] == layer && o->Cells [i][1] == row && o->Cells [i][2] == column)

            return TDICE_SUCCESS ;

    CellIndex_t (*cells) [3] = realloc (o->Cells, sizeof (*cells) * (size_t) (o->Probes + 1)) ;

    if (cells == NULL)    return TDICE_FAILURE ;

    o->Cells = cells ;
    cells [o->Probes][0] = layer ;
    cells [o->Probes][1] = row ;
    cells [o->Probes][2] = column ;
    o->Probes++ ;

    return TDICE_SUCCESS ;
}

static Error_t read_outputs (Observer_t *o, InspectionPointList_t *list, int instant)
{
    InspectionPointListNode_t *node ;

    for (node  = inspection_point_list_begin (list) ;
         node != NULL ;
         node  = inspection_point_list_next (node))
    {
        InspectionPoint_t *point = inspection_point_list_data (node) ;

        switch (point->OType)
        {
            case TDICE_OUTPUT_TYPE_TCELL :

                if (add_cell (o, get_source_layer_offset (point->StackElement),
                              point->RowIndex, point->ColumnIndex) != TDICE_SUCCESS)

                    return TDICE_FAILURE ;

                break ;

            case TDICE_OUTPUT_TYPE_PMAP :

                break ;

            case TDICE_OUTPUT_TYPE_TFLP :
            case TDICE_OUTPUT_TYPE_TFLPEL :
            case TDICE_OUTPUT_TYPE_TMAP :
            case TDICE_OUTPUT_TYPE_TCOOLANT :
            {
                CellIndex_t layer = get_source_layer_offset (point->StackElement) ;

                if (layer >= o->Layers)    return TDICE_FAILURE ;

                o->Wanted [instant][layer] = 1 ;
                o->WantsLayers [instant]   = 1 ;

                break ;
            }

            default :

                memset (o->Wanted [instant], 1, o->Layers) ;
                o->WantsLayers [instant] = 1 ;
        }
    }

    return TDICE_SUCCESS ;
}

/******************************************************************************/

/* The properties that are constant in the direction of the transform: checks
 * them in the twin and stores them for the whole grid */

static Error_t fill_profiles
    (Observer_t *o, const SpectralSolver_t *s, const Twin_t *twin, double *rates)
{
    int layers = s->Layers, rows = (int) twin->Dimensions.Grid.NRows ;
    int columns = (int) twin->Dimensions.Grid.NColumns ;
    int nt = s->AlongRows ? rows : columns, ns = s->AlongRows ? columns : rows ;
    int components = s->NComponents ;

    o->Side      = s->NS ;
    o->AlongRows = s->AlongRows ;
    o->Profile   = (double *) calloc ((size_t) layers * 2u * (size_t) s->NS, sizeof (double)) ;

    if (o->Profile == NULL)    return TDICE_FAILURE ;

#define CELL(l,t,j) \
    (((size_t) (l) * rows + (s->AlongRows ? (t) : (j))) * columns + (s->AlongRows ? (j) : (t)))

    for (int l = 0 ; l < layers ; l++)

        for (int j = 0 ; j < ns ; j++)
        {
            for (int t = 0 ; t < nt ; t++)
            {
                /* The first and the last wall of a 4RM grid are half a wall */

                double weight = components == 2 && (t == 0 || t == nt - 1) ? 0.5 : 1.0 ;
                int    odd    = components == 2 ? t % 2 : 0 ;

                size_t cell = CELL (l, t, j), inner = CELL (l, 2 + odd, j) ;
                double rate = twin->Rates [CELL (l, 2 + odd, 2)] ;
                double limit = STRUCTURE_TOLERANCE * fabs (s->Model.Diagonal [2 * s->NBlock + odd * layers + l]) ;

                if (   fabs (twin->Rates   [cell] - weight * rate) > limit
                    || fabs (twin->Balance [cell] - weight * twin->Balance [inner]) > limit)

                    return TDICE_FAILURE ;

                rates [odd * layers + l] = rate ;
            }

            for (int odd = 0 ; odd < components ; odd++)
            {
                double value = twin->Balance [CELL (l, 2 + odd, j)] * o->Initial ;
                double *profile = o->Profile + ((size_t) l * 2u + (size_t) odd) * (size_t) s->NS ;

                /* the first two, the last two, and all the others */

                if (j < 2)              profile [j] = value ;
                else if (j >= ns - 2)   profile [s->NS - ns + j] = value ;
                else if (j < 4)         for (int i = j ; i < s->NS - 2 ; i += 2) profile [i] = value ;
            }
        }
#undef CELL

    return TDICE_SUCCESS ;
}

/******************************************************************************/

void observer_destroy (Observer_t *o)
{
    if (o == NULL)    return ;

    modal_stepper_destroy (o->Stepper) ;

    for (int i = 0 ; i < 3 ; i++)    free (o->Wanted [i]) ;

    free (o->Profile) ;
    free (o->Previous) ;
    free (o->Cells) ;
    free (o->Observed) ;
    free (o) ;
}

/******************************************************************************/

static Error_t build
(
    Observer_t         *o,
    ThermalData_t      *tdata,
    Dimensions_t       *dimensions,
    Analysis_t         *analysis,
    Output_t           *output
)
{
    int transient = analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT ;

    o->Layers  = get_number_of_layers (dimensions) ;
    o->Area    = get_layer_area       (dimensions) ;
    o->Initial = analysis->InitialTemperature ;

    /* Outputs. The cells observed at every step come first */

    for (int i = 0 ; i < 3 ; i++)

        if ((o->Wanted [i] = (char *) calloc (o->Layers, 1u)) == NULL)    return TDICE_FAILURE ;

    if (read_outputs (o, &output->InspectionPointListStep,  STEP)  != TDICE_SUCCESS)    return TDICE_FAILURE ;

    o->StepProbes = o->Probes ;

    if (   read_outputs (o, &output->InspectionPointListSlot,  SLOT)  != TDICE_SUCCESS
        || read_outputs (o, &output->InspectionPointListFinal, FINAL) != TDICE_SUCCESS)

        return TDICE_FAILURE ;

    /* The power maps are not temperatures, but they are printed at every step */

    int steps = inspection_point_list_begin (&output->InspectionPointListStep) != NULL ;

    o->Block    = transient && !o->WantsLayers [STEP] ? (int) analysis->SlotLength : 1 ;
    o->Observed = steps ? (double *) malloc (sizeof (double) * (size_t) o->Block * (size_t) (o->Probes + 1)) : NULL ;
    o->Previous = (Source_t *) calloc ((size_t) o->Layers * o->Area, sizeof (Source_t)) ;

    if ((steps && o->Observed == NULL) || o->Previous == NULL)    return TDICE_FAILURE ;

    /* Model */

    Twin_t twin ;
    double rates [MAX_BLOCK] ;
    SpectralSolver_t *solver = NULL ;

    Error_t result = build_twin (&twin, &tdata->ThermalGrid, dimensions, analysis) ;

    if (result == TDICE_SUCCESS)

        solver = spectral_model_create

            (o->Layers, get_number_of_rows (dimensions), get_number_of_columns (dimensions),
             twin.Dimensions.Grid.NRows, twin.Dimensions.Grid.NColumns,
             twin.Matrix.ColumnPointers, twin.Matrix.RowIndices, twin.Matrix.Values,
             transient ? 200 : 1) ;

    if (solver == NULL || fill_profiles (o, solver, &twin, rates) != TDICE_SUCCESS)
    {
        spectral_solver_destroy (solver) ;
        destroy_twin (&twin) ;
        return TDICE_FAILURE ;
    }

    destroy_twin (&twin) ;

    o->Stepper = modal_stepper_create

        (solver, transient ? rates : NULL, fmax (fabs (o->Initial), 1.0),
         o->Probes, (const CellIndex_t (*) [3]) o->Cells) ;

    return o->Stepper != NULL ? TDICE_SUCCESS : TDICE_FAILURE ;
}

Observer_t *observer_create
(
    ThermalData_t      *tdata,
    StackElementList_t *list,
    Dimensions_t       *dimensions,
    Analysis_t         *analysis,
    Output_t           *output
)
{
    struct timespec start, end ;
    clock_gettime (CLOCK_MONOTONIC, &start) ;

    if (dimensions->NonUniform == 1 || getenv ("TDICE_SOLVER") != NULL)    return NULL ;

    if (   get_number_of_rows (dimensions) < 4u || get_number_of_columns (dimensions) < 4u
        || (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT && analysis->CurrentTime != 0u))

        return NULL ;

    if (thermal_data_prepare (tdata, list, dimensions, analysis) != TDICE_SUCCESS)
    {
        thermal_data_init (tdata) ;
        return NULL ;
    }

    Observer_t *o = NULL ;

    /* The properties of the cells must only depend on the layer */

    HeatSink_t *sink = tdata->ThermalGrid.TopHeatSink ;
    int uniform = sink == NULL || sink->SinkModel != TDICE_HEATSINK_TOP_PLUGGABLE ;

    for (CellIndex_t i = 0u ; i < tdata->ThermalGrid.NLayers ; i++)

        if (material_element_list_begin (&tdata->ThermalGrid.LayersProfile [i].MaterialLayout) != NULL)

            uniform = 0 ;

    if (uniform)    o = (Observer_t *) calloc (1u, sizeof (Observer_t)) ;

    if (o != NULL && build (o, tdata, dimensions, analysis, output) != TDICE_SUCCESS)
    {
        observer_destroy (o) ;
        o = NULL ;
    }

    if (o == NULL)
    {
        thermal_data_destroy (tdata) ;
        return NULL ;
    }

    clock_gettime (CLOCK_MONOTONIC, &end) ;
    fprintf (stdout, "\nPreparing the simulation of the outputs took %.5f sec\n",
        (end.tv_sec - start.tv_sec) + (end.tv_nsec - start.tv_nsec) / 1e9) ;

    return o ;
}

/******************************************************************************/

/* Gives to the stepper the difference between the sources of this slot and the
 * ones of the previous one */

static Error_t update_forces (Observer_t *o, const Source_t *sources)
{
    double *field = (double *) malloc (sizeof (double) * o->Area) ;

    if (field == NULL)    return TDICE_FAILURE ;

    for (CellIndex_t layer = 0u ; layer < o->Layers ; layer++)
    {
        const Source_t *now    = sources     + (size_t) layer * o->Area ;
        Source_t       *before = o->Previous + (size_t) layer * o->Area ;

        const double *even = o->Profile + (size_t) layer * 2u * (size_t) o->Side ;
        const double *odd  = even + o->Side ;

        if (memcmp (now, before, sizeof (Source_t) * o->Area) != 0)
        {
            for (CellIndex_t i = 0u ; i < o->Area ; i++)    field [i] = now [i] - before [i] ;

            memcpy (before, now, sizeof (Source_t) * o->Area) ;

            modal_stepper_add_sources (o->Stepper, layer, field) ;
        }

        /* Before the first step: heat exchanged at the initial temperature */

        if (!o->Started)
        {
            modal_stepper_add_profile (o->Stepper, layer, 0, even) ;
            modal_stepper_add_profile (o->Stepper, layer, 1, odd) ;
        }
    }

    o->Started = 1 ;

    free (field) ;
    return TDICE_SUCCESS ;
}

static void store_cells (Observer_t *o, Temperature_t *temperatures, const double *observed, int probes)
{
    CellIndex_t columns = o->AlongRows ? (CellIndex_t) o->Side : o->Area / (CellIndex_t) o->Side ;

    for (int i = 0 ; i < probes ; i++)

        temperatures [  (size_t) o->Cells [i][0] * o->Area
                      + (size_t) o->Cells [i][1] * columns + o->Cells [i][2]] = o->Initial + observed [i] ;
}

/* Temperatures of the cells and layers observed only at some instants */

static Error_t store_state (Observer_t *o, Temperature_t *temperatures, int instant)
{
    for (CellIndex_t layer = 0u ; layer < o->Layers ; layer++)
    {
        if (!o->Wanted [instant][layer])    continue ;

        Temperature_t *field = temperatures + (size_t) layer * o->Area ;

        for (CellIndex_t i = 0u ; i < o->Area ; i++)    field [i] = o->Initial ;

        modal_stepper_get_layer (o->Stepper, layer, field) ;
    }

    if (instant != STEP && o->Probes > 0)
    {
        double observed [o->Probes] ;

        modal_stepper_observe (o->Stepper, observed) ;
        store_cells (o, temperatures, observed, o->Probes) ;

        for (int i = 0 ; i < o->Probes ; i++)

            if (!isfinite (observed [i]))    return TDICE_FAILURE ;
    }

    return TDICE_SUCCESS ;
}

/******************************************************************************/

SimResult_t observer_advance
(
    Observer_t    *o,
    ThermalData_t *tdata,
    Dimensions_t  *dimensions,
    Analysis_t    *analysis
)
{
    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_STEADY)
    {
        if (update_source_vector (&tdata->PowerGrid, dimensions) == TDICE_FAILURE)
        {
            fprintf (stderr,

                "Warning: no power trace given for steady state simulation\n") ;

            return TDICE_END_OF_SIMULATION ;
        }

        if (   update_forces (o, tdata->PowerGrid.Sources) == TDICE_SUCCESS
            && modal_stepper_settle (o->Stepper) == TDICE_SUCCESS
            && store_state (o, tdata->Temperatures, FINAL) == TDICE_SUCCESS)

            return TDICE_END_OF_SIMULATION ;

        /* Not accurate enough: solve the whole system */

        if (thermal_data_factorize (tdata, dimensions, analysis) != TDICE_SUCCESS)

            return TDICE_SOLVER_ERROR ;

        return solve_steady_state (tdata, dimensions) ;
    }

    if (o->Left == 0)
    {
        if (slot_completed (analysis) == true)
        {
            if (update_source_vector (&tdata->PowerGrid, dimensions) == TDICE_FAILURE)

                return store_state (o, tdata->Temperatures, FINAL) == TDICE_SUCCESS

                       ? TDICE_END_OF_SIMULATION : TDICE_SOLVER_ERROR ;

            if (update_forces (o, tdata->PowerGrid.Sources) != TDICE_SUCCESS)    return TDICE_SOLVER_ERROR ;
        }

        if (modal_stepper_advance (o->Stepper, o->Block, o->Observed) != TDICE_SUCCESS)

            return TDICE_SOLVER_ERROR ;

        o->Left = o->Block ;
    }

    if (o->Observed != NULL)
    {
        /* One step at a time */

        store_cells (o, tdata->Temperatures, o->Observed + (size_t) (o->Block - o->Left) * o->Probes, o->StepProbes) ;

        if (store_state (o, tdata->Temperatures, STEP) != TDICE_SUCCESS)    return TDICE_SOLVER_ERROR ;

        o->Left-- ;
        increase_by_step_time (analysis) ;

        if (slot_completed (analysis) == false)    return TDICE_STEP_DONE ;
    }
    else
    {
        o->Left = 0 ;
        analysis->CurrentTime += analysis->SlotLength ;
    }

    return store_state (o, tdata->Temperatures, SLOT) == TDICE_SUCCESS

           ? TDICE_SLOT_DONE : TDICE_SOLVER_ERROR ;
}

