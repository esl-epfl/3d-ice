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
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "equilibrium_solver.h"
#include "spectral_internal.h"

/* Part of the entries dropped by the incomplete factorization that is moved to
 * the diagonal. With 1 the slowest components converge faster, but the factors
 * may be close to singular */

#define RELAXATION 0.96

/* Required reduction of the residual (in the norm of the preconditioner): of a
 * solution, and of the vector used for the bound */

#define TOLERANCE       1e-15
#define BOUND_TOLERANCE 1e-3

/* A solution is corrected if its true residual is not reduced by this factor */

#define ACCEPTED        2e-15

#define MAX_ITERATIONS  1000
#define MAX_CORRECTIONS 4

/* What is left of the initial state after a slot, relative to the distance from
 * the steady state */

#define SETTLED 1e-15

struct EquilibriumSolver_t
{
    int       n ;

    /* G = D^1/2 (L + E + L') D^1/2, where L is strictly lower triangular and D
     * is the diagonal of the incomplete factorization
     *
     *    D^1/2 (I + L) (I + L') D^1/2
     *
     * Both L and L' are stored by rows, but the entry of a cell with the cell
     * before it, that decides the speed of the substitutions, is in Side. */

    int      *LowerPtr, *LowerCol, *UpperPtr, *UpperCol ;
    double   *Lower, *Upper ;
    double   *Side ;            /* [n + 1] */
    double   *Scale ;           /* D^-1/2 */
    double   *Shift ;           /* E - 2 */
    double   *Losses ;          /* sum of the rows of G */

    double   *R, *P, *W, *T, *Y, *Z ;
} ;

/******************************************************************************/
/*                                  Kernels                                   */
/******************************************************************************/

/* Conjugate gradient for
 *
 *    (I + L)^-1 (L + E + L') (I + L')^-1 y = r      Z = (I + L')^-1 y
 *
 * The matrix is the sum of (I + L), (I + L') and a diagonal, so its product with
 * a vector only needs one substitution with each factor (Eisenstat). r is given
 * in R, and it has to be reduced below the norm target. The result is the number
 * of iterations, 0 if they are not enough. */

FORCE_INLINE int iterate_body (EquilibriumSolver_t *s, double target)
{
    const int n = s->n ;
    const int    *restrict lptr = s->LowerPtr, *restrict lcol = s->LowerCol ;
    const int    *restrict uptr = s->UpperPtr, *restrict ucol = s->UpperCol ;
    const double *restrict lower = s->Lower, *restrict upper = s->Upper ;
    const double *restrict side = s->Side, *restrict shift = s->Shift ;

    double *restrict R = s->R, *restrict P = s->P, *restrict W = s->W ;
    double *restrict T = s->T, *restrict Y = s->Y, *restrict Z = s->Z ;

    double rr = 0.0, alpha = 0.0, beta = 0.0 ;

    memset (P, 0, sizeof (double) * (size_t) n) ;
    memset (T, 0, sizeof (double) * (size_t) n) ;
    memset (Z, 0, sizeof (double) * (size_t) n) ;

    #pragma omp simd reduction (+ : rr)
    for (int i = 0 ; i < n ; i++) rr += R [i] * R [i] ;

    if (rr == 0.0) return 1 ;

    for (int iteration = 1 ; iteration <= MAX_ITERATIONS ; iteration++)
    {
        /* End of the previous iteration (Z), direction (P), T = (I + L')^-1 P */

        #pragma omp simd
        for (int i = 0 ; i < n ; i++)
        {
            Z [i] += alpha * T [i] ;
            P [i]  = R [i] + beta * P [i] ;
        }

        double value = 0.0 ;
        for (int i = n - 1 ; i >= 0 ; i--)
        {
            double rest = P [i] ;
            for (int e = uptr [i] ; e < uptr [i + 1] ; e++) rest -= upper [e] * T [ucol [e]] ;
            value = rest - side [i + 1] * value ;
            T [i] = value ;
        }

        /* W = (I + L)^-1 (P + shift T) + T */

        double product = 0.0, next = 0.0 ;
        value = 0.0 ;
        for (int i = 0 ; i < n ; i++)
        {
            double rest = P [i] + shift [i] * T [i] ;
            for (int e = lptr [i] ; e < lptr [i + 1] ; e++) rest -= lower [e] * Y [lcol [e]] ;
            value = rest - side [i] * value ;
            Y [i] = value ;
        }

        #pragma omp simd reduction (+ : product)
        for (int i = 0 ; i < n ; i++)
        {
            W [i]    = Y [i] + T [i] ;
            product += W [i] * P [i] ;
        }

        if (!(product > 0.0)) return 0 ;
        alpha = rr / product ;

        #pragma omp simd reduction (+ : next)
        for (int i = 0 ; i < n ; i++)
        {
            R [i] -= alpha * W [i] ;
            next  += R [i] * R [i] ;
        }

        if (next <= target * target)
        {
            #pragma omp simd
            for (int i = 0 ; i < n ; i++) Z [i] += alpha * T [i] ;
            return iteration ;
        }

        beta = next / rr ;
        rr   = next ;
    }
    return 0 ;
}

