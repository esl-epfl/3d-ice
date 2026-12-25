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

#include <stdlib.h> // For the memory functions malloc/free
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "system_matrix.h"
#include "macros.h"

/******************************************************************************/

void system_matrix_init (SystemMatrix_t* sysmatrix)
{
    sysmatrix->ColumnPointers = NULL ;
    sysmatrix->RowIndices     = NULL;
    sysmatrix->Values         = NULL ;
    sysmatrix->Size           = (LUIndex_t) 0 ;
    sysmatrix->NNz            = (LUIndex_t) 0 ;

    sysmatrix->SLUMatrix_A.Store          = NULL ;
    sysmatrix->SLUMatrix_A_Permuted.Store = NULL ;
    sysmatrix->SLUMatrix_L.Store          = NULL ;
    sysmatrix->SLUMatrix_U.Store          = NULL ;

    sysmatrix->SLU_Info = 0 ;

    sysmatrix->Coordinates = NULL ;
    sysmatrix->Solver      = NULL ;
    sysmatrix->ExpectedSolutions = 1 ;

    sysmatrix->Spectral    = NULL ;
    sysmatrix->Propagator  = NULL ;
    sysmatrix->PropagatorSteps = 0u ;
    sysmatrix->GridLayers  = 0u ;
    sysmatrix->GridRows    = 0u ;
    sysmatrix->GridColumns = 0u ;

    sysmatrix->SLU_MT_Gstat.panel_histo = NULL ;
    sysmatrix->SLU_MT_Gstat.utime       = NULL ;
    sysmatrix->SLU_MT_Gstat.ops         = NULL ;
    sysmatrix->SLU_MT_Gstat.procstat    = NULL ;
    sysmatrix->SLU_MT_Gstat.panstat     = NULL ;
    sysmatrix->SLU_MT_Gstat.num_panels  = 0 ;
    sysmatrix->SLU_MT_Gstat.dom_flopcnt = 0.0f ;
    sysmatrix->SLU_MT_Gstat.flops_last_P_panels = 0.0f ;
    sysmatrix->SLU_MT_Gstat.stat_relax  = NULL ;
    sysmatrix->SLU_MT_Gstat.stat_col    = NULL ;
    sysmatrix->SLU_MT_Gstat.stat_snode  = NULL ;
    sysmatrix->SLU_MT_Gstat.panhows     = NULL ;
    sysmatrix->SLU_MT_Gstat.cp_panel    = NULL ;
    sysmatrix->SLU_MT_Gstat.desc_eft    = NULL ;
    sysmatrix->SLU_MT_Gstat.cp_firstkid = NULL ;
    sysmatrix->SLU_MT_Gstat.cp_nextkid  = NULL ;
    sysmatrix->SLU_MT_Gstat.height      = NULL ;
    sysmatrix->SLU_MT_Gstat.flops_by_height = NULL ;


    sysmatrix->SLU_Options.nprocs          = 0 ;
    sysmatrix->SLU_Options.fact            = DOFACT ;
    sysmatrix->SLU_Options.trans           = NOTRANS ;
    sysmatrix->SLU_Options.refact          = NO ;
    sysmatrix->SLU_Options.panel_size      = sp_ienv(1);
    sysmatrix->SLU_Options.relax           = sp_ienv(2);
    sysmatrix->SLU_Options.diag_pivot_thresh = 0.001 ;
    sysmatrix->SLU_Options.drop_tol        = 0.0 ;
    sysmatrix->SLU_Options.ColPerm         = MMD_AT_PLUS_A ;
    sysmatrix->SLU_Options.usepr           = NO ;
    sysmatrix->SLU_Options.SymmetricMode   = YES ;
    sysmatrix->SLU_Options.PrintStat       = NO ;

    sysmatrix->SLU_Options.perm_c          = NULL ;
    sysmatrix->SLU_Options.perm_r          = NULL ;
    sysmatrix->SLU_Options.work            = NULL ;
    sysmatrix->SLU_Options.lwork           = 0 ;
    sysmatrix->SLU_Options.etree           = NULL ;
    sysmatrix->SLU_Options.colcnt_h        = NULL ;
    sysmatrix->SLU_Options.part_super_h    = NULL ;

}

/******************************************************************************/

Error_t system_matrix_build
(
    SystemMatrix_t *sysmatrix,
    CellIndex_t     size,
    CellIndex_t     nnz, 
    CellIndex_t     threads
)
{
    sysmatrix->Size = size ;
    sysmatrix->NNz  = nnz ;

    sysmatrix->RowIndices = (LUIndex_t *) malloc (sizeof(LUIndex_t) * nnz) ;

    if (sysmatrix->RowIndices == NULL)
        return TDICE_FAILURE ;

    sysmatrix->ColumnPointers = (LUIndex_t *) malloc (sizeof(LUIndex_t) * (size + 1)) ;

    if (sysmatrix->ColumnPointers == NULL)
    {
        free (sysmatrix->RowIndices) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Values = (SystemMatrixCoeff_t *) malloc (sizeof(SystemMatrixCoeff_t) * nnz) ;

    if (sysmatrix->Values == NULL)
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        return TDICE_FAILURE ;
    }

    dCreate_CompCol_Matrix

        (&sysmatrix->SLUMatrix_A, sysmatrix->Size, sysmatrix->Size, sysmatrix->NNz,
          sysmatrix->Values, (int_t*) sysmatrix->RowIndices, (int_t*) sysmatrix->ColumnPointers,
         SLU_NC, SLU_D, SLU_GE) ;

    /* Alloc SLU permutation matrices and elimination tree */

    sysmatrix->SLU_Options.perm_r = (int_t *) malloc (sizeof(int_t) * sysmatrix->Size) ;
    if (sysmatrix->SLU_Options.perm_r == NULL )
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;

        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->SLU_Options.perm_c = (int_t *) malloc(sizeof(int_t) * sysmatrix->Size) ;
    if (sysmatrix->SLU_Options.perm_c == NULL )
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;

        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;

        free (sysmatrix->SLU_Options.perm_r) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->SLU_Options.etree = (int_t *) malloc (sizeof(int_t) * sysmatrix->Size) ;
    if (sysmatrix->SLU_Options.etree == NULL)
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;

        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;

        free (sysmatrix->SLU_Options.perm_r) ;
        free (sysmatrix->SLU_Options.perm_c) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->SLU_Options.colcnt_h = (int_t *) malloc (sizeof(int_t) * sysmatrix->Size) ;
    if (sysmatrix->SLU_Options.colcnt_h == NULL)
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;

        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;

        free (sysmatrix->SLU_Options.perm_r) ;
        free (sysmatrix->SLU_Options.perm_c) ;
        free (sysmatrix->SLU_Options.etree) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->SLU_Options.part_super_h = (int_t *) malloc (sizeof(int_t) * sysmatrix->Size) ;
    if (sysmatrix->SLU_Options.part_super_h == NULL)
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;

        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;

        free (sysmatrix->SLU_Options.perm_r) ;
        free (sysmatrix->SLU_Options.perm_c) ;
        free (sysmatrix->SLU_Options.etree) ;
        free (sysmatrix->SLU_Options.colcnt_h) ;
        return TDICE_FAILURE ;
    }

    // Initiate Gstat_t
    StatAlloc(sysmatrix->Size, threads, sysmatrix->SLU_Options.panel_size, sysmatrix->SLU_Options.relax, &sysmatrix->SLU_MT_Gstat) ;
    StatInit (sysmatrix->Size, threads, &sysmatrix->SLU_MT_Gstat) ;

    sysmatrix->SLU_Options.nprocs = threads ;

    // Allocate memory for L and U supermatrix
    if (allocate_U_Matrix(sysmatrix) != TDICE_SUCCESS)
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;
        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;
        free (sysmatrix->SLU_Options.perm_r) ;
        free (sysmatrix->SLU_Options.perm_c) ;
        free (sysmatrix->SLU_Options.etree) ;
        free (sysmatrix->SLU_Options.colcnt_h) ;
        free (sysmatrix->SLU_Options.part_super_h) ;
        StatFree(&sysmatrix->SLU_MT_Gstat) ;
        return TDICE_FAILURE ;
    }

    if (allocate_L_Matrix(sysmatrix) != TDICE_SUCCESS)
    {
        free (sysmatrix->ColumnPointers) ;
        free (sysmatrix->RowIndices) ;
        free (sysmatrix->Values) ;
        Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;
        free (sysmatrix->SLU_Options.perm_r) ;
        free (sysmatrix->SLU_Options.perm_c) ;
        free (sysmatrix->SLU_Options.etree) ;
        free (sysmatrix->SLU_Options.colcnt_h) ;
        free (sysmatrix->SLU_Options.part_super_h) ;
        StatFree(&sysmatrix->SLU_MT_Gstat) ;

        Destroy_CompCol_NCP   (&sysmatrix->SLUMatrix_U) ;
        return TDICE_FAILURE ;
    }
    return TDICE_SUCCESS ;
}

