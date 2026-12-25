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
#define MAX_RANK    8           /* columns of the factors of a pivot       */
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

    /* Inverses of the pivot blocks [NS x groups of LANES frequencies]. Along S
     * they tend to a constant matrix. Heat conduction gets there after some
     * rows, but the coolant does not: then the difference is a matrix with a
     * low rank. A pivot is one of these:
     *
     *    Rank < 0     [NBlock x NBlock]
     *    Rank >= 0    Limit + A B'     A, B [NBlock x Rank], one after the other */

    Lanes_t **Pivot ;
    int      *Rank ;
    Lanes_t  *Limit ;           /* [groups][NBlock x NBlock] */

    Lanes_t **PivotStorage ;
    int       NPivots ;
    Lanes_t  *Free ;            /* memory of the last element of the storage */
    size_t    NFree ;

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

/* out = P in + A c, for some rows. P is [n x n] and A is [n x rank], both are
 * stored by columns. The result is written at the end, it may be in */

FORCE_INLINE void matrix_rows
(
    int count, int n, int rank,
    const Lanes_t *restrict P, const Lanes_t *restrict A,
    const Lanes_t *in, const Lanes_t *restrict c, Lanes_t *out
)
{
    /* One loop for the two matrices, so that the sums stay in the registers */

    Lanes_t t [16] ;
    for (int i = 0 ; i < count ; i++) t [i] = P [i] * in [0] ;
    for (int j = 1 ; j < n + rank ; j++)
    {
        P += n ; in++ ;
        if (j == n) { P = A ; in = c ; }
        for (int i = 0 ; i < count ; i++) t [i] += P [i] * in [0] ;
    }
    for (int i = 0 ; i < count ; i++) out [i] = t [i] ;
}

FORCE_INLINE void matrix_vector
(
    int n, int rank, const Lanes_t *restrict P, const Lanes_t *restrict A,
    const Lanes_t *restrict in, const Lanes_t *restrict c, Lanes_t *restrict out
)
{
    /* Loops with a constant number of rows are unrolled */

    int i = 0 ;
    for ( ; n - i > 16 ; i += 8) matrix_rows (8, n, rank, P + i, A + i, in, c, out + i) ;

    P += i ; A += i ; out += i ;

#define CASE(count) case count : matrix_rows (count, n, rank, P, A, in, c, out) ; break ;
    switch (n - i)
    {
        CASE (1)  CASE (2)  CASE (3)  CASE (4)  CASE (5)  CASE (6)  CASE (7)  CASE (8)
        CASE (9)  CASE (10) CASE (11) CASE (12) CASE (13) CASE (14) CASE (15) CASE (16)
    }
#undef CASE
}

/* Product with the inverse of the pivot of a row of S */

FORCE_INLINE void pivot_vector
    (const SpectralSolver_t *s, int j, int k, const Lanes_t *restrict in, Lanes_t *restrict out)
{
    int n = s->NBlock ;
    size_t at = (size_t) j * (s->Stride / LANES) + k ;
    const Lanes_t *P = s->Pivot [at] ;
    Lanes_t c [MAX_RANK] ;
    int rank = s->Rank [at] ;

    const Lanes_t *matrix = s->Limit + (size_t) k * n * n, *B = P + rank * n ;

    /* Four independent sums: every row waits for the result of the one before,
     * and a single sum would take longer than the product with the matrix */

    for (int q = 0 ; q < rank ; q++, B += n)
    {
        Lanes_t t [4] = { B [0] * in [0], B [1] * in [1], B [2] * in [2] } ;
        t [3] = n > 3 ? B [3] * in [3] : t [0] * 0.0 ;

        int i = 4 ;
        for ( ; i + 4 <= n ; i += 4)
            for (int r = 0 ; r < 4 ; r++) t [r] += B [i + r] * in [i + r] ;
        for ( ; i < n ; i++) t [i & 3] += B [i] * in [i] ;

        c [q] = (t [0] + t [1]) + (t [2] + t [3]) ;
    }

    if (rank < 0) matrix = P, rank = 0 ;

    matrix_vector (n, rank, matrix, P, in, c, out) ;
}

/* The function above is only compiled once for each instruction set: it is long
 * because of the constant loops */

typedef void (*PivotVector_t)
    (const SpectralSolver_t *s, int j, int k, const Lanes_t *restrict in, Lanes_t *restrict out) ;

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