/* R = (I + L)^-1 D^-1/2 (b - G x), x may be NULL. Returns the norm of R */

FORCE_INLINE double start_body
    (EquilibriumSolver_t *s, const double *restrict b, const double *restrict x)
{
    double *restrict R = s->R, *restrict F = s->W ;
    const double *restrict scale = s->Scale ;
    double sum = 0.0 ;

    for (int i = 0 ; i < s->n ; i++) F [i] = b [i] ;

    if (x != NULL)

        /* Every conductance once: the heat between two cells leaves the first
         * one and enters the second one */

        for (int i = 0 ; i < s->n ; i++)
        {
            double self = x [i], heat = s->Losses [i] * self ;

            if (i > 0)
            {
                double flow = s->Side [i] * (x [i - 1] - self) / (scale [i] * scale [i - 1]) ;
                heat += flow ;
                F [i - 1] += flow ;
            }
            for (int e = s->LowerPtr [i] ; e < s->LowerPtr [i + 1] ; e++)
            {
                int    j    = s->LowerCol [e] ;
                double flow = s->Lower [e] * (x [j] - self) / (scale [i] * scale [j]) ;
                heat += flow ;
                F [j] += flow ;
            }
            F [i] -= heat ;
        }

    double value = 0.0 ;
    for (int i = 0 ; i < s->n ; i++)
    {
        double rest = scale [i] * F [i] ;
        for (int e = s->LowerPtr [i] ; e < s->LowerPtr [i + 1] ; e++) rest -= s->Lower [e] * R [s->LowerCol [e]] ;
        value = rest - s->Side [i] * value ;
        R [i] = value ;
        sum  += value * value ;
    }
    return sqrt (sum) ;
}

typedef struct
{
    int    (*Iterate) (EquilibriumSolver_t *, double) ;
    double (*Start)   (EquilibriumSolver_t *, const double *restrict, const double *restrict) ;

} Kernels_t ;

#define KERNELS(suffix, attributes)                                                             \
    attributes static int iterate_##suffix (EquilibriumSolver_t *s, double target)              \
    { return iterate_body (s, target) ; }                                                       \
    attributes static double start_##suffix                                                     \
        (EquilibriumSolver_t *s, const double *restrict b, const double *restrict x)            \
    { return start_body (s, b, x) ; }                                                           \
    static const Kernels_t kernels_##suffix = { iterate_##suffix, start_##suffix } ;

KERNELS (generic, )

#if defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
#define X86_DISPATCH
KERNELS (avx2, __attribute__((target ("avx2,fma"))))
#endif

static const Kernels_t *select_kernels (void)
{
#ifdef X86_DISPATCH
    if (__builtin_cpu_supports ("avx2") && __builtin_cpu_supports ("fma")) return &kernels_avx2 ;
#endif
    return &kernels_generic ;
}

/******************************************************************************/

/* Splits the matrix and factorizes it. TDICE_FAILURE if it is not symmetric or
 * if there are positive entries out of the diagonal */