/******************************************************************************/

Error_t allocate_L_Matrix (SystemMatrix_t *sysmatrix)
{
    LUIndex_t n = sysmatrix->Size ;
    LUIndex_t nnzL ;           // Estimate number of nonzeros in L
    if (sp_ienv(6) < 0)
    {
        nnzL = (-sp_ienv(6)) * sysmatrix->NNz ;         // sp_ienv(6) is a growth factor
    }
    else
    {
        nnzL = sp_ienv(6) ;
    }
    LUIndex_t super = sp_ienv(3) ;

    sysmatrix->Nzval_L = (double*)malloc(nnzL * sizeof(double)) ;
    if (sysmatrix->Nzval_L == NULL)
    {
        return TDICE_FAILURE ;
    }

    sysmatrix->Nzval_colbeg = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Nzval_colbeg == NULL)
    {
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Nzval_colend = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Nzval_colend == NULL)
    {
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Rowind_L = (int_t*)malloc(nnzL * sizeof(int_t)) ;
    if (sysmatrix->Rowind_L == NULL)
    {
        free(sysmatrix->Nzval_colend) ;
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Rowind_colbeg = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Rowind_colbeg == NULL)
    {
        free(sysmatrix->Rowind_L) ;
        free(sysmatrix->Nzval_colend) ;
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Rowind_colend = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Rowind_colend == NULL)
    {
        free(sysmatrix->Rowind_colbeg) ;
        free(sysmatrix->Rowind_L) ;
        free(sysmatrix->Nzval_colend) ;
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Col_to_sup = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Col_to_sup == NULL)
    {
        free(sysmatrix->Rowind_colend) ;
        free(sysmatrix->Rowind_colbeg) ;
        free(sysmatrix->Rowind_L) ;
        free(sysmatrix->Nzval_colend) ;
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }
    sysmatrix->Col_to_sup[n] = super ;

    sysmatrix->Sup_to_colbeg = (int_t*)malloc((super + 1) * sizeof(int_t)) ;
    if (sysmatrix->Sup_to_colbeg == NULL)
    {
        free(sysmatrix->Col_to_sup) ;
        free(sysmatrix->Rowind_colend) ;
        free(sysmatrix->Rowind_colbeg) ;
        free(sysmatrix->Rowind_L) ;
        free(sysmatrix->Nzval_colend) ;
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Sup_to_colend = (int_t*)malloc((super + 1) * sizeof(int_t)) ;
    if (sysmatrix->Sup_to_colend == NULL)
    {
        free(sysmatrix->Sup_to_colbeg) ;
        free(sysmatrix->Col_to_sup) ;
        free(sysmatrix->Rowind_colend) ;
        free(sysmatrix->Rowind_colbeg) ;
        free(sysmatrix->Rowind_L) ;
        free(sysmatrix->Nzval_colend) ;
        free(sysmatrix->Nzval_colbeg) ;
        free(sysmatrix->Nzval_L) ;
        return TDICE_FAILURE ;
    }
    // Allocate the L matrix (SuperMatrix)
    dCreate_SuperNode_Permuted(&sysmatrix->SLUMatrix_L, n, n, nnzL,
                                sysmatrix->Nzval_L, (int_t*)sysmatrix->Nzval_colbeg, (int_t*)sysmatrix->Nzval_colend,
                                (int_t*)sysmatrix->Rowind_L, (int_t*)sysmatrix->Rowind_colbeg, (int_t*)sysmatrix->Rowind_colend,
                                (int_t*)sysmatrix->Col_to_sup, (int_t*)sysmatrix->Sup_to_colbeg, (int_t*)sysmatrix->Sup_to_colend,
                                SLU_SCP, SLU_D, SLU_TRLU) ;
    return TDICE_SUCCESS ;

}

/******************************************************************************/

Error_t allocate_U_Matrix (SystemMatrix_t *sysmatrix)
{
    LUIndex_t n = sysmatrix->Size ;
    LUIndex_t nnzU ;              // Estimate number of nonzeros in U
    if (sp_ienv(7) < 0)
    {
        nnzU = (-sp_ienv(7)) * sysmatrix->NNz ;    // sp_ienv(7) is a growth factor
    }
    else
    {
        nnzU = sp_ienv(7) ;
    }
         
    sysmatrix->Nzval_U = (double*)malloc(nnzU * sizeof(double)) ;
    if (sysmatrix->Nzval_U == NULL)
    {
        return TDICE_FAILURE ;
    }

    sysmatrix->Colbeg = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Colbeg == NULL)
    {
        free(sysmatrix->Nzval_U) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Colend = (int_t*)malloc((n + 1) * sizeof(int_t)) ;
    if (sysmatrix->Colend == NULL)
    {
        free(sysmatrix->Colbeg) ;
        free(sysmatrix->Nzval_U) ;
        return TDICE_FAILURE ;
    }

    sysmatrix->Rowind_U = (int_t*)malloc(nnzU * sizeof(int_t)) ;
    if (sysmatrix->Rowind_U == NULL)
    {
        free(sysmatrix->Colend) ;
        free(sysmatrix->Colbeg) ;
        free(sysmatrix->Nzval_U) ;
        return TDICE_FAILURE ;
    }

    // Allocate the U matrix (SuperMatrix)
    dCreate_CompCol_Permuted(&sysmatrix->SLUMatrix_U, n, n, nnzU, sysmatrix->Nzval_U,
                              (int_t*)sysmatrix->Rowind_U, (int_t*)sysmatrix->Colbeg, (int_t*)sysmatrix->Colend,
                              SLU_NCP, SLU_D, SLU_TRU);
    return TDICE_SUCCESS ;
}

/******************************************************************************/

void fill_system_matrix_coordinates
(
    SystemMatrix_t *sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Dimensions_t   *dimensions
)
{
    double (*xyz) [3] = malloc (sizeof (*xyz) * (size_t) sysmatrix->Size) ;

    free (sysmatrix->Coordinates) ;
    sysmatrix->Coordinates = xyz ;

    if (xyz == NULL)    return ;    // not an error, SuperLU will be used

    CellIndex_t size  = (CellIndex_t) sysmatrix->Size ;
    CellIndex_t index = 0 ;

    if (dimensions->NonUniform == 1)
    {
        for ( ; index < size && index < dimensions->Cell_list.Size ; index++)
        {
            Non_uniform_cell_t *cell = &dimensions->Cell_pointer [index]->Data ;

            xyz [index][0] = cell->left_x + cell->length / 2.0 ;
            xyz [index][1] = cell->left_y + cell->width  / 2.0 ;
            xyz [index][2] = cell->layer_info ;
        }
    }
    else
    {
        CellIndex_t rows    = get_number_of_rows    (dimensions) ;
        CellIndex_t columns = get_number_of_columns (dimensions) ;
        CellIndex_t cells   = get_number_of_layers  (dimensions) * rows * columns ;

        for ( ; index < size && index < cells ; index++)
        {
            xyz [index][0] = index % columns ;
            xyz [index][1] = (index / columns) % rows ;
            xyz [index][2] = index / columns / rows ;
        }

        if (cells == size)
        {
            sysmatrix->GridLayers  = get_number_of_layers (dimensions) ;
            sysmatrix->GridRows    = rows ;
            sysmatrix->GridColumns = columns ;
        }

        HeatSink_t *sink = thermal_grid->TopHeatSink ;

        if (sink != NULL && sink->SinkModel == TDICE_HEATSINK_TOP_PLUGGABLE)

            for ( ; index < size ; index++)
            {
                CellIndex_t spreader = index - cells ;

                xyz [index][0] = (double) (spreader % sink->NColumns) - sink->NumColumnsBorder ;
                xyz [index][1] = (double) (spreader / sink->NColumns) - sink->NumRowsBorder ;
                xyz [index][2] = get_number_of_layers (dimensions) ;
            }
    }

    for ( ; index < size ; index++)

        xyz [index][0] = xyz [index][1] = xyz [index][2] = 0.0 ;
}

/******************************************************************************/

static Error_t superlu_factorization (SystemMatrix_t *sysmatrix)
{
    if (sysmatrix->SLU_Options.fact == DOFACT)
    {
        get_perm_c

            (sysmatrix->SLU_Options.ColPerm, &sysmatrix->SLUMatrix_A,
            sysmatrix->SLU_Options.perm_c) ;

        sp_colorder

            (&sysmatrix->SLUMatrix_A, sysmatrix->SLU_Options.perm_c, &sysmatrix->SLU_Options,
            &sysmatrix->SLUMatrix_A_Permuted) ;
    }
    else if (sysmatrix->SLU_Options.fact == FACTORED)
    {
        //nothing to do
    }
    else
    {
        fprintf (stderr, "ERROR: wrong factorization status %d\n",
            sysmatrix->SLU_Options.fact) ;

        return TDICE_FAILURE ;
    }

    pdgstrf

        (&sysmatrix->SLU_Options, &sysmatrix->SLUMatrix_A_Permuted,
         sysmatrix->SLU_Options.perm_r, &sysmatrix->SLUMatrix_L, &sysmatrix->SLUMatrix_U,
         &sysmatrix->SLU_MT_Gstat, &sysmatrix->SLU_Info) ;

    if (sysmatrix->SLU_Info == 0)
    {
        sysmatrix->SLU_Options.fact = FACTORED ;

        return TDICE_SUCCESS ;
    }
    else
    {
        fprintf (stderr, "SuperLu factorization error %ld\n", sysmatrix->SLU_Info) ;

        return TDICE_FAILURE ;
    }
}

/******************************************************************************/

static const LUIndex_t *minimum_degree_order (void *context)
{
    SystemMatrix_t *sysmatrix = (SystemMatrix_t *) context ;

    get_perm_c

        (sysmatrix->SLU_Options.ColPerm, &sysmatrix->SLUMatrix_A,
         sysmatrix->SLU_Options.perm_c) ;

    return sysmatrix->SLU_Options.perm_c ;
}

/******************************************************************************/

static Error_t general_factorization (SystemMatrix_t *sysmatrix, const char *solver)
{
    // Once SuperLU has been used (fact is FACTORED) there is no way back

    if (   sysmatrix->Coordinates != NULL
        && sysmatrix->SLU_Options.fact == DOFACT
        && (solver == NULL || strcmp (solver, "superlu") != 0))
    {
        if (sysmatrix->Solver == NULL)

            sysmatrix->Solver = direct_solver_create

                (sysmatrix->Size, sysmatrix->ColumnPointers, sysmatrix->RowIndices,
                 (const double (*)[3]) sysmatrix->Coordinates,
                 minimum_degree_order, sysmatrix, sysmatrix->ExpectedSolutions) ;

        if (   sysmatrix->Solver != NULL
            && direct_solver_factorize (sysmatrix->Solver, sysmatrix->Values) == TDICE_SUCCESS)

            return TDICE_SUCCESS ;

        direct_solver_destroy (sysmatrix->Solver) ;
        sysmatrix->Solver = NULL ;
    }

    return superlu_factorization (sysmatrix) ;
}

/******************************************************************************/

Error_t do_factorization (SystemMatrix_t *sysmatrix)
{
    const char *solver = getenv ("TDICE_SOLVER") ;

    spectral_solver_destroy (sysmatrix->Spectral) ;
    spectral_solver_destroy (sysmatrix->Propagator) ;
    sysmatrix->Spectral        = NULL ;
    sysmatrix->Propagator      = NULL ;
    sysmatrix->PropagatorSteps = 0u ;

    if (   sysmatrix->GridLayers > 0u
        && sysmatrix->SLU_Options.fact == DOFACT
        && (solver == NULL || strcmp (solver, "spectral") == 0))
    {
        sysmatrix->Spectral = spectral_solver_create

            (sysmatrix->GridLayers, sysmatrix->GridRows, sysmatrix->GridColumns,
             sysmatrix->ColumnPointers, sysmatrix->RowIndices, sysmatrix->Values,
             sysmatrix->ExpectedSolutions) ;

        if (sysmatrix->Spectral != NULL)    return TDICE_SUCCESS ;
    }

    return general_factorization (sysmatrix, solver) ;
}

/******************************************************************************/

Error_t advance_slot
(
    SystemMatrix_t *sysmatrix,
    const double   *sources,
    const double   *rates,
    double         *temperatures,
    Quantity_t      steps
)
{
    if (sysmatrix->Spectral == NULL)    return TDICE_FAILURE ;

    if (sysmatrix->PropagatorSteps != steps)
    {
        spectral_solver_destroy (sysmatrix->Propagator) ;

        sysmatrix->Propagator = spectral_propagator_create

            (sysmatrix->GridLayers, sysmatrix->GridRows, sysmatrix->GridColumns,
             sysmatrix->ColumnPointers, sysmatrix->RowIndices, sysmatrix->Values,
             rates, (int) steps) ;

        sysmatrix->PropagatorSteps = steps ;
    }

    if (sysmatrix->Propagator == NULL)    return TDICE_FAILURE ;

    return spectral_propagator_advance

        (sysmatrix->Propagator, sources, rates, temperatures) ;
}

/******************************************************************************/

void system_matrix_destroy (SystemMatrix_t *sysmatrix)
{
    free (sysmatrix->Coordinates) ;
    direct_solver_destroy (sysmatrix->Solver) ;
    spectral_solver_destroy (sysmatrix->Spectral) ;
    spectral_solver_destroy (sysmatrix->Propagator) ;

    free (sysmatrix->ColumnPointers) ;
    free (sysmatrix->RowIndices) ;
    free (sysmatrix->Values) ;

    // free L matrix
    free (sysmatrix->Nzval_L) ;
    free (sysmatrix->Nzval_colbeg) ;
    free (sysmatrix->Nzval_colend) ;
    free (sysmatrix->Rowind_L) ;
    free (sysmatrix->Rowind_colbeg) ;
    free (sysmatrix->Rowind_colend) ;
    free (sysmatrix->Col_to_sup) ;
    free (sysmatrix->Sup_to_colbeg) ;
    free (sysmatrix->Sup_to_colend) ;
    //Destroy_SuperNode_SCP (&sysmatrix->SLUMatrix_L) ;
    //free (sysmatrix->SLUMatrix_L.Store) ;
    Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_L) ;

    // free U matrix
    free (sysmatrix->Nzval_U) ;
    free (sysmatrix->Rowind_U) ;
    free (sysmatrix->Colbeg) ;
    free (sysmatrix->Colend) ;
    //Destroy_CompCol_NCP   (&sysmatrix->SLUMatrix_U) ;
    //free (sysmatrix->SLUMatrix_U.Store) ;
    Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_U) ;

    Destroy_SuperMatrix_Store (&sysmatrix->SLUMatrix_A) ;
    
    StatFree (&sysmatrix->SLU_MT_Gstat) ;
    free (sysmatrix->SLU_Options.perm_r) ;
    free (sysmatrix->SLU_Options.perm_c) ;
    free (sysmatrix->SLU_Options.etree) ;
    free (sysmatrix->SLU_Options.colcnt_h) ;
    free (sysmatrix->SLU_Options.part_super_h) ;

    if (sysmatrix->SLU_Options.fact != DOFACT )
    {
        Destroy_CompCol_Permuted (&sysmatrix->SLUMatrix_A_Permuted) ;
    }

    system_matrix_init (sysmatrix) ;
}

