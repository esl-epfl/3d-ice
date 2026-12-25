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

#ifndef _3DICE_SPECTRAL_INTERNAL_
#define _3DICE_SPECTRAL_INTERNAL_

/*! \file spectral_internal.h
 *
 *  Data shared by spectral_solver.c and modal_stepper.c . This is not part of
 *  the interface of the library.
 */

#include "spectral_solver.h"

#define FORCE_INLINE static inline __attribute__((always_inline))

#define MAX_OFFSETS 16          /* distinct diagonals of the matrix        */
#define LANES       8           /* frequencies processed together          */
#define MAX_BLOCK   64          /* layers x components                     */
#define MAX_DENSE   600         /* largest order of the dense correction   */
#define KRYLOV      40          /* iterations of the iterative correction  */

typedef double Lanes_t __attribute__((vector_size (LANES * sizeof (double)))) ;

/* Points along the direction of the transform that share the same coefficients
 * (one component, or two if walls and channels alternate). Points are paired
 * with their mirror image: even frequencies only see the sum of the two, odd
 * ones the difference. This halves the cost of the transforms. */

typedef struct
{
    int     Start, Step, Count ;
    int     Half [2] ;          /* number of pairs for even / odd frequencies */
    double *Forward [2] ;       /* Half x frequencies */
    double *Inverse [2] ;       /* Half x frequencies */

} Component_t ;

/* Coefficients of the transformed problem before the elimination */

typedef struct
{
    double *Diagonal ;      /* [NS x NBlock] */
    double *Vertical ;      /* [NS x NBlock x NBlock], by columns */
    double *Along ;         /* [NS x Layers], coupling along T */

} Model_t ;

struct SpectralSolver_t
{
    int      Layers, Rows, Columns ;
    size_t   Size ;

    /* The original matrix by diagonals. Coefficients are stored by lines of
     * cells with the same layer and row, and equal lines are stored once. */

    int      NOffsets ;
    long     Offset [MAX_OFFSETS] ;
    double **Lines ;            /* [line x NOffsets], NULL if zero */
    double **Storage ;          /* distinct lines */
    int      NStorage ;

    /* Transform along T, block tridiagonal systems along S */

    int      AlongRows ;        /* T = rows, S = columns. Otherwise the opposite */
    int      NT, NS ;
    int      NComponents ;
    int      NBlock ;           /* layers x components */
    int      Frequencies, Even ;/* number of frequencies, and of even ones    */
    int      Odd ;              /* position of the first odd one, after them  */
    int      Stride ;           /* frequencies, padded */
    Component_t Component [2] ;

    /* Coefficients along S: [S x NBlock]. Model is only kept if the solver
     * comes from a twin */

    double  *Lower, *Upper ;
    Model_t  Model ;

    /* Inverses of the pivot blocks [NS x groups of LANES frequencies]. Equal
     * ones are stored once */

    Lanes_t **Pivot ;
    Lanes_t **PivotStorage ;
    int       NPivots ;

    /* If the coefficients are constant along S too: transform along S, and then
     * tridiagonal systems along the layers */

    int      Separable ;
    double  *ForwardS [2] ;     /* Half x Half, even and odd frequencies */
    double  *InverseS [2] ;
    double  *Below, *Above ;    /* [Layers] */
    double  *PivotZ ;           /* inverses of the pivots [Layers x NS x Stride] */

    /* Solution after many steps at once: matrices [NS x groups][Layers x Layers] */

    Lanes_t *Propagator ;

    /* Correction of the first and last interface: Delta [layers x S] */

    int      Corrected ;
    double  *Delta ;
    double  *EdgeValue ;        /* [NComponents x Stride] */
    double  *EdgeForce ;        /* [NComponents x Stride] */
    double  *Dense [2] ;        /* inverse of the Woodbury matrix, or NULL */

    /* Work space */

    double  *Padded, *Solution, *Residual, *Rhs ;
    double  *Folded [2], *Modes, *Modes2 ;
    double  *Reduced ;

    double   Rate ;
} ;

/******************************************************************************/

/* Zeroed and aligned memory, to be released with free */

void *spectral_alloc (size_t count, size_t size) ;

#define NEW(type, count) ((type *) spectral_alloc ((size_t) (count), sizeof (type)))

/* The solver of a grid of rows x columns cells, from the matrix of a smaller
 * one ("twin") with the same layers and the same coefficients: the first two,
 * the last two, and the inner lines (that may alternate between two values)
 * are the same in both. The size of the twin comes from spectral_twin_size.
 *
 * This solver only works on transformed vectors: spectral_solver_solve cannot
 * be used, because the original matrix is not available. */

int spectral_twin_size (int size) ;

SpectralSolver_t *spectral_model_create
(
    CellIndex_t                layers,
    CellIndex_t                rows,
    CellIndex_t                columns,
    CellIndex_t                twin_rows,
    CellIndex_t                twin_columns,
    const LUIndex_t           *column_pointers,
    const LUIndex_t           *row_indices,
    const SystemMatrixCoeff_t *values,
    int                        solutions
) ;

/* Frequency stored in a position (0 for the padding), and its value in a point
 * of the direction T */

int    spectral_frequency (const SpectralSolver_t *s, int position) ;
double spectral_wave      (const SpectralSolver_t *s, int frequency, int t) ;

/* Transforms of a layer: field is [Rows x Columns], modes is
 * [NComponents x NS x Stride]. The inverse transform is added to the field. */

void spectral_forward_layer  (SpectralSolver_t *s, double *field, double *modes) ;
void spectral_backward_layer (SpectralSolver_t *s, double *modes, double *field) ;

/* Modes = A^-1 Modes, all the layers [NBlock x NS x Stride] */

Error_t spectral_solve_modes (SpectralSolver_t *s) ;

/* residual = b - A x, for transformed vectors as above. Only for solvers that
 * come from a twin */

void spectral_residual_modes
    (SpectralSolver_t *s, const double *b, const double *x, double *residual) ;

#endif /* _3DICE_SPECTRAL_INTERNAL_ */