static Error_t factorize
(
    EquilibriumSolver_t       *s,
    const LUIndex_t           *colptr,
    const LUIndex_t           *rowind,
    const SystemMatrixCoeff_t *values,
    const double              *rates
)
{
    int n = s->n, nl = 0, nu = 0 ;
    LUIndex_t *next = NEW (LUIndex_t, n) ;  /* entries of a column already seen */
    double *above = NEW (double, n) ;       /* sum of the rows of L' */
    double *pivot = NEW (double, n) ;
    Error_t result = next && above && pivot ? TDICE_SUCCESS : TDICE_FAILURE ;

    for (int j = 0 ; j < n && result == TDICE_SUCCESS ; j++)
    {
        /* the column j is also the row j */

        long double sum = 0.0L ;
        double diagonal = 0.0, dropped = 0.0, removed = 0.0 ;
        LUIndex_t before = 0 ;

        if (!(rates [j] >= 0.0)) result = TDICE_FAILURE ;

        for (LUIndex_t e = colptr [j] ; e < colptr [j + 1] && result == TDICE_SUCCESS ; e++)
        {
            int i = (int) rowind [e] ;
            double value = values [e] ;

            sum += value ;

            if (e > colptr [j] && rowind [e - 1] >= rowind [e]) result = TDICE_FAILURE ;

            if (i == j) { diagonal = value - rates [j] ; continue ; }

            if (!(value <= 0.0)) result = TDICE_FAILURE ;

            if (i < j)
            {
                double factor = value / pivot [i] ;
                removed += factor * value ;
                dropped += factor * (above [i] - value) ;
                before++ ;

                if (i == j - 1) s->Side [j] = value ;
                else { s->LowerCol [nl] = i ; s->Lower [nl++] = value ; }
                continue ;
            }

            /* the row i must have the same value in the column j */

            LUIndex_t other = colptr [i] + next [i]++ ;

            if (other >= colptr [i + 1] || (int) rowind [other] != j || values [other] != value)

                result = TDICE_FAILURE ;

            above [j] += value ;
            if (i > j + 1) { s->UpperCol [nu] = i ; s->Upper [nu++] = value ; }
        }

        /* all the entries before the diagonal must have been found */

        if (next [j] != before) result = TDICE_FAILURE ;

        s->LowerPtr [j + 1] = nl ;
        s->UpperPtr [j + 1] = nu ;
        s->Losses   [j]     = (double) (sum - rates [j]) ;

        pivot [j] = diagonal - removed - RELAXATION * dropped ;

        if (!(pivot [j] > 1e-4 * diagonal)) pivot [j] = diagonal ;
        if (!(pivot [j] > 0.0)) result = TDICE_FAILURE ;

        s->Shift [j] = diagonal / pivot [j] - 2.0 ;
        s->Scale [j] = 1.0 / sqrt (pivot [j]) ;
    }

    for (int i = 0 ; i < n && result == TDICE_SUCCESS ; i++)
    {
        if (i > 0) s->Side [i] *= s->Scale [i] * s->Scale [i - 1] ;
        for (int e = s->LowerPtr [i] ; e < s->LowerPtr [i + 1] ; e++)
            s->Lower [e] *= s->Scale [i] * s->Scale [s->LowerCol [e]] ;
        for (int e = s->UpperPtr [i] ; e < s->UpperPtr [i + 1] ; e++)
            s->Upper [e] *= s->Scale [i] * s->Scale [s->UpperCol [e]] ;
    }

    free (next) ;
    free (above) ;
    free (pivot) ;
    return result ;
}

/* Checks that nothing is left of the state before a slot when it ends */

static int is_settled
(
    EquilibriumSolver_t       *s,
    const LUIndex_t           *colptr,
    const LUIndex_t           *rowind,
    const SystemMatrixCoeff_t *values,
    const double              *rates,
    Quantity_t                 steps
)
{
    const Kernels_t *kernels = select_kernels () ;
    int n = s->n, settled = 0 ;
    double tolerance = BOUND_TOLERANCE ;
    double *v = NEW (double, n), *b = NEW (double, n) ;

    for (int i = 0 ; i < n && v != NULL ; i++) v [i] = 1.0 ;

    /* Inverse iteration: v tends to the slowest mode, and the bound to the exact
     * value. Any positive v gives a valid bound */

    for (int attempt = 0 ; attempt < 3 && !settled && v && b ; attempt++, tolerance *= 0.1)
    {
        for (int i = 0 ; i < n ; i++) b [i] = rates [i] * v [i] ;

        double norm = kernels->Start (s, b, NULL) ;
        if (!kernels->Iterate (s, tolerance * norm)) break ;

        double smallest = INFINITY, largest = 0.0, u = INFINITY ;
        for (int i = 0 ; i < n ; i++)
        {
            v [i] = s->Scale [i] * s->Z [i] ;
            if (!(v [i] >= smallest)) smallest = v [i] ;
            if (!(v [i] <= largest))  largest  = v [i] ;
        }
        if (!(smallest > 0.0)) continue ;

        for (int j = 0 ; j < n ; j++)
        {
            double sum = - rates [j] * v [j] ;
            for (LUIndex_t e = colptr [j] ; e < colptr [j + 1] ; e++) sum += values [e] * v [rowind [e]] ;
            if (rates [j] == 0.0) { if (!(sum >= 0.0)) u = 0.0 ; continue ; }
            double ratio = sum / (rates [j] * v [j]) ;
            if (!(ratio >= u)) u = ratio ;
        }

        if (!(u > 0.0)) continue ;

        double left = largest / smallest * pow (1.0 + u, - (double) steps) ;
        settled = left <= SETTLED ;

        /* The exact value is not going to be much better than the bound */

        if (left > 1e6 * SETTLED) break ;
    }

    free (v) ;
    free (b) ;
    return settled ;
}