/******************************************************************************/
// implemented for qsort, find the small index 
// by comparing both the column and row index
static int compare(const void* p1, const void* p2) {
    const ChipDimension_t (*a)[3] = p1;
    const ChipDimension_t (*b)[3] = p2;

    if ( (*a)[1] < (*b)[1] )
        return -1;
    else if ((*a)[1] > (*b)[1])
        return 1;
    else
    {
        if ( (*a)[0] >= (*b)[0] ) return 1;
        return -1;
    }
    
}

/******************************************************************************/

/* Sorts the entries {row, column, value} by column, and by row in every column:
 * two stable counting sorts, first by row and then by column */

static Error_t sort_entries (ChipDimension_t (*entries) [3], size_t count, size_t cells)
{
    ChipDimension_t (*sorted) [3] = malloc (sizeof (*sorted) * (count + 1u)) ;
    size_t *position = (size_t *) malloc (sizeof (size_t) * (cells + 1u)) ;

    if (sorted == NULL || position == NULL)
    {
        free (sorted) ;
        free (position) ;
        return TDICE_FAILURE ;
    }

    for (int key = 0 ; key < 2 ; key++)
    {
        ChipDimension_t (*from) [3] = key == 0 ? entries : sorted ;
        ChipDimension_t (*to)   [3] = key == 0 ? sorted  : entries ;

        memset (position, 0, sizeof (size_t) * (cells + 1u)) ;

        for (size_t i = 0 ; i < count ; i++)    position [(size_t) from [i][key] + 1u]++ ;

        for (size_t i = 0 ; i < cells ; i++)    position [i + 1u] += position [i] ;

        for (size_t i = 0 ; i < count ; i++)

            memcpy (to [position [(size_t) from [i][key]]++], from [i], sizeof (*from)) ;
    }

    free (sorted) ;
    free (position) ;
    return TDICE_SUCCESS ;
}

static SystemMatrix_t add_solid_column_non_uniform
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions
)
{
    // Conductance_t conductance = 0.0 ;
    // SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    // SystemMatrixCoeff_t *diagonal_pointer = NULL ;

    // Conductance_t g_bottom, g_top, g_north, g_south, g_east, g_west ;

    // *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;
    // ChipDimension_t matrix_tmp[dimensions->Grid.NConnections][3];
    
    /// Present time consumption for test
    // clock_t Time = clock() ;

    ChipDimension_t (*matrix_tmp)[3] = malloc(dimensions->Grid.NConnections * sizeof(ChipDimension_t[3]));
    memset(matrix_tmp, 0, dimensions->Grid.NConnections * sizeof(ChipDimension_t[3]));
    CellIndex_t matrix_tmp_index = 0;
    const Connection_t* i_cell;
    Conductance_t sign_note;
    for (Quantity_t index = 0; index < dimensions->NNonUniformConnections; index++)
    {
        i_cell = &dimensions->Connections[index];
        matrix_tmp[matrix_tmp_index][0] = i_cell->node2; //r
        matrix_tmp[matrix_tmp_index][1] = i_cell->node1; //c
        matrix_tmp[matrix_tmp_index][2] = get_conductance_non_uniform(thermal_grid, dimensions, i_cell, i_cell->node2, i_cell->node1, &sign_note);  //v
        #ifdef PRINT_DEBUG_INFO
            printf("r:%d, c:%d, v:%f\n",i_cell->node2,i_cell->node1,matrix_tmp[matrix_tmp_index][2]);
        #endif
        matrix_tmp_index++;
        matrix_tmp[matrix_tmp_index][0] = i_cell->node1; //r
        matrix_tmp[matrix_tmp_index][1] = i_cell->node2; //c
        matrix_tmp[matrix_tmp_index][2] = sign_note*matrix_tmp[matrix_tmp_index-1][2];  //v
        matrix_tmp_index++;

    }

    // test for time
    fprintf (stdout, "\nCells: %d \n", dimensions->Grid.NCells) ;
    fprintf (stdout, "Connection List: %d \n", matrix_tmp_index) ;
    // fprintf (stdout, "  (2.1) fill non-diagonal elements took %.5f sec\n",
    //     ( (double)clock() - Time ) / CLOCKS_PER_SEC ) ;
    // clock_t Time2_1 = clock() ;

    // fill diagnal value with boundary condition
    CellIndex_t matrix_tmp_index_2 = matrix_tmp_index;
    CellIndex_t matrix_tmp_index_3 = matrix_tmp_index_2;
    //Darong_TODO: Can be optimized
    for(; matrix_tmp_index_3 < dimensions->Grid.NConnections; matrix_tmp_index_3++)
    {
        // fill the index
        matrix_tmp[matrix_tmp_index_3][0] = matrix_tmp_index_3-matrix_tmp_index_2;
        matrix_tmp[matrix_tmp_index_3][1] = matrix_tmp_index_3-matrix_tmp_index_2;

        // fill the value
        CellIndex_t node_index = matrix_tmp_index_3-matrix_tmp_index_2;
        /*Non_uniform_cellListNode_t* node = dimensions->Cell_list.First;
        for (CellIndex_t i = 0; i<node_index; i++)
            node = node->Next;*/
        Non_uniform_cellListNode_t* node = dimensions->Cell_pointer[node_index];
        
        if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
        {
            matrix_tmp[matrix_tmp_index_3][2] = get_capacity_non_uniform (thermal_grid, dimensions, node);

            matrix_tmp[matrix_tmp_index_3][2] /= analysis->StepTime ;
        }

        CellIndex_t layer_index = node->Data.layer_info;
        if (layer_index < dimensions->Grid.NLayers)
        {
            switch (thermal_grid->LayersTypeProfile [layer_index])
            {
                // Darong_TODO: Support more layers
                case TDICE_LAYER_SOLID_CONNECTED_TO_AMBIENT :

                    matrix_tmp[matrix_tmp_index_3][2] += (  2.0
                            * get_thermal_conductivity (thermal_grid->LayersProfile + layer_index,
                                                        0, 0,
                                                        dimensions, 2)
                            * thermal_grid->TopHeatSink->AmbientHTC
                            * node->Data.length
                            * node->Data.width
                        )
                        /
                        (  get_cell_height (dimensions, layer_index)
                            * thermal_grid->TopHeatSink->AmbientHTC
                            + 2.0
                            * get_thermal_conductivity (thermal_grid->LayersProfile + layer_index,
                                                        0, 0,
                                                        dimensions, 2)
                        ) ;
                        break;

                case TDICE_LAYER_SOURCE_CONNECTED_TO_AMBIENT :

                    matrix_tmp[matrix_tmp_index_3][2] += (  2.0
                            * get_thermal_conductivity_non_uniform (node, 2)
                            * thermal_grid->TopHeatSink->AmbientHTC
                            * node->Data.length
                            * node->Data.width
                        )
                        /
                        (  get_cell_height (dimensions, layer_index)
                            * thermal_grid->TopHeatSink->AmbientHTC
                            + 2.0
                            * get_thermal_conductivity_non_uniform (node, 2)
                        ) ;
                        break;


                case TDICE_LAYER_SOLID_CONNECTED_TO_PCB :
                case TDICE_LAYER_SOURCE_CONNECTED_TO_PCB :
                    matrix_tmp[matrix_tmp_index_3][2] +=
                        get_conductance_bottom_non_uniform
                            (thermal_grid, dimensions, node);
                    break;

                case TDICE_LAYER_CHANNEL_4RM :
                    if (node->Data.isChannel == 1)
                    {
                        if (node->Data.left_y+node->Data.width == dimensions->Chip.Width)
                        {
                            matrix_tmp[matrix_tmp_index_3][2] += 2*get_conductance_non_uniform_y(thermal_grid, dimensions, 0, node, 1) ;
                        }
                    }

                    break;
                case TDICE_LAYER_CHANNEL_2RM :
                case TDICE_LAYER_PINFINS_INLINE :
                case TDICE_LAYER_PINFINS_STAGGERED :
                    if (node->Data.isChannel == 1)
                    {
                        if (node->Data.left_y+node->Data.width == dimensions->Chip.Width)
                        {
                            matrix_tmp[matrix_tmp_index_3][2] += 2*get_conductance_non_uniform_y(thermal_grid, dimensions, node->Data.length, node, 1) ;
                        }
                    }

                    break;

                default:
                    break; 
            }
        }
    }

    // // test for time
    // fprintf (stdout, "  (2.2) fill diagonal elements took %.5f sec\n",
    //     ( (double)clock() - Time2_1 ) / CLOCKS_PER_SEC ) ;
    // clock_t Time2_2 = clock() ;

    // sum
    matrix_tmp_index_3 = matrix_tmp_index_2;
    for(; matrix_tmp_index>0; matrix_tmp_index--) // go back and add all the conductance to the diagnal one
    {
        matrix_tmp_index_3 = matrix_tmp_index_2+matrix_tmp[matrix_tmp_index-1][1]; // find the diagnal index
        matrix_tmp[matrix_tmp_index_3][2] += -matrix_tmp[matrix_tmp_index-1][2]; // add the conduactance
    }

//    // test for time
//     fprintf (stdout, "  (2.3) sum diagonal elements took %.5f sec\n",
//         ( (double)clock() - Time2_2 ) / CLOCKS_PER_SEC ) ;
//     clock_t Time2_3 = clock() ;

    if (sort_entries (matrix_tmp, dimensions->Grid.NConnections, dimensions->Grid.NCells) != TDICE_SUCCESS)

        qsort(matrix_tmp, dimensions->Grid.NConnections, sizeof matrix_tmp[0],compare);
    
    // //test for time
    // fprintf (stdout, "  (2.4) sort took %.5f sec\n",
    //     ( (double)clock() - Time2_3 ) / CLOCKS_PER_SEC ) ;
    // clock_t Time2_4 = clock() ;

    // fill the system matrix
    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;
    CellIndex_t layer_tmp = matrix_tmp[0][1];
    for (CellIndex_t i = 0; i<dimensions->Grid.NConnections; i++)
    {
        
        *sysmatrix.RowIndices++ = matrix_tmp[i][0];
        *sysmatrix.Values++  = matrix_tmp[i][2];

        if (layer_tmp != (CellIndex_t) matrix_tmp[i][1])
        {
            sysmatrix.ColumnPointers++ ;
            *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;
            layer_tmp = (CellIndex_t) matrix_tmp[i][1];
        }
        (*sysmatrix.ColumnPointers)++ ;
        //printf("r:%d, c:%d, v:%f\n",*(sysmatrix.RowIndices-1),*(sysmatrix.ColumnPointers-1),*(sysmatrix.Values-1));
        //fprintf (stdout, "r:%d, c:%d, v:%f\n",*(sysmatrix.RowIndices-1),*(sysmatrix.ColumnPointers-1),*(sysmatrix.Values-1)) ; fflush (stdout) ;

    }

    // //test for time
    // fprintf (stdout, "  (2.5) fill sparse matrix took %.5f sec\n",
    //     ( (double)clock() - Time2_4 ) / CLOCKS_PER_SEC ) ;

    free(matrix_tmp);
    return sysmatrix ;
}