/******************************************************************************/

EquilibriumSolver_t *equilibrium_solver_create
(
    CellIndex_t                size,
    const LUIndex_t           *column_pointers,
    const LUIndex_t           *row_indices,
    const SystemMatrixCoeff_t *values,
    const double              *rates,
    Quantity_t                 steps
)
{
    if (size == 0u || (uint64_t) column_pointers [size] > INT32_MAX) return NULL ;

    EquilibriumSolver_t *s = NEW (EquilibriumSolver_t, 1) ;
    if (s == NULL) return NULL ;

    size_t n = size, entries = (size_t) column_pointers [size] ;

    s->n        = (int) size ;
    s->LowerPtr = NEW (int, n + 1u) ;
    s->UpperPtr = NEW (int, n + 1u) ;
    s->LowerCol = NEW (int, entries) ;
    s->UpperCol = NEW (int, entries) ;
    s->Lower    = NEW (double, entries) ;
    s->Upper    = NEW (double, entries) ;
    s->Side     = NEW (double, n + 1u) ;
    s->Scale    = NEW (double, n) ;
    s->Shift    = NEW (double, n) ;
    s->Losses   = NEW (double, n) ;
    s->R        = NEW (double, n) ;
    s->P        = NEW (double, n) ;
    s->W        = NEW (double, n) ;
    s->T        = NEW (double, n) ;
    s->Y        = NEW (double, n) ;
    s->Z        = NEW (double, n) ;

    if (   !s->LowerPtr || !s->UpperPtr || !s->LowerCol || !s->UpperCol
        || !s->Lower || !s->Upper || !s->Side || !s->Scale || !s->Shift || !s->Losses
        || !s->R || !s->P || !s->W || !s->T || !s->Y || !s->Z
        || factorize   (s, column_pointers, row_indices, values, rates) != TDICE_SUCCESS
        || (steps > 0u && !is_settled (s, column_pointers, row_indices, values, rates, steps)))
    {
        equilibrium_solver_destroy (s) ;
        return NULL ;
    }
    return s ;
}

void equilibrium_solver_destroy (EquilibriumSolver_t *s)
{
    if (s == NULL) return ;

    free (s->LowerPtr) ; free (s->UpperPtr) ; free (s->LowerCol) ; free (s->UpperCol) ;
    free (s->Lower) ;    free (s->Upper) ;    free (s->Side) ;     free (s->Scale) ;
    free (s->Shift) ;    free (s->Losses) ;   free (s->R) ;        free (s->P) ;
    free (s->W) ;        free (s->T) ;        free (s->Y) ;        free (s->Z) ;
    free (s) ;
}

const double *equilibrium_solver_losses (const EquilibriumSolver_t *s)
{
    return s->Losses ;
}

/******************************************************************************/

Error_t equilibrium_solver_solve (EquilibriumSolver_t *s, const double *b, double *x)
{
    const Kernels_t *kernels = select_kernels () ;
    double norm = kernels->Start (s, b, NULL), residual = norm ;

    memset (x, 0, sizeof (double) * (size_t) s->n) ;

    if (norm == 0.0) return TDICE_SUCCESS ;

    for (int i = 0 ; i <= MAX_CORRECTIONS && isfinite (residual) ; i++)
    {
        if (!kernels->Iterate (s, TOLERANCE * norm)) break ;

        for (int j = 0 ; j < s->n ; j++) x [j] += s->Scale [j] * s->Z [j] ;

        /* The residual of the iterations is not the true one, due to rounding */

        double before = residual ;
        residual = kernels->Start (s, b, x) ;

        if (residual <= ACCEPTED * norm) return TDICE_SUCCESS ;

        /* Rounding error of the residual itself */

        if (i > 0 && residual > 0.1 * before)

            return residual <= 1e-13 * norm ? TDICE_SUCCESS : TDICE_FAILURE ;
    }
    return TDICE_FAILURE ;
}