/******************************************************************************/

static SystemMatrix_t add_solid_column
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    CellIndex_t     layer_index,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    // #define PRINT_SYSTEM_MATRIX 1
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

    Conductance_t g_bottom, g_top, g_north, g_south, g_east, g_west ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;

    fprintf (stderr,
        "add_solid_column   l %2d r %4d c %4d [%7d]\n",
        layer_index, row_index, column_index,
        get_cell_offset_in_stack (dimensions, layer_index, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /********************************* BOTTOM *********************************/

    if (layer_index == first_layer (dimensions))

        goto skip_bottom ;

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index - 1, row_index, column_index) ;

    g_bottom = get_conductance_bottom

        (thermal_grid, dimensions, layer_index    , row_index, column_index) ;

    g_top = get_conductance_top

        (thermal_grid, dimensions, layer_index - 1, row_index, column_index) ;

    if (g_top == 0)

        conductance = g_bottom ;

    else

        conductance = PARALLEL (g_bottom, g_top) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  bottom  \t%d\t% .4e = % .4e (B) || % .4e (T)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_bottom, g_top) ;
#endif

skip_bottom :

    /********************************* SOUTH **********************************/

    if (row_index == first_row (dimensions))    goto skip_south ;

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index - 1, column_index) ;

    g_south = get_conductance_south

        (thermal_grid, dimensions, layer_index, row_index    , column_index) ;

    g_north = get_conductance_north

        (thermal_grid, dimensions, layer_index, row_index - 1, column_index) ;

    conductance = PARALLEL (g_south, g_north) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  south   \t%d\t% .4e = % .4e (S) || % .4e (N)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_south, g_north) ;
#endif

skip_south :

    /********************************* WEST ***********************************/

    if (column_index == first_column (dimensions))    goto skip_west ;

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index - 1) ;

    g_west = get_conductance_west

        (thermal_grid, dimensions, layer_index, row_index, column_index    ) ;

    g_east = get_conductance_east

        (thermal_grid, dimensions, layer_index, row_index, column_index - 1) ;

    conductance = PARALLEL (g_west, g_east) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  west    \t%d\t% .4e = % .4e (W) || % .4e (E)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_west, g_east) ;
#endif

skip_west :

    /********************************* DIAGONAL *******************************/

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_capacity

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values /= analysis->StepTime ;
    }

    if (   thermal_grid->LayersTypeProfile [layer_index] == TDICE_LAYER_SOLID_CONNECTED_TO_AMBIENT
        || thermal_grid->LayersTypeProfile [layer_index] == TDICE_LAYER_SOURCE_CONNECTED_TO_AMBIENT)
    {
        *sysmatrix.Values += get_conductance_top

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;
    }
    else if (   thermal_grid->LayersTypeProfile [layer_index] == TDICE_LAYER_SOLID_CONNECTED_TO_PCB
             || thermal_grid->LayersTypeProfile [layer_index] == TDICE_LAYER_SOURCE_CONNECTED_TO_PCB)
    {
        *sysmatrix.Values += get_conductance_bottom

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;
    }
    
    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /********************************* EAST ***********************************/

    if (column_index == last_column (dimensions))    goto skip_east ;

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index + 1) ;

    g_east = get_conductance_east

        (thermal_grid, dimensions, layer_index, row_index, column_index    ) ;

    g_west = get_conductance_west

        (thermal_grid, dimensions, layer_index, row_index, column_index + 1) ;

    conductance = PARALLEL (g_east, g_west) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  east    \t%d\t% .4e = % .4e (E) || % .4e (W)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_east, g_west) ;
#endif

skip_east :

    /********************************* NORTH **********************************/

    if (row_index == last_row (dimensions))    goto skip_north ;

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index + 1, column_index) ;

    g_north = get_conductance_north

        (thermal_grid, dimensions, layer_index, row_index    , column_index) ;

    g_south = get_conductance_south

        (thermal_grid, dimensions, layer_index, row_index + 1, column_index) ;

    conductance = PARALLEL (g_north, g_south) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  north   \t%d\t% .4e = % .4e (N) || % .4e (S)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_north, g_south) ;
#endif

skip_north :

    /********************************* TOP ************************************/

    if (layer_index == last_layer (dimensions))    goto skip_top ;

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index + 1, row_index, column_index) ;

    g_top = get_conductance_top

        (thermal_grid, dimensions, layer_index, row_index, column_index) ;

    g_bottom = get_conductance_bottom

        (thermal_grid, dimensions, layer_index + 1, row_index, column_index) ;

    if (g_bottom == 0.0)

        conductance = g_top ;

    else

        conductance = PARALLEL (g_top, g_bottom) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  top     \t%d\t% .4e = % .4e (T) || % .4e (B)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1),
        g_top, g_bottom) ;
#endif

skip_top :

    // Connection between the layer submatrix and the spreader submatrix
    if (    thermal_grid->LayersTypeProfile [layer_index] == TDICE_LAYER_SOLID_CONNECTED_TO_SPREADER
         || thermal_grid->LayersTypeProfile [layer_index] == TDICE_LAYER_SOURCE_CONNECTED_TO_SPREADER)
    {
        *sysmatrix.RowIndices++ = get_spreader_cell_offset_from_layer_coordinates
            (dimensions, thermal_grid->TopHeatSink, row_index, column_index) ;
        
        g_top = get_conductance_top(thermal_grid, dimensions, layer_index, row_index, column_index) ;
        
        g_bottom = get_spreader_conductance_top_bottom(thermal_grid->TopHeatSink);
        
        conductance = PARALLEL (g_bottom, g_top) ;
        
        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;
        
        #ifdef PRINT_SYSTEM_MATRIX
            fprintf (stderr,
                "  top     \t%d\t% .4e = % .4e (T) || % .4e (B)\n",
                *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1),
                g_top, g_bottom) ;
        #endif
    }

    /************************** DIAGONAL ELEMENT ******************************/

    *diagonal_pointer += diagonal_value ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}

/******************************************************************************/

static SystemMatrix_t add_liquid_column_4rm
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    CellIndex_t     layer_index,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;
    fprintf (stderr,
        "add_liquid_column_4rm  l %2d r %4d c %4d [%7d]\n",
        layer_index, row_index, column_index,
        get_cell_offset_in_stack (dimensions, layer_index, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /* BOTTOM */

    if ( layer_index != first_layer(dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index - 1, row_index, column_index) ;

        conductance = PARALLEL
        (
            get_conductance_bottom (thermal_grid, dimensions, layer_index    , row_index, column_index),
            get_conductance_top    (thermal_grid, dimensions, layer_index - 1, row_index, column_index)
        ) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  bottom  \t%d\t% .4e = % .4e (B) || % .4e (T)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1),
            get_conductance_bottom (thermal_grid, dimensions, layer_index    , row_index, column_index),
            get_conductance_top    (thermal_grid, dimensions, layer_index - 1, row_index, column_index)) ;
#endif
    }

    /* SOUTH */

    if ( row_index != first_row (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index - 1, column_index) ;

        *sysmatrix.Values++ = get_conductance_north /* == C */

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  south   \t%d\t% .4e (N)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* WEST */

    if ( column_index != first_column (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index, column_index - 1) ;

        conductance = PARALLEL
        (
            get_conductance_west (thermal_grid, dimensions, layer_index, row_index, column_index    ),
            get_conductance_east (thermal_grid, dimensions, layer_index, row_index, column_index - 1)
        ) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  west    \t%d\t% .4e = % .4e (W) || % .4e (E)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1),
            get_conductance_west (thermal_grid, dimensions, layer_index, row_index, column_index    ),
            get_conductance_east (thermal_grid, dimensions, layer_index, row_index, column_index - 1));
#endif
    }

    /* DIAGONAL */

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_capacity

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values /= analysis->StepTime ;
    }

    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /* EAST */

    if ( column_index != last_column (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index, column_index + 1) ;

        conductance = PARALLEL
        (
            get_conductance_east (thermal_grid, dimensions, layer_index, row_index, column_index    ),
            get_conductance_west (thermal_grid, dimensions, layer_index, row_index, column_index + 1)
        ) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  east    \t%d\t% .4e = % .4e (E) || % .4e (W)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1),
            get_conductance_east (thermal_grid, dimensions, layer_index, row_index, column_index    ),
            get_conductance_west (thermal_grid, dimensions, layer_index, row_index, column_index + 1));
#endif
    }

    /* NORTH */

    if ( row_index != last_row(dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index + 1, column_index) ;

        *sysmatrix.Values++ = get_conductance_south /* == - C */

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  north   \t%d\t% .4e (S)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* TOP */

    if ( layer_index != last_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index + 1, row_index, column_index) ;

        conductance = PARALLEL
        (
            get_conductance_top    (thermal_grid, dimensions, layer_index    , row_index, column_index),
            get_conductance_bottom (thermal_grid, dimensions, layer_index + 1, row_index, column_index)
        ) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  top     \t%d\t% .4e = % .4e (T) || % .4e (B)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1),
            get_conductance_top    (thermal_grid, dimensions, layer_index    , row_index, column_index),
            get_conductance_bottom (thermal_grid, dimensions, layer_index + 1, row_index, column_index)) ;
#endif
    }

    /* DIAGONAL ELEMENT */

    *diagonal_pointer += diagonal_value ;

    if (row_index == first_row (dimensions) || row_index == last_row (dimensions))

        *diagonal_pointer += get_conductance_north /* == C */

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}

/******************************************************************************/

static SystemMatrix_t add_liquid_column_2rm
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    CellIndex_t     layer_index,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;
    fprintf (stderr,
        "add_liquid_column_2rm  l %2d r %4d c %4d [%7d]\n",
        layer_index, row_index, column_index,
        get_cell_offset_in_stack (dimensions, layer_index, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /* BOTTOM */

    if ( layer_index != first_layer (dimensions) )  // FIXME
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index - 2, row_index, column_index) ;

        conductance = get_conductance_bottom

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  bottom  \t%d\t% .4e (B)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* SOUTH */

    if ( row_index != first_row (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index - 1, column_index) ;

        *sysmatrix.Values++ = get_conductance_north /* == C */

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  south   \t%d\t% .4e (N)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL */

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_capacity

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values /= analysis->StepTime ;
    }

    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /* NORTH */

    if ( row_index != last_row(dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index + 1, column_index) ;

        *sysmatrix.Values++ = get_conductance_south /* == -C */

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  north   \t%d\t% .4e (S)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* TOP */

    if ( layer_index != last_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index + 1, row_index, column_index) ;

        conductance = get_conductance_top

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  top     \t%d\t% .4e (T)\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL ELEMENT */

    *diagonal_pointer += diagonal_value ;

    if (row_index == first_row (dimensions) || row_index == last_row (dimensions))

        *diagonal_pointer += get_conductance_north /* == C */

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}

/******************************************************************************/

static SystemMatrix_t add_bottom_wall_column_2rm
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    CellIndex_t     layer_index,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;
    fprintf (stderr,
        "add_bottom_wall_column_2rm   l %2d r %4d c %4d [%7d]\n",
        layer_index, row_index, column_index,
        get_cell_offset_in_stack (dimensions, layer_index, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /* BOTTOM connected to Silicon */

    if ( layer_index != first_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index - 1, row_index, column_index) ;

        conductance = get_conductance_top

            (thermal_grid, dimensions, layer_index - 1, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  Bottom connected to Silicon     \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL */

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_capacity

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values /= analysis->StepTime ;
    }

    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /* Top connected to Virtual Wall */

    if ( layer_index != last_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index + 1, row_index, column_index) ;

        conductance = get_conductance_top

            (thermal_grid, dimensions, layer_index + 1, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  Top connected to Channel  \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* Top connected to Channel */

    if ( layer_index != last_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index + 2, row_index, column_index) ;

        conductance = get_conductance_bottom

            (thermal_grid, dimensions, layer_index + 2, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  Top connceted to Virtual Wall  \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL ELEMENT */

    *diagonal_pointer += diagonal_value ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}

/******************************************************************************/

static SystemMatrix_t add_top_wall_column_2rm
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    CellIndex_t     layer_index,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;
    fprintf (stderr,
        "add_top_wall_column_2rm   l %2d r %4d c %4d [%7d]\n",
        layer_index, row_index, column_index,
        get_cell_offset_in_stack (dimensions, layer_index, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /* BOTTOM connected to Virtual Wall */

    if ( layer_index != first_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index - 2, row_index, column_index) ;

        conductance = get_conductance_top

            (thermal_grid, dimensions, layer_index - 2, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
           "  Bottom connected to Channel     \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* BOTTOM connected to Channel */

    if ( layer_index != first_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index - 1, row_index, column_index) ;

        conductance = get_conductance_top

            (thermal_grid, dimensions, layer_index - 1, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  Bottom connected to Virtual Wall     \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL */

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_capacity

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values /= analysis->StepTime ;
    }

    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /* Top connected to Silicon */

    if ( layer_index != last_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index + 1, row_index, column_index) ;

        conductance = get_conductance_bottom

            (thermal_grid, dimensions, layer_index + 1, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  Top connected to Silicon  \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL ELEMENT */

    *diagonal_pointer += diagonal_value ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}


/******************************************************************************/

static SystemMatrix_t add_virtual_wall_column_2rm
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    ChannelModel_t  channel_model,
    CellIndex_t     layer_index,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;
    fprintf (stderr,
        "add_virtual_wall_column   l %2d r %4d c %4d [%7d]\n",
        layer_index, row_index, column_index,
        get_cell_offset_in_stack (dimensions, layer_index, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /* BOTTOM */

    if ( layer_index != first_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index - 1, row_index, column_index) ;

        conductance = get_conductance_bottom

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
        "  bottom  \t%d\t% .4e\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* SOUTH */

    if (   channel_model == TDICE_CHANNEL_MODEL_MC_2RM
        && row_index     != first_row (dimensions))
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index - 1, column_index) ;

        conductance = PARALLEL
        (
            get_conductance_south (thermal_grid, dimensions, layer_index, row_index, column_index),
            get_conductance_north (thermal_grid, dimensions, layer_index, row_index, column_index)
        ) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
        "  south   \t%d\t% .4e\n", *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL */

    *sysmatrix.RowIndices++ = get_cell_offset_in_stack

        (dimensions, layer_index, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_capacity

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values /= analysis->StepTime ;
    }

    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /* NORTH */

    if (   channel_model == TDICE_CHANNEL_MODEL_MC_2RM
        && row_index     != last_row (dimensions))
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index, row_index + 1, column_index) ;

        conductance = PARALLEL
        (
            get_conductance_north (thermal_grid, dimensions, layer_index, row_index, column_index),
            get_conductance_south (thermal_grid, dimensions, layer_index, row_index, column_index)
        ) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  north   \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* TOP */

    if ( layer_index != last_layer (dimensions) )
    {
        *sysmatrix.RowIndices++ = get_cell_offset_in_stack

            (dimensions, layer_index + 2, row_index, column_index) ;

        conductance = get_conductance_top

            (thermal_grid, dimensions, layer_index, row_index, column_index) ;

        *sysmatrix.Values++  = -conductance ;
        diagonal_value +=  conductance ;

        (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
        fprintf (stderr,
            "  top     \t%d\t% .4e\n",
            *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1)) ;
#endif
    }

    /* DIAGONAL ELEMENT */

    *diagonal_pointer += diagonal_value ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}

static SystemMatrix_t add_spreader_column
(
    SystemMatrix_t  sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions,
    CellIndex_t     row_index,
    CellIndex_t     column_index
)
{
    HeatSink_t *sink = thermal_grid->TopHeatSink;
    Conductance_t conductance = 0.0 ;
    SystemMatrixCoeff_t  diagonal_value   = 0.0 ;
    SystemMatrixCoeff_t *diagonal_pointer = NULL ;

    Conductance_t g_bottom, g_top, g_north, g_south, g_east, g_west ;

#ifdef PRINT_SYSTEM_MATRIX
    fpos_t diag_fposition, last_fpos ;

    fprintf (stderr,
        "add_spreader_column        r %4d c %4d [%7d]\n",
        row_index, column_index,
        get_spreader_cell_offset (dimensions, sink, row_index, column_index)) ;
#endif

    *sysmatrix.ColumnPointers = *(sysmatrix.ColumnPointers - 1) ;

    /********************************* BOTTOM *********************************/

    if (has_layer_underneath(dimensions, sink, row_index, column_index) ==  false)

        goto skip_bottom ;

    // Connection between the layer submatrix and the spreader submatrix
    *sysmatrix.RowIndices++ = get_layer_cell_offset_from_spreader_coordinates
        (dimensions, sink, last_layer(dimensions), row_index, column_index) ;

    g_bottom = get_spreader_conductance_top_bottom(sink);

    g_top = get_conductance_top
        (thermal_grid, dimensions, last_layer(dimensions),
         row_index - sink->NumRowsBorder, column_index - sink->NumColumnsBorder) ;

    conductance = PARALLEL (g_bottom, g_top) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  bottom  \t%d\t% .4e = % .4e (B) || % .4e (T)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_bottom, g_top) ;
#endif

skip_bottom :

    /********************************* SOUTH **********************************/

    if (row_index == 0)    goto skip_south ;

    *sysmatrix.RowIndices++ = get_spreader_cell_offset
        (dimensions, sink, row_index - 1, column_index) ;

    g_south = g_north = get_spreader_conductance_north_south(sink);

    conductance = PARALLEL (g_south, g_north) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  south   \t%d\t% .4e = % .4e (S) || % .4e (N)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_south, g_north) ;
#endif

skip_south :

    /********************************* WEST ***********************************/

    if (column_index == 0)    goto skip_west ;

    *sysmatrix.RowIndices++ = get_spreader_cell_offset
        (dimensions, sink, row_index, column_index - 1) ;

    g_west = g_east = get_spreader_conductance_east_west(sink);

    conductance = PARALLEL (g_west, g_east) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  west    \t%d\t% .4e = % .4e (W) || % .4e (E)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_west, g_east) ;
#endif

skip_west :

    /********************************* DIAGONAL *******************************/

    *sysmatrix.RowIndices++ = get_spreader_cell_offset
        (dimensions, sink, row_index, column_index) ;

    *sysmatrix.Values = 0.0 ;

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)
    {
        *sysmatrix.Values = get_spreader_capacity(sink) / analysis->StepTime;
    }
    
    diagonal_pointer = sysmatrix.Values++ ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr, "  diagonal\t%d\t", *(sysmatrix.RowIndices-1)) ;
    fgetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "            ( + % .4e [capacity] )\n", *(sysmatrix.Values-1)) ;
#endif

    /********************************* EAST ***********************************/

    if (column_index == sink->NColumns - 1)    goto skip_east ;

    *sysmatrix.RowIndices++ = get_spreader_cell_offset
        (dimensions, sink, row_index, column_index + 1) ;

    g_east = g_west = get_spreader_conductance_east_west(sink);

    conductance = PARALLEL (g_east, g_west) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  east    \t%d\t% .4e = % .4e (E) || % .4e (W)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_east, g_west) ;
#endif

skip_east :

    /********************************* NORTH **********************************/

    if (row_index == sink->NRows - 1)    goto skip_north ;

    *sysmatrix.RowIndices++ = get_spreader_cell_offset
        (dimensions, sink, row_index + 1, column_index) ;

    g_north = g_south = get_spreader_conductance_north_south(sink);

    conductance = PARALLEL (g_north, g_south) ;

    *sysmatrix.Values++  = -conductance ;
    diagonal_value +=  conductance ;

    (*sysmatrix.ColumnPointers)++ ;

#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "  north   \t%d\t% .4e = % .4e (N) || % .4e (S)\n",
        *(sysmatrix.RowIndices-1), *(sysmatrix.Values-1), g_north, g_south) ;
#endif

skip_north :

    /********************************* TOP ************************************/

    // The top of the spreader is connected with the pluggable heat sink,
    // whose state variables are not part of the system matrix.
    // Thus, no other nonzero element appears in the system matrix.

    /************************** DIAGONAL ELEMENT ******************************/

    *diagonal_pointer += diagonal_value ;

#ifdef PRINT_SYSTEM_MATRIX
    fgetpos (stderr, &last_fpos) ;
    fsetpos (stderr, &diag_fposition) ;
    fprintf (stderr, "% .4e", *diagonal_pointer) ;
    fsetpos (stderr, &last_fpos) ;

    fprintf (stderr, "  %d\n", *sysmatrix.ColumnPointers) ;
#endif

    sysmatrix.ColumnPointers++ ;

    return sysmatrix ;
}

/******************************************************************************/

void fill_system_matrix
(
    SystemMatrix_t *sysmatrix,
    ThermalGrid_t  *thermal_grid,
    Analysis_t     *analysis,
    Dimensions_t   *dimensions
)
{
// #define PRINT_SYSTEM_MATRIX 1
#ifdef PRINT_SYSTEM_MATRIX
    fprintf (stderr,
        "fill_system_matrix ( l %d r %d c %d )\n",
        get_number_of_layers  (dimensions),
        get_number_of_rows    (dimensions),
        get_number_of_columns (dimensions)) ;
#endif

    SystemMatrix_t tmp_matrix ;

    tmp_matrix.Size = sysmatrix->Size ;
    tmp_matrix.NNz  = sysmatrix->NNz ;

    tmp_matrix.ColumnPointers = sysmatrix->ColumnPointers ;
    tmp_matrix.RowIndices     = sysmatrix->RowIndices ;
    tmp_matrix.Values         = sysmatrix->Values ;

    tmp_matrix.ColumnPointers[0] = 0u ;

    tmp_matrix.ColumnPointers++ ;

    if(dimensions->NonUniform==1)
    {
        tmp_matrix = add_solid_column_non_uniform(tmp_matrix, thermal_grid, analysis, dimensions) ;
    }
    else
    {
        CellIndex_t lindex ;

        for (lindex = 0u ; lindex != thermal_grid->NLayers ; lindex++)
        {
            switch (thermal_grid->LayersTypeProfile [lindex])
            {
                case TDICE_LAYER_SOLID :
                case TDICE_LAYER_SOURCE :
                case TDICE_LAYER_SOLID_CONNECTED_TO_AMBIENT :
                case TDICE_LAYER_SOURCE_CONNECTED_TO_AMBIENT :
                case TDICE_LAYER_SOLID_CONNECTED_TO_SPREADER :
                case TDICE_LAYER_SOURCE_CONNECTED_TO_SPREADER :
                case TDICE_LAYER_SOLID_CONNECTED_TO_PCB :
                case TDICE_LAYER_SOURCE_CONNECTED_TO_PCB :
                {
                    CellIndex_t row ;
                    CellIndex_t column ;

                    for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
                    {
                        for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                        {
                            tmp_matrix = add_solid_column

                                (tmp_matrix, thermal_grid, analysis, dimensions,
                                lindex, row, column) ;

                        } // FOR_EVERY_COLUMN
                    } // FOR_EVERY_ROW

                    break ;
                }
                case TDICE_LAYER_CHANNEL_4RM :
                {
                    CellIndex_t row ;
                    CellIndex_t column ;

                    for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
                    {
                        for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                        {
                            if (IS_CHANNEL_COLUMN (thermal_grid->Channel->ChannelModel, column) == true)

                                tmp_matrix = add_liquid_column_4rm

                                    (tmp_matrix, thermal_grid, analysis, dimensions,
                                    lindex, row, column) ;

                            else

                                tmp_matrix = add_solid_column

                                    (tmp_matrix, thermal_grid, analysis, dimensions,
                                    lindex, row, column) ;

                        } // FOR_EVERY_COLUMN
                    }  // FOR_EVERY_ROW

                    break ;
                }
                case TDICE_LAYER_CHANNEL_2RM :
                case TDICE_LAYER_PINFINS_INLINE :
                case TDICE_LAYER_PINFINS_STAGGERED :
                {
                    CellIndex_t row ;
                    CellIndex_t column ;

                    for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
                    {
                        for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                        {
                            tmp_matrix = add_liquid_column_2rm

                                (tmp_matrix, thermal_grid, analysis, dimensions,
                                lindex, row, column) ;

                        } // FOR_EVERY_COLUMN
                    }  // FOR_EVERY_ROW

                    break ;
                }
                case TDICE_LAYER_VWALL_CHANNEL :
                case TDICE_LAYER_VWALL_PINFINS :
                {
                    CellIndex_t row ;
                    CellIndex_t column ;

                    for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
                    {
                        for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                        {
                            tmp_matrix = add_virtual_wall_column_2rm

                                (tmp_matrix, thermal_grid, analysis, dimensions,
                                thermal_grid->Channel->ChannelModel,
                                lindex, row, column) ;

                        } // FOR_EVERY_COLUMN
                    }  // FOR_EVERY_ROW

                    break ;
                }
                case TDICE_LAYER_TOP_WALL :
                {
                    CellIndex_t row ;
                    CellIndex_t column ;

                    for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
                    {
                        for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                        {
                            tmp_matrix = add_top_wall_column_2rm

                                (tmp_matrix, thermal_grid, analysis, dimensions,
                                lindex, row, column) ;

                        } // FOR_EVERY_COLUMN
                    }  // FOR_EVERY_ROW

                    break ;
                }
                case TDICE_LAYER_BOTTOM_WALL :
                {
                    CellIndex_t row ;
                    CellIndex_t column ;

                    for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
                    {
                        for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                        {
                            tmp_matrix = add_bottom_wall_column_2rm

                                (tmp_matrix, thermal_grid, analysis, dimensions,
                                lindex, row, column) ;

                        } // FOR_EVERY_COLUMN
                    }  // FOR_EVERY_ROW
                    break ;

                }
                case TDICE_LAYER_NONE :
                {
                    fprintf (stderr, "ERROR: unset layer type\n") ;

                    break ;
                }
                default :

                    fprintf (stderr, "ERROR: unknown layer type %d\n", thermal_grid->LayersTypeProfile [lindex]) ;
            }

        }

        if(thermal_grid->TopHeatSink && thermal_grid->TopHeatSink->SinkModel == TDICE_HEATSINK_TOP_PLUGGABLE)
        {
            CellIndex_t row ;
            CellIndex_t column ;
            for(row = 0; row < thermal_grid->TopHeatSink->NRows; row++)
                for(column = 0; column < thermal_grid->TopHeatSink->NColumns; column++)
                    tmp_matrix = add_spreader_column
                                (tmp_matrix, thermal_grid, analysis, dimensions,
                                row, column);
        }
    }

#ifdef PRINT_DEBUG_INFO
    printf("system matrix info:\n");
    for(CellIndex_t i = 0; i < dimensions->Grid.NConnections; i++)
        printf("%d:\t%f\n", i, *(sysmatrix->Values+i));
#endif

}

/******************************************************************************/

Error_t solve_sparse_linear_system (SystemMatrix_t *sysmatrix, SuperMatrix *b)
{
    if (sysmatrix->Spectral != NULL)
    {
        double *vector = (double *) ((DNformat *) b->Store)->nzval ;

        if (spectral_solver_solve (sysmatrix->Spectral, vector) == TDICE_SUCCESS)

            return TDICE_SUCCESS ;

        spectral_solver_destroy (sysmatrix->Spectral) ;
        sysmatrix->Spectral = NULL ;

        if (general_factorization (sysmatrix, NULL) != TDICE_SUCCESS)

            return TDICE_FAILURE ;
    }

    if (sysmatrix->Solver != NULL)
    {
        double *vector = (double *) ((DNformat *) b->Store)->nzval ;

        if (direct_solver_solve (sysmatrix->Solver, vector) == TDICE_SUCCESS)

            return TDICE_SUCCESS ;

        fprintf (stderr, "Warning: refinement failed, switching to SuperLU\n") ;

        direct_solver_destroy (sysmatrix->Solver) ;
        sysmatrix->Solver = NULL ;

        if (superlu_factorization (sysmatrix) != TDICE_SUCCESS)

            return TDICE_FAILURE ;
    }

    dgstrs

        (sysmatrix->SLU_Options.trans, &sysmatrix->SLUMatrix_L, &sysmatrix->SLUMatrix_U,
         sysmatrix->SLU_Options.perm_r, sysmatrix->SLU_Options.perm_c,
         b, &sysmatrix->SLU_MT_Gstat, &sysmatrix->SLU_Info) ;

    if (sysmatrix->SLU_Info < 0)
    {
        fprintf (stderr,
            "Error (%ld) while solving linear system\n", sysmatrix->SLU_Info) ;

        return TDICE_FAILURE ;
    }

    return TDICE_SUCCESS ;
}

/******************************************************************************/

void system_matrix_print (SystemMatrix_t sysmatrix, String_t file_name)
{
    FILE* file = fopen (file_name, "w") ;

    if (file == NULL)
    {
        fprintf(stderr, "Cannot open file %s\n", file_name) ;
        return ;
    }

    LUIndex_t row, column ;

    for (column = 0 ; column < sysmatrix.Size ; column++)

        for (row = sysmatrix.ColumnPointers[column] ;
             row < sysmatrix.ColumnPointers[column + 1] ;
             row++)

            fprintf (file, "%9ld\t%9ld\t%32.24f\n",
                sysmatrix.RowIndices[row] + 1, column + 1,
                sysmatrix.Values[row]) ;

    fclose (file) ;
}

/******************************************************************************/


void Vector_b_print (double *vector, LUIndex_t len, String_t file_name)
{
    FILE* file = fopen (file_name, "w") ;

    if (file == NULL)
    {
        fprintf(stderr, "Cannot open file %s\n", file_name) ;
        return ;
    }

    for (LUIndex_t i = 0; i < len; i++)
        fprintf(file, "%32.24f\n", vector[i]);

    fclose (file) ;
}
