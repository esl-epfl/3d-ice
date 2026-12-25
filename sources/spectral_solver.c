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
#include <cblas.h>

#include "spectral_internal.h"

extern void dgetrf_
    (const int *m, const int *n, double *a, const int *lda, int *ipiv, int *info) ;
extern void dgetri_
    (const int *n, double *a, const int *lda, const int *ipiv, double *work,
     const int *lwork, int *info) ;

/* Refinement stops when the estimated error is below TOLERANCE * |x| */
#define TOLERANCE      1e-13
#define MAX_ITERATIONS 10

/* Largest deviation from the ideal structure, relative to the diagonal */
#define STRUCTURE_TOLERANCE 1e-11

/* Pivots along S are considered equal below this relative difference */
#define PIVOT_TOLERANCE 1e-15

/* Accepted error of the pivots of an infinite number of rows, and iterations to
 * find them */
#define LIMIT_TOLERANCE 1e-13
#define MAX_DOUBLINGS   40

/******************************************************************************/

void *spectral_alloc (size_t count, size_t size)
{
    void *pointer = NULL ;
    size_t bytes = (count * size + 127u) & ~(size_t) 63u ;

    if (posix_memalign (&pointer, 64, bytes) != 0) return NULL ;

    return memset (pointer, 0, bytes) ;
}

/******************************************************************************/
/*                                  Kernels                                   */
/******************************************************************************/

/* Residual = b - A x */

FORCE_INLINE void residual_line
    (int terms, int columns, const double *const *c, const double *const *v,
     const double *restrict b, double *restrict r)
{
    #pragma omp simd
    for (int i = 0 ; i < columns ; i++)
    {
        double value = b [i] ;
        for (int o = 0 ; o < terms ; o++) value -= c [o][i] * v [o][i] ;
        r [i] = value ;
    }
}

FORCE_INLINE void residual_body (const SpectralSolver_t *s, const double *restrict b)
{
    int columns = s->Columns, lines = s->Layers * s->Rows ;

    for (int line = 0 ; line < lines ; line++)
    {
        double *const *coefficients = s->Lines + (size_t) line * s->NOffsets ;
        size_t first = (size_t) line * columns ;
        double *r = s->Residual + first ;

        const double *c [MAX_OFFSETS], *v [MAX_OFFSETS] ;
        int n = 0 ;

        for (int o = 0 ; o < s->NOffsets ; o++)
            if (coefficients [o] != NULL)
            {
                c [n]   = coefficients [o] ;
                v [n++] = s->Solution + (long) first + s->Offset [o] ;
            }

        /* loops with a constant number of terms are unrolled */

        switch (n)
        {
            case 3  : residual_line (3, columns, c, v, b + first, r) ; break ;
            case 4  : residual_line (4, columns, c, v, b + first, r) ; break ;
            case 5  : residual_line (5, columns, c, v, b + first, r) ; break ;
            case 6  : residual_line (6, columns, c, v, b + first, r) ; break ;
            case 7  : residual_line (7, columns, c, v, b + first, r) ; break ;
            default : residual_line (n, columns, c, v, b + first, r) ; break ;
        }
    }
}

/* Sums and differences of the residual in mirrored points */

FORCE_INLINE void fold_body (const SpectralSolver_t *s, int component)
{
    const Component_t *q = s->Component + component ;
    int half = q->Half [0], odd = q->Half [1], step = q->Step ;
    int first = q->Start, last = q->Start + (q->Count - 1) * step ;

    if (s->AlongRows)
    {
        int columns = s->Columns ;
        for (int l = 0 ; l < s->Layers ; l++)
        {
            const double *r = s->Residual + (size_t) l * s->Rows * columns ;
            double *even_out = s->Folded [0] + (size_t) l * half * columns ;
            double *odd_out  = s->Folded [1] + (size_t) l * odd  * columns ;

            for (int j = 0 ; j < half ; j++, even_out += columns)
            {
                const double *a = r + (size_t) (first + j * step) * columns ;
                const double *b = r + (size_t) (last  - j * step) * columns ;
                if (j >= odd) { memcpy (even_out, a, sizeof (double) * (size_t) columns) ; continue ; }
                double *restrict e = even_out, *restrict o = odd_out ;
                #pragma omp simd
                for (int i = 0 ; i < columns ; i++)
                {
                    e [i] = a [i] + b [i] ;
                    o [i] = a [i] - b [i] ;
                }
                odd_out += columns ;
            }
        }
        return ;
    }

    int lines = s->Layers * s->Rows ;
    for (int line = 0 ; line < lines ; line++)
    {
        const double *a = s->Residual + (size_t) line * s->Columns + first ;
        const double *b = s->Residual + (size_t) line * s->Columns + last ;
        double *restrict e = s->Folded [0] + (size_t) line * half ;
        double *restrict o = s->Folded [1] + (size_t) line * odd ;

        if (step == 1)
            #pragma omp simd
            for (int j = 0 ; j < odd ; j++)
            {
                e [j] = a [j] + b [-j] ;
                o [j] = a [j] - b [-j] ;
            }
        else
            #pragma omp simd
            for (int j = 0 ; j < odd ; j++)
            {
                e [j] = a [2*j] + b [-2*j] ;
                o [j] = a [2*j] - b [-2*j] ;
            }
        if (half > odd) e [odd] = a [odd * step] ;
    }
}

/* Adds the correction to the solution */

typedef struct { double Correction, Norm, Sum ; } Progress_t ;

FORCE_INLINE void unfold_body (const SpectralSolver_t *s, int component, Progress_t *progress)
{
    const Component_t *q = s->Component + component ;
    int half = q->Half [0], odd = q->Half [1], step = q->Step ;
    int first = q->Start, last = q->Start + (q->Count - 1) * step ;
    double largest = progress->Correction, norm = progress->Norm, sum = progress->Sum ;

#define APPLY(target, value)                                          \
    {                                                                 \
        double d_ = (value), t_ = (target) + d_ ;                     \
        (target) = t_ ;                                               \
        sum += t_ ;                                                   \
        largest = fabs (d_) > largest ? fabs (d_) : largest ;         \
        norm    = fabs (t_) > norm    ? fabs (t_) : norm ;            \
    }

    if (s->AlongRows)
    {
        int columns = s->Columns ;
        for (int l = 0 ; l < s->Layers ; l++)
        {
            double *x = s->Solution + (size_t) l * s->Rows * columns ;
            const double *e = s->Folded [0] + (size_t) l * half * columns ;
            const double *o = s->Folded [1] + (size_t) l * odd  * columns ;

            for (int j = 0 ; j < half ; j++, e += columns)
            {
                double *a = x + (size_t) (first + j * step) * columns ;
                double *b = x + (size_t) (last  - j * step) * columns ;
                if (j >= odd)
                {
                    #pragma omp simd reduction(+:sum) reduction(max:largest,norm)
                    for (int i = 0 ; i < columns ; i++) APPLY (a [i], e [i])
                    continue ;
                }
                #pragma omp simd reduction(+:sum) reduction(max:largest,norm)
                for (int i = 0 ; i < columns ; i++)
                {
                    APPLY (a [i], e [i] + o [i])
                    APPLY (b [i], e [i] - o [i])
                }
                o += columns ;
            }
        }
    }
    else
    {
        int lines = s->Layers * s->Rows ;
        for (int line = 0 ; line < lines ; line++)
        {
            double *a = s->Solution + (size_t) line * s->Columns + first ;
            double *b = s->Solution + (size_t) line * s->Columns + last ;
            const double *e = s->Folded [0] + (size_t) line * half ;
            const double *o = s->Folded [1] + (size_t) line * odd ;

            if (step == 1)
                #pragma omp simd reduction(+:sum) reduction(max:largest,norm)
                for (int j = 0 ; j < odd ; j++)
                {
                    APPLY (a [ j], e [j] + o [j])
                    APPLY (b [-j], e [j] - o [j])
                }
            else
                #pragma omp simd reduction(+:sum) reduction(max:largest,norm)
                for (int j = 0 ; j < odd ; j++)
                {
                    APPLY (a [ 2*j], e [j] + o [j])
                    APPLY (b [-2*j], e [j] - o [j])
                }
            if (half > odd) APPLY (a [odd * step], e [odd])
        }
    }
#undef APPLY

    progress->Correction = largest ;
    progress->Norm       = norm ;
    progress->Sum        = sum ;
}

/* Inverts, without pivoting, LANES matrices of order n at the same time.
 * Elements are stored by columns. */

FORCE_INLINE void invert_body (int n, Lanes_t *restrict A)
{
    for (int p = 0 ; p < n ; p++)
    {
        Lanes_t *restrict cp = A + p * n, column [MAX_BLOCK] ;
        Lanes_t pivot = 1.0 / cp [p] ;

        for (int i = 0 ; i < n ; i++) { column [i] = cp [i] ; cp [i] = pivot * 0.0 ; }
        cp [p] = pivot * 0.0 + 1.0 ;

        for (int j = 0 ; j < n ; j++)
        {
            Lanes_t *restrict cj = A + j * n ;
            Lanes_t f = cj [p] * pivot ;
            for (int i = 0 ; i < n ; i++) cj [i] -= column [i] * f ;
            cj [p] = f ;
        }
    }
}

/* Solves the block tridiagonal systems. V is [NBlock x NS x Stride]. */

FORCE_INLINE void tridiagonal_body
    (const SpectralSolver_t *s, double *restrict V, PivotVector_t pivot_vector)
{
    int n = s->NBlock, ns = s->NS, chunks = s->Stride / LANES ;
    size_t block = (size_t) ns * chunks ;
    Lanes_t *base = (Lanes_t *) V ;

    for (int k = 0 ; k < chunks ; k++)
    {
        Lanes_t y [MAX_BLOCK], t [MAX_BLOCK] ;

        for (int j = 0 ; j < ns ; j++)
        {
            Lanes_t *v = base + (size_t) j * chunks + k ;
            const double *lower = s->Lower + (size_t) j * n ;

            if (j == 0) for (int i = 0 ; i < n ; i++) y [i] = v [i * block] ;
            else        for (int i = 0 ; i < n ; i++) y [i] = v [i * block] - lower [i] * t [i] ;

            pivot_vector (s, j, k, y, t) ;

            for (int i = 0 ; i < n ; i++) v [i * block] = t [i] ;
        }

        for (int j = ns - 2 ; j >= 0 ; j--)
        {
            /* t is the solution in j + 1 */

            Lanes_t *v = base + (size_t) j * chunks + k ;
            const double *upper = s->Upper + (size_t) j * n ;

            for (int i = 0 ; i < n ; i++) y [i] = upper [i] * t [i] ;

            Lanes_t w [MAX_BLOCK] ;
            pivot_vector (s, j, k, y, w) ;

            for (int i = 0 ; i < n ; i++) v [i * block] = t [i] = v [i * block] - w [i] ;
        }
    }
}

/* Adds the contribution of LANES frequencies to the Woodbury matrices (see
 * below). All the right hand sides are solved for a few frequencies at a time,
 * so that the pivots are read from the cache. */

FORCE_INLINE void condense_body
    (const SpectralSolver_t *s, int k, Lanes_t *restrict X, double *restrict even, double *restrict odd,
     PivotVector_t pivot_vector)
{
    int n = s->NBlock, nl = s->Layers, ns = s->NS, chunks = s->Stride / LANES ;
    size_t unknowns = (size_t) nl * ns ;
    const Lanes_t *value = (const Lanes_t *) s->EdgeValue, *force = (const Lanes_t *) s->EdgeForce ;
    Lanes_t wall = value [k], fluid = value [chunks + k] ;

    for (int source = 0 ; source < ns ; source++)
    {
        /* X [S][right hand side = layer of the source][NBlock] */

        for (int j = source ; j < ns ; j++)
        {
            const double *lower = s->Lower + (size_t) j * n ;

            for (int l = 0 ; l < nl ; l++)
            {
                Lanes_t y [MAX_BLOCK], *x = X + ((size_t) j * nl + l) * n ;

                if (j == source)
                {
                    double delta = s->Delta [(size_t) l * ns + source] ;
                    for (int i = 0 ; i < n ; i++) y [i] = wall * 0.0 ;
                    y [l]      = force [k] * delta ;
                    y [nl + l] = force [chunks + k] * delta ;
                }
                else for (int i = 0 ; i < n ; i++) y [i] = - lower [i] * x [i - nl * n] ;

                pivot_vector (s, j, k, y, x) ;
            }
        }
        for (int j = ns - 1 ; j >= 0 ; j--)
        {
            const double *upper = s->Upper + (size_t) j * n ;

            for (int l = 0 ; l < nl ; l++)
            {
                Lanes_t y [MAX_BLOCK], w [MAX_BLOCK], *x = X + ((size_t) j * nl + l) * n ;

                if (j < ns - 1)
                {
                    for (int i = 0 ; i < n ; i++) y [i] = upper [i] * x [i + nl * n] ;
                    pivot_vector (s, j, k, y, w) ;
                    if (j >= source) for (int i = 0 ; i < n ; i++) x [i] -= w [i] ;
                    else             for (int i = 0 ; i < n ; i++) x [i]  = - w [i] ;
                }

                size_t column = ((size_t) l * ns + source) * unknowns ;
                for (int i = 0 ; i < nl ; i++)
                {
                    Lanes_t t = wall * x [i] + fluid * x [nl + i] ;
                    double sum [2] = {0.0, 0.0} ;
                    for (int q = 0 ; q < LANES ; q++) sum [k * LANES + q >= s->Odd] += t [q] ;
                    even [column + (size_t) i * ns + j] += sum [0] ;
                    odd  [column + (size_t) i * ns + j] += sum [1] ;
                }
            }
        }
    }
}

/* Tridiagonal systems along the layers. V is [Layers x NS x Stride] */

FORCE_INLINE void vertical_body (const SpectralSolver_t *s, double *restrict V)
{
    int nl = s->Layers ;
    size_t size = (size_t) s->NS * s->Stride ;

    for (size_t first = 0 ; first < size ; first += 512)
    {
        size_t last = first + 512 < size ? first + 512 : size ;

        for (int l = 0 ; l < nl ; l++)
        {
            double *restrict v = V + l * size ;
            const double *pivot = s->PivotZ + l * size ;
            double below = s->Below [l] ;

            if (l == 0)
                #pragma omp simd
                for (size_t i = first ; i < last ; i++) v [i] *= pivot [i] ;
            else
            {
                const double *u = v - size ;
                #pragma omp simd
                for (size_t i = first ; i < last ; i++) v [i] = (v [i] - below * u [i]) * pivot [i] ;
            }
        }
        for (int l = nl - 2 ; l >= 0 ; l--)
        {
            double *restrict v = V + l * size ;
            const double *u = v + size, *pivot = s->PivotZ + l * size ;
            double above = s->Above [l] ;
            #pragma omp simd
            for (size_t i = first ; i < last ; i++) v [i] -= above * pivot [i] * u [i] ;
        }
    }
}

/* C = A B, where A has order n. All are stored by columns */

FORCE_INLINE void multiply_body
    (int n, int columns, const Lanes_t *restrict A, const Lanes_t *restrict B, Lanes_t *restrict C)
{
    for (int c = 0 ; c < columns ; c++) matrix_vector (n, 0, A, A, B + c * n, A, C + c * n) ;
}

/* The elimination calls these two instead of including them */

typedef void (*Invert_t)   (int n, Lanes_t *restrict A) ;
typedef void (*Multiply_t) (int n, int columns, const Lanes_t *restrict A, const Lanes_t *restrict B, Lanes_t *restrict C) ;

/* Absolute value and greatest lane */

typedef long long Bits_t __attribute__((vector_size (LANES * sizeof (double)))) ;

#define MAGNITUDE(v) ((Lanes_t) ((Bits_t) (v) & INT64_MAX))

FORCE_INLINE double greatest (Lanes_t v)
{
    double max = 0.0 ;
    for (int i = 0 ; i < LANES ; i++) if (!(v [i] <= max)) max = v [i] ;
    return max ;
}

/* Greatest element of E in each lane, relative to the square roots of the
 * diagonal */

FORCE_INLINE void scaled_norm
    (int n, const Lanes_t *restrict scale, const Lanes_t *restrict E, Lanes_t *norm)
{
    Lanes_t max = scale [0] * 0.0 ;
    for (int c = 0 ; c < n ; c++)
        for (int r = 0 ; r < n ; r++)
        {
            Lanes_t v = MAGNITUDE (E [c * n + r]) * scale [r] * scale [c] ;
            for (int i = 0 ; i < LANES ; i++) if (!(v [i] <= max [i])) max [i] = v [i] ;
        }
    *norm = max ;
}

FORCE_INLINE double scaled_maximum (int n, const Lanes_t *restrict scale, const Lanes_t *restrict E)
{
    Lanes_t norm ;
    scaled_norm (n, scale, E, &norm) ;
    return greatest (norm) ;
}

/* Approximates E = A B' with the least columns, choosing one after the other the
 * greatest element of what is left. E is overwritten. The result is the number
 * of columns, -1 if the maximum is not enough. */

FORCE_INLINE int compress_body
(
    int n, int maximum, const Lanes_t *restrict scale,
    Lanes_t *restrict E, Lanes_t *restrict A, Lanes_t *restrict B
)
{
    for (int rank = 0 ; ; rank++)
    {
        Lanes_t norm, weight ;
        double  best = -1.0 ;
        int     row = 0, column = 0 ;

        scaled_norm (n, scale, E, &norm) ;

        if (greatest (norm) <= PIVOT_TOLERANCE) return rank ;
        if (rank == maximum) return -1 ;

        for (int i = 0 ; i < LANES ; i++) weight [i] = norm [i] > PIVOT_TOLERANCE ? 1.0 / norm [i] : 0.0 ;

        for (int c = 0 ; c < n ; c++)
            for (int r = 0 ; r < n ; r++)
            {
                Lanes_t v = MAGNITUDE (E [c * n + r]) * scale [r] * scale [c] * weight ;
                double sum = 0.0 ;
                for (int i = 0 ; i < LANES ; i++) sum += v [i] ;
                if (sum > best) { best = sum ; row = r ; column = c ; }
            }

        Lanes_t inverse = E [column * n + row], *a = A + rank * n, *b = B + rank * n ;
        for (int i = 0 ; i < LANES ; i++) inverse [i] = weight [i] * inverse [i] != 0.0 ? 1.0 / inverse [i] : 0.0 ;

        for (int r = 0 ; r < n ; r++) a [r] = E [column * n + r] * inverse ;
        for (int c = 0 ; c < n ; c++) b [c] = E [c * n + row] ;
        for (int c = 0 ; c < n ; c++)
            for (int r = 0 ; r < n ; r++) E [c * n + r] -= a [r] * b [c] ;
    }
}

/* Block of a row before the elimination, minus the effect of the row before if
 * its pivot X is given */

FORCE_INLINE void pivot_block
(
    const SpectralSolver_t *s, const Model_t *m, int j, int k,
    const double *restrict cosine, const Lanes_t *restrict X, Lanes_t *restrict M
)
{
    int n = s->NBlock, nl = s->Layers ;
    const double *diagonal = m->Diagonal + (size_t) j * n ;
    const double *vertical = m->Vertical + (size_t) j * n * n ;
    const double *along    = m->Along    + (size_t) j * nl ;
    const double *lower    = s->Lower    + (size_t) j * n ;
    const double *upper    = s->Upper    + ((size_t) j - 1) * n ;
    const Lanes_t wave = *(const Lanes_t *) (cosine + (size_t) k * LANES), zero = wave * 0.0 ;

    for (int c = 0 ; c < n ; c++)
        for (int r = 0 ; r < n ; r++)
        {
            Lanes_t value = zero + vertical [c * n + r] ;
            if (r == c) value += diagonal [r] ;
            if (s->NComponents == 1 ? r == c : abs (r - c) == nl) value += along [r % nl] * wave ;
            if (X != NULL) value -= lower [r] * X [c * n + r] * upper [c] ;
            M [c * n + r] = value ;
        }
}

/* Pivots of an infinite number of rows equal to j: X = (M - L X U)^-1, by cyclic
 * reduction. The number of rows doubles in every iteration. Returns 0 if it
 * does not converge. W is a work space with 9 blocks. */

FORCE_INLINE int limit_body
(
    const SpectralSolver_t *s, const Model_t *m, int j, int k,
    const double *restrict cosine, Lanes_t *restrict X, Lanes_t *restrict W,
    Invert_t invert, Multiply_t multiply
)
{
    int n = s->NBlock, converged = 0 ;
    size_t block = (size_t) n * n ;
    const double *lower = s->Lower + (size_t) j * n, *upper = s->Upper + ((size_t) j - 1) * n ;
    Lanes_t *A = W, *C = W + block, *M = W + 2 * block, *H = W + 3 * block, *Z = W + 4 * block ;
    Lanes_t *AZ = W + 5 * block, *CZ = W + 6 * block, *T = W + 7 * block, *Q = W + 8 * block ;
    Lanes_t scale [MAX_BLOCK] ;

    pivot_block (s, m, j, k, cosine, NULL, M) ;
    memcpy (H, M, sizeof (Lanes_t) * block) ;

    for (size_t i = 0 ; i < block ; i++) A [i] = C [i] = M [0] * 0.0 ;
    for (int i = 0 ; i < n ; i++)
    {
        A [i * n + i] += lower [i] ;
        C [i * n + i] += upper [i] ;
        for (int q = 0 ; q < LANES ; q++) scale [i][q] = 1.0 / sqrt (fabs (M [i * n + i][q])) ;
    }

    for (int iteration = 0 ; iteration < MAX_DOUBLINGS && !converged ; iteration++)
    {
        memcpy (Z, M, sizeof (Lanes_t) * block) ;
        invert (n, Z) ;
        multiply (n, n, A, Z, AZ) ;
        multiply (n, n, C, Z, CZ) ;
        multiply (n, n, AZ, C, T) ;
        multiply (n, n, CZ, A, Q) ;

        converged = scaled_maximum (n, scale, T) <= 1e-2 * PIVOT_TOLERANCE ;

        for (size_t i = 0 ; i < block ; i++) { H [i] -= T [i] ; M [i] -= T [i] + Q [i] ; }

        multiply (n, n, AZ, A, T) ;
        multiply (n, n, CZ, C, Q) ;
        for (size_t i = 0 ; i < block ; i++) { A [i] = - T [i] ; C [i] = - Q [i] ; }
    }
    if (!converged) return 0 ;

    invert (n, H) ;
    pivot_block (s, m, j, k, cosine, H, X) ;
    invert (n, X) ;

    for (int i = 0 ; i < n ; i++)
        for (int q = 0 ; q < LANES ; q++) scale [i][q] = 1.0 / sqrt (fabs (X [i * n + i][q])) ;

    for (size_t i = 0 ; i < block ; i++) H [i] -= X [i] ;

    return scaled_maximum (n, scale, H) <= LIMIT_TOLERANCE ;
}

/* E = F + A B', where F may be NULL */

FORCE_INLINE void low_rank_sum
(
    int n, int rank, const Lanes_t *restrict F,
    const Lanes_t *restrict A, const Lanes_t *restrict B, Lanes_t *restrict E
)
{
    for (int c = 0 ; c < n ; c++)
        for (int r = 0 ; r < n ; r++)
        {
            Lanes_t sum = F != NULL ? F [c * n + r] : A [0] * 0.0 ;
            for (int q = 0 ; q < rank ; q++) sum += A [q * n + r] * B [q * n + c] ;
            E [c * n + r] = sum ;
        }
}

/* Memory for the pivots */

static Lanes_t *reserve (SpectralSolver_t *s, size_t count)
{
    if (count > s->NFree)
    {
        size_t size = count > 4096u ? count : 4096u ;

        if ((s->Free = NEW (Lanes_t, size)) == NULL) { s->NFree = 0 ; return NULL ; }

        s->PivotStorage [s->NPivots++] = s->Free ;
        s->NFree = size ;
    }
    Lanes_t *memory = s->Free ;
    s->Free  += count ;
    s->NFree -= count ;
    return memory ;
}

/* Pivots of a group of frequencies. same [j] tells if the coefficients of the
 * row j are the ones of the row before. If limit is 0 all the blocks are
 * stored. W is a work space with 11 blocks. The result is 0 if the memory is not
 * enough, -1 if the check of the low rank pivots fails. */

FORCE_INLINE int eliminate_body
(
    SpectralSolver_t *s, const Model_t *m, int k, const double *restrict cosine,
    const char *restrict same, int limit, Lanes_t *restrict W,
    Invert_t invert, Multiply_t multiply
)
{
    int n = s->NBlock, ns = s->NS, chunks = s->Stride / LANES ;
    int maximum = n / 3 < MAX_RANK ? n / 3 : MAX_RANK ;
    size_t block = (size_t) n * n, bytes = sizeof (Lanes_t) * block ;

    Lanes_t *F = s->Limit + (size_t) k * block ;
    Lanes_t *now = W, *before = W + block, *E = W + 2 * block ;
    Lanes_t scale [MAX_BLOCK], A [MAX_RANK * MAX_BLOCK], B [MAX_RANK * MAX_BLOCK] ;

    int  state = limit ? 0 : 2 ;    /* 0: F not known, 1: known, 2: not used any more */
    int  rank  = -1 ;               /* of the row before */

    for (int j = 0 ; j < ns ; j++)
    {
        size_t at = (size_t) j * chunks + k ;

        if (state == 1 && !same [j]) state = 2 ;

        if (state == 0 && same [j] && j + 8 < ns)
        {
            state = limit_body (s, m, j, k, cosine, F, E, invert, multiply) ? 1 : 2 ;

            for (int i = 0 ; i < n ; i++)
                for (int q = 0 ; q < LANES ; q++) scale [i][q] = 1.0 / sqrt (fabs (F [i * n + i][q])) ;
        }

        int last = j + 1 == ns || !same [j + 1] ;

        if (state == 1 && rank >= 0)
        {
            /* X = F + A B' in the row before gives, in this one,
             *
             *    F + V K^-1 (F'U B)'     V = F L A     K = I - (U B)' V          */

            const double *lower = s->Lower + (size_t) j * n, *upper = s->Upper + ((size_t) j - 1) * n ;
            Lanes_t V [MAX_RANK * MAX_BLOCK], G [MAX_RANK * MAX_BLOCK], K [MAX_RANK * MAX_RANK], y [MAX_BLOCK] ;

            if (last) low_rank_sum (n, rank, F, A, B, before) ;

            for (int q = 0 ; q < rank ; q++)
            {
                for (int i = 0 ; i < n ; i++) { y [i] = lower [i] * A [q * n + i] ; G [q * n + i] = upper [i] * B [q * n + i] ; }
                multiply (n, 1, F, y, V + q * n) ;
            }
            for (int q = 0 ; q < rank ; q++)
                for (int p = 0 ; p < rank ; p++)
                {
                    Lanes_t sum = V [0] * 0.0 + (p == q ? 1.0 : 0.0) ;
                    for (int i = 0 ; i < n ; i++) sum -= G [p * n + i] * V [q * n + i] ;
                    K [q * rank + p] = sum ;
                }
            if (rank > 0) invert (rank, K) ;

            for (int q = 0 ; q < rank ; q++)
                for (int i = 0 ; i < n ; i++)
                {
                    Lanes_t a = V [i] * K [q * rank], b = F [i * n] * G [q * n] ;
                    for (int p = 1 ; p < rank ; p++) a += V [p * n + i] * K [q * rank + p] ;
                    for (int r = 1 ; r < n ; r++)    b += F [i * n + r] * G [q * n + r] ;
                    A [q * n + i] = a ;
                    B [q * n + i] = b ;
                }

            if (last)
            {
                /* Compare with the pivot that comes from the row before */

                pivot_block (s, m, j, k, cosine, before, now) ;
                invert (n, now) ;
                low_rank_sum (n, rank, F, A, B, E) ;
                for (size_t i = 0 ; i < block ; i++) E [i] -= now [i] ;

                if (!(scaled_maximum (n, scale, E) <= LIMIT_TOLERANCE)) return -1 ;

                memcpy (before, now, bytes) ;
            }
            else if (rank > 0 && j % 8 == 0)
            {
                /* The rank decreases along S */

                low_rank_sum (n, rank, NULL, A, B, E) ;
                int less = compress_body (n, rank - 1, scale, E, V, G) ;

                if (less >= 0)
                {
                    rank = less ;
                    memcpy (A, V, sizeof (Lanes_t) * (size_t) (rank * n)) ;
                    memcpy (B, G, sizeof (Lanes_t) * (size_t) (rank * n)) ;
                }
            }
        }
        else
        {
            /* The pivot of the row before is in before */

            pivot_block (s, m, j, k, cosine, j > 0 ? before : NULL, now) ;
            invert (n, now) ;

            rank = -1 ;
            if (state == 1)
            {
                for (size_t i = 0 ; i < block ; i++) E [i] = now [i] - F [i] ;
                rank = compress_body (n, maximum, scale, E, A, B) ;
            }
            memcpy (before, now, bytes) ;
        }
        Lanes_t *P = reserve (s, rank < 0 ? block : (size_t) (2 * rank * n + 1)) ;
        if (P == NULL) return 0 ;

        s->Pivot [at] = P ;
        s->Rank  [at] = rank ;

        if (rank < 0) memcpy (P, now, bytes) ;
        else
        {
            memcpy (P,            A, sizeof (Lanes_t) * (size_t) (rank * n)) ;
            memcpy (P + rank * n, B, sizeof (Lanes_t) * (size_t) (rank * n)) ;
        }
    }
    return 1 ;
}

/* The solution of A x(i+1) = p + R x(i), where R is diagonal, changes by
 *
 *    x(m) - x(0) = (I + M + ... + M^(m-1)) A^-1 r      M = A^-1 R
 *
 * after m steps, where r = p + R x(0) - A x(0). The sum is obtained by repeated
 * squaring. A is overwritten by the matrix that multiplies r. */

FORCE_INLINE void propagator_body
    (int n, int steps, const double *restrict rates, Lanes_t *restrict A, Lanes_t *restrict W,
     Invert_t invert, Multiply_t multiply)
{
    size_t block = (size_t) n * n ;
    Lanes_t *M = W, *P = W + block, *S = W + 2 * block, *T = W + 3 * block, *t ;

    invert (n, A) ;

    for (int c = 0 ; c < n ; c++)
        for (int i = 0 ; i < n ; i++)
        {
            M [c * n + i] = P [c * n + i] = A [c * n + i] * rates [c] ;
            S [c * n + i] = A [0] * 0.0 + (i == c ? 1.0 : 0.0) ;
        }

    int bit = 1 ;
    while (bit <= steps / 2) bit *= 2 ;

    for (bit /= 2 ; bit > 0 ; bit /= 2)
    {
        /* S(2i) = S(i) + M^i S(i)      M^2i = M^i M^i */

        multiply (n, n, P, S, T) ;
        for (size_t i = 0 ; i < block ; i++) S [i] += T [i] ;
        multiply (n, n, P, P, T) ; t = P ; P = T ; T = t ;

        if (steps & bit)
        {
            multiply (n, n, M, S, T) ; t = S ; S = T ; T = t ;
            for (int i = 0 ; i < n ; i++) S [i * n + i] += 1.0 ;
            multiply (n, n, M, P, T) ; t = P ; P = T ; T = t ;
        }
    }
    multiply (n, n, S, A, T) ;
    memcpy (A, T, block * sizeof (Lanes_t)) ;
}

/* V is [Layers x NS x Stride] */

FORCE_INLINE void propagate_body (const SpectralSolver_t *s, double *restrict V, Multiply_t multiply)
{
    int n = s->Layers ;
    size_t groups = (size_t) s->NS * s->Stride / LANES ;
    Lanes_t *base = (Lanes_t *) V ;

    for (size_t g = 0 ; g < groups ; g++)
    {
        Lanes_t in [MAX_BLOCK], out [MAX_BLOCK] ;
        in [0] = base [g] ;
        for (int l = 1 ; l < n ; l++) in [l] = base [l * groups + g] ;
        multiply (n, 1, s->Propagator + g * n * n, in, out) ;
        for (int l = 0 ; l < n ; l++) base [l * groups + g] = out [l] ;
    }
}

/* Sums and differences of mirrored lines */

FORCE_INLINE void mirror_body (int n, int stride, const double *restrict in, double *restrict out)
{
    int half = (n + 1) / 2, odd = n / 2 ;
    for (int j = 0 ; j < odd ; j++)
    {
        const double *a = in + (size_t) j * stride, *b = in + (size_t) (n - 1 - j) * stride ;
        double *restrict e = out + (size_t) j * stride, *restrict o = out + (size_t) (half + j) * stride ;
        #pragma omp simd
        for (int i = 0 ; i < stride ; i++) { e [i] = a [i] + b [i] ; o [i] = a [i] - b [i] ; }
    }
    if (half > odd)
        memcpy (out + (size_t) odd * stride, in + (size_t) odd * stride, sizeof (double) * (size_t) stride) ;
}

FORCE_INLINE void unmirror_body (int n, int stride, const double *restrict in, double *restrict out)
{
    int half = (n + 1) / 2, odd = n / 2 ;
    for (int j = 0 ; j < odd ; j++)
    {
        const double *e = in + (size_t) j * stride, *o = in + (size_t) (half + j) * stride ;
        double *restrict a = out + (size_t) j * stride, *restrict b = out + (size_t) (n - 1 - j) * stride ;
        #pragma omp simd
        for (int i = 0 ; i < stride ; i++) { a [i] = e [i] + o [i] ; b [i] = e [i] - o [i] ; }
    }
    if (half > odd)
        memcpy (out + (size_t) odd * stride, in + (size_t) odd * stride, sizeof (double) * (size_t) stride) ;
}

/* r = b - A x in the transformed space, without the correction of the first and
 * last interface. Vectors are [NBlock x NS x Stride] */

FORCE_INLINE void modal_residual_body
    (const SpectralSolver_t *s, const double *cosine, const double *side,
     const double *restrict b, const double *restrict x, double *restrict r)
{
    int n = s->NBlock, nl = s->Layers, ns = s->NS, stride = s->Stride ;
    size_t block = (size_t) ns * stride ;

    for (int i = 0 ; i < n ; i++)
        for (int j = 0 ; j < ns ; j++)
        {
            /* the lines of a separable problem are frequencies along S */

            int line = s->Separable ? 2 : j ;
            size_t first = i * block + (size_t) j * stride ;
            const double *vertical = s->Model.Vertical + (size_t) line * n * n + i ;
            const double *self = x + first ;
            const double *other = s->NComponents == 1 ? self : x + (size_t) ((i + nl) % n) * block + (size_t) j * stride ;
            double *restrict out = r + first ;
            double diagonal = s->Model.Diagonal [line * n + i] ;
            double along    = s->Model.Along    [line * nl + i % nl] ;

            if (s->Separable) diagonal += s->Upper [line * n + i] * side [j] ;

            #pragma omp simd
            for (int k = 0 ; k < stride ; k++)
                out [k] = b [first + k] - diagonal * self [k] - along * cosine [k] * other [k] ;

            for (int c = 0 ; c < n ; c++)
            {
                double value = vertical [c * n] ;
                const double *v = x + c * block + (size_t) j * stride ;
                if (value == 0.0) continue ;
                #pragma omp simd
                for (int k = 0 ; k < stride ; k++) out [k] -= value * v [k] ;
            }
            for (int d = -1 ; d <= 1 ; d += 2)
            {
                if (s->Separable || j + d < 0 || j + d >= ns) continue ;
                double value = (d < 0 ? s->Lower : s->Upper) [j * n + i] ;
                const double *v = self + d * stride ;
                #pragma omp simd
                for (int k = 0 ; k < stride ; k++) out [k] -= value * v [k] ;
            }
        }
}

/* The kernels are compiled for several instruction sets and the best one is
 * selected at run time, so that the binary remains portable. */

typedef struct
{
    void (*Residual)    (const SpectralSolver_t *, const double *restrict) ;
    void (*Fold)        (const SpectralSolver_t *, int) ;
    void (*Unfold)      (const SpectralSolver_t *, int, Progress_t *) ;
    void (*Invert)      (int, Lanes_t *restrict) ;
    int  (*Eliminate)   (SpectralSolver_t *, const Model_t *, int, const double *restrict,
                         const char *restrict, int, Lanes_t *restrict) ;
    void (*Tridiagonal) (const SpectralSolver_t *, double *restrict) ;
    void (*Condense)    (const SpectralSolver_t *, int, Lanes_t *restrict, double *restrict, double *restrict) ;
    void (*Vertical)    (const SpectralSolver_t *, double *restrict) ;
    void (*Power)       (int, int, const double *restrict, Lanes_t *restrict, Lanes_t *restrict) ;
    void (*Propagate)   (const SpectralSolver_t *, double *restrict) ;
    void (*Mirror)      (int, int, const double *restrict, double *restrict) ;
    void (*Unmirror)    (int, int, const double *restrict, double *restrict) ;
    void (*ModalResidual) (const SpectralSolver_t *, const double *, const double *,
                           const double *restrict, const double *restrict, double *restrict) ;

} Kernels_t ;

#define KERNELS(suffix, attributes)                                                   \
    attributes static void residual_##suffix                                          \
        (const SpectralSolver_t *s, const double *restrict b) { residual_body (s, b) ; } \
    attributes static void fold_##suffix                                              \
        (const SpectralSolver_t *s, int component) { fold_body (s, component) ; }     \
    attributes static void unfold_##suffix                                            \
        (const SpectralSolver_t *s, int component, Progress_t *progress)              \
    { unfold_body (s, component, progress) ; }                                        \
    attributes static void invert_##suffix (int n, Lanes_t *restrict A)               \
    { invert_body (n, A) ; }                                                          \
    attributes static void multiply_##suffix                                          \
        (int n, int columns, const Lanes_t *restrict A, const Lanes_t *restrict B,    \
         Lanes_t *restrict C)                                                         \
    { multiply_body (n, columns, A, B, C) ; }                                         \
    attributes static int eliminate_##suffix                                          \
        (SpectralSolver_t *s, const Model_t *m, int k, const double *restrict cosine, \
         const char *restrict same, int limit, Lanes_t *restrict W)                   \
    { return eliminate_body (s, m, k, cosine, same, limit, W,                         \
                             invert_##suffix, multiply_##suffix) ; }                  \
    attributes static void pivot_##suffix                                             \
        (const SpectralSolver_t *s, int j, int k,                                     \
         const Lanes_t *restrict in, Lanes_t *restrict out)                           \
    { pivot_vector (s, j, k, in, out) ; }                                             \
    attributes static void tridiagonal_##suffix                                       \
        (const SpectralSolver_t *s, double *restrict V)                    \
    { tridiagonal_body (s, V, pivot_##suffix) ; }                                     \
    attributes static void condense_##suffix                                          \
        (const SpectralSolver_t *s, int k, Lanes_t *restrict X,                       \
         double *restrict even, double *restrict odd)                                 \
    { condense_body (s, k, X, even, odd, pivot_##suffix) ; }                          \
    attributes static void vertical_##suffix                                          \
        (const SpectralSolver_t *s, double *restrict V) { vertical_body (s, V) ; }    \
    attributes static void power_##suffix                                             \
        (int n, int steps, const double *restrict rates,                              \
         Lanes_t *restrict A, Lanes_t *restrict W)                                    \
    { propagator_body (n, steps, rates, A, W, invert_##suffix, multiply_##suffix) ; } \
    attributes static void propagate_##suffix                                         \
        (const SpectralSolver_t *s, double *restrict V)          \
    { propagate_body (s, V, multiply_##suffix) ; }                                    \
    attributes static void mirror_##suffix                                            \
        (int n, int stride, const double *restrict in, double *restrict out)          \
    { mirror_body (n, stride, in, out) ; }                                            \
    attributes static void unmirror_##suffix                                          \
        (int n, int stride, const double *restrict in, double *restrict out)          \
    { unmirror_body (n, stride, in, out) ; }                                          \
    attributes static void modal_residual_##suffix                                    \
        (const SpectralSolver_t *s, const double *cosine, const double *side,         \
         const double *restrict b, const double *restrict x, double *restrict r)      \
    { modal_residual_body (s, cosine, side, b, x, r) ; }                              \
    static const Kernels_t kernels_##suffix =                                         \
    {                                                                                 \
        residual_##suffix, fold_##suffix, unfold_##suffix, invert_##suffix,           \
        eliminate_##suffix,                                                           \
        tridiagonal_##suffix, condense_##suffix, vertical_##suffix,                   \
        power_##suffix, propagate_##suffix, mirror_##suffix, unmirror_##suffix,        \
        modal_residual_##suffix                                                       \
    } ;

KERNELS (generic, )

#if defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
#define X86_DISPATCH
KERNELS (avx2,   __attribute__((target ("avx2,fma"))))
KERNELS (avx512, __attribute__((target ("avx512f,avx2,fma,prefer-vector-width=512"))))
#endif

static const Kernels_t *select_kernels (void)
{
#ifdef X86_DISPATCH
    if (__builtin_cpu_supports ("avx512f")) return &kernels_avx512 ;
    if (__builtin_cpu_supports ("avx2") && __builtin_cpu_supports ("fma")) return &kernels_avx2 ;
#endif
    return &kernels_generic ;
}

/******************************************************************************/
/*                          Structure of the matrix                           */
/******************************************************************************/

/* Fills Offset, Lines and Storage */

static Error_t read_matrix
    (SpectralSolver_t *s, const LUIndex_t *colptr, const LUIndex_t *rowind, const double *values)
{
    long size = (long) s->Size ;
    int  columns = s->Columns, lines = s->Layers * s->Rows ;

    /* Transposed access: value of A (row, row + offset) */

    s->NOffsets = 0 ;
    long previous = 0 ;

    for (long j = 0 ; j < size ; j++)
        for (LUIndex_t e = colptr [j] ; e < colptr [j+1] ; e++)
        {
            long offset = j - rowind [e] ;
            if (s->NOffsets > 0 && offset == previous) continue ;
            previous = offset ;
            int o = 0 ;
            while (o < s->NOffsets && s->Offset [o] != offset) o++ ;
            if (o < s->NOffsets) continue ;
            if (o == MAX_OFFSETS) return TDICE_FAILURE ;
            s->Offset [s->NOffsets++] = offset ;
        }

    int no = s->NOffsets ;
    s->Lines   = NEW (double *, (size_t) lines * no) ;
    s->Storage = NEW (double *, (size_t) lines * no) ;
    double *dense = NEW (double, (size_t) no * s->Size) ;
    if (!s->Lines || !s->Storage || !dense) { free (dense) ; return TDICE_FAILURE ; }

    for (long j = 0 ; j < size ; j++)
        for (LUIndex_t e = colptr [j] ; e < colptr [j+1] ; e++)
        {
            long offset = j - rowind [e] ;
            int o = 0 ;
            while (s->Offset [o] != offset) o++ ;
            dense [(size_t) o * s->Size + (size_t) rowind [e]] += values [e] ;
        }

    Error_t result = TDICE_SUCCESS ;

    for (int o = 0 ; o < no && result == TDICE_SUCCESS ; o++)
        for (int line = 0 ; line < lines ; line++)
        {
            const double *source = dense + (size_t) o * s->Size + (size_t) line * columns ;

            int zero = 1 ;
            for (int c = 0 ; c < columns && zero ; c++) zero = source [c] == 0.0 ;
            if (zero) continue ;

            /* most lines are equal to one of the last ones */

            double *found = NULL ;
            for (int k = s->NStorage - 1 ; k >= 0 && k >= s->NStorage - 6 && !found ; k--)
                if (memcmp (s->Storage [k], source, sizeof (double) * (size_t) columns) == 0)
                    found = s->Storage [k] ;

            if (found == NULL)
            {
                found = NEW (double, columns) ;
                if (found == NULL) { result = TDICE_FAILURE ; break ; }
                memcpy (found, source, sizeof (double) * (size_t) columns) ;
                s->Storage [s->NStorage++] = found ;
            }
            s->Lines [(size_t) line * no + o] = found ;
        }

    free (dense) ;
    return result ;
}

/* Destination of each diagonal of the matrix */

enum { OFFSET_DIAGONAL, OFFSET_VERTICAL, OFFSET_ROW, OFFSET_COLUMN } ;

static int classify_offset (const SpectralSolver_t *s, long offset, int *delta)
{
    long layer = (long) s->Rows * s->Columns ;

    if (offset == 0)              { *delta = 0 ; return OFFSET_DIAGONAL ; }
    if (labs (offset) == 1)       { *delta = (int) offset ; return OFFSET_COLUMN ; }
    if (labs (offset) == s->Columns) { *delta = (int) (offset / s->Columns) ; return OFFSET_ROW ; }
    if (offset % layer == 0)      { *delta = (int) (offset / layer) ; return OFFSET_VERTICAL ; }

    return -1 ;
}

/* Tries to describe the matrix with coefficients that are constant along T, or
 * that alternate between two values if there are two components. */

static int fit_model (SpectralSolver_t *s, Model_t *m)
{
    int nl = s->Layers, nq = s->NComponents, nt = s->NT, ns = s->NS, n = s->NBlock ;
    int no = s->NOffsets ;
    int type [MAX_OFFSETS], delta [MAX_OFFSETS] ;

    for (int o = 0 ; o < no ; o++)
        if ((type [o] = classify_offset (s, s->Offset [o], &delta [o])) < 0) return 0 ;

    int type_t = s->AlongRows ? OFFSET_ROW : OFFSET_COLUMN ;

#define LINE(l,r,o)  s->Lines [((size_t) (l) * s->Rows + (size_t) (r)) * no + (o)]
#define VALUE(t,o)   (s->AlongRows ? (LINE (l,t,o) ? LINE (l,t,o) [j] : 0.0)  \
                                   : (LINE (l,j,o) ? LINE (l,j,o) [t] : 0.0))
#define CLOSE(a,b)   (fabs ((a) - (b)) <= limit)

    for (int l = 0 ; l < nl ; l++)
        for (int j = 0 ; j < ns ; j++)
        {
            /* Rows 2 and 3 give the coefficients of the inner points */

            double diagonal [2] = {0, 0}, along = 0.0, limit = 0.0 ;
            int has_along = 0 ;

            for (int o = 0 ; o < no ; o++)
            {
                if (type [o] == OFFSET_DIAGONAL)
                {
                    diagonal [0] = VALUE (2,o) ;
                    diagonal [1] = VALUE (nq == 2 ? 3 : 2, o) ;
                }
                else if (type [o] == type_t)
                {
                    double value = VALUE (2,o) ;
                    if (has_along++ && value != along && fabs (value - along) > 1e-13 * fabs (along))
                        return 0 ;
                    along = value ;
                }
            }
            if (has_along == 1) return 0 ;

            limit = STRUCTURE_TOLERANCE * fmin (fabs (diagonal [0]), fabs (diagonal [1])) ;

            double extra = 0.0 ;

            for (int o = 0 ; o < no ; o++)
                if (type [o] == type_t)
                {
                    double end   = VALUE (delta [o] > 0 ? 0 : nt - 1, o) ;
                    double other = VALUE (delta [o] > 0 ? nt - 2 : 1, o) ;
                    if (nq == 1) { if (!CLOSE (end, along)) return 0 ; }
                    else         { if (!CLOSE (end, other)) return 0 ; extra = along - end ; }
                }

            if (nq == 2)
            {
                s->Delta [(size_t) l * ns + j] = extra ;
                if (fabs (extra) > limit) s->Corrected = 1 ;
            }

            for (int o = 0 ; o < no ; o++)
            {
                double inner [2] = {VALUE (2,o), VALUE (nq == 2 ? 3 : 2, o)} ;

                /* If T = rows, or for each distinct line, compare all the points */

                for (int t = 0 ; t < nt ; t++)
                {
                    double expected = inner [nq == 2 ? t & 1 : 0] ;
                    int    border   = t == 0 || t == nt - 1 ;

                    if (type [o] == type_t)
                    {
                        if ((delta [o] > 0 && t == nt - 1) || (delta [o] < 0 && t == 0)) expected = 0.0 ;
                        else if (nq == 2 && (t < 2 || t > nt - 3))
                            continue ;      /* checked above */
                    }
                    else if (type [o] == OFFSET_DIAGONAL)
                    {
                        if (nq == 1 && border) expected += along ;
                        if (nq == 2 && border) expected = 0.5 * expected + extra ;
                        if (nq == 2 && (t == 1 || t == nt - 2)) expected += extra ;
                    }
                    else if (nq == 2 && border) expected *= 0.5 ;

                    if (!CLOSE (VALUE (t,o), expected)) return 0 ;
                }

                for (int q = 0 ; q < nq ; q++)
                {
                    int b = q * nl + l ;

                    if (type [o] == OFFSET_DIAGONAL)
                        m->Diagonal [(size_t) j * n + b] = inner [q] ;

                    else if (type [o] == OFFSET_VERTICAL)
                    {
                        int l2 = l + delta [o] ;
                        if (l2 >= 0 && l2 < nl)
                            m->Vertical [((size_t) j * n + (size_t) (q * nl + l2)) * n + b] = inner [q] ;
                        else if (inner [q] != 0.0) return 0 ;
                    }
                    else if (type [o] != type_t)
                    {
                        if (delta [o] < 0) s->Lower [(size_t) j * n + b] = inner [q] ;
                        else               s->Upper [(size_t) j * n + b] = inner [q] ;
                    }
                }
            }
            m->Along [(size_t) j * nl + l] = along ;
        }
#undef LINE
#undef VALUE
#undef CLOSE

    return 1 ;
}

/******************************************************************************/
/*                                Transforms                                  */
/******************************************************************************/

/* Value of a frequency in a point of the direction T */

double spectral_wave (const SpectralSolver_t *s, int frequency, int t)
{
    double angle = s->NComponents == 1
                   ? M_PI * frequency * (t + 0.5) / s->NT
                   : M_PI * frequency * t / (s->NT - 1) ;
    return cos (angle) ;
}

int spectral_frequency (const SpectralSolver_t *s, int position)
{
    if (position < s->Even) return 2 * position ;

    position -= s->Odd ;

    return position >= 0 && position < s->Frequencies - s->Even ? 2 * position + 1 : 0 ;
}

static Error_t build_transforms (SpectralSolver_t *s)
{
    for (int c = 0 ; c < s->NComponents ; c++)
    {
        Component_t *q = s->Component + c ;
        int counts [2] = {s->Even, s->Frequencies - s->Even} ;

        for (int parity = 0 ; parity < 2 ; parity++)
        {
            int half = q->Half [parity], count = counts [parity] ;
            double *f = q->Forward [parity] = NEW (double, (size_t) half * count) ;
            double *b = q->Inverse [parity] = NEW (double, (size_t) half * count) ;
            if (f == NULL || b == NULL) return TDICE_FAILURE ;

            for (int k = 0 ; k < count ; k++)
            {
                int frequency = 2 * k + parity ;

                /* weight 1/2 for the first and last wall */

                double sum = 0.0 ;
                for (int j = 0 ; j < q->Count ; j++)
                {
                    double w = spectral_wave (s, frequency, q->Start + j * q->Step) ;
                    int half_cell = s->NComponents == 2 && c == 0 && (j == 0 || j == q->Count - 1) ;
                    sum += (half_cell ? 0.5 : 1.0) * w * w ;
                }

                /* the highest frequency is null in all the channels */

                double scale = sum > 1e-6 ? 1.0 / sum : 0.0 ;

                for (int j = 0 ; j < half ; j++)
                {
                    double w = spectral_wave (s, frequency, q->Start + j * q->Step) ;
                    f [j * count + k] = scale * w ;
                    b [j * count + k] = scale == 0.0 ? 0.0 : w ;
                }
                if (s->Corrected && q->Start < 2)
                {
                    int position = parity * s->Odd + k ;
                    double w = scale == 0.0 ? 0.0 : spectral_wave (s, frequency, q->Start) ;
                    double sign = c == 0 ? 1.0 : -1.0 ;
                    s->EdgeValue [(size_t) c * s->Stride + position] = sign * w ;
                    s->EdgeForce [(size_t) c * s->Stride + position] = sign * 2.0 * scale * w ;
                }
            }
        }
    }
    return TDICE_SUCCESS ;
}

/* Modes = transform of the residual */

static void transform_forward (SpectralSolver_t *s, const Kernels_t *kernels)
{
    int counts [2] = {s->Even, s->Frequencies - s->Even} ;

    for (int c = 0 ; c < s->NComponents ; c++)
    {
        const Component_t *q = s->Component + c ;
        double *modes = s->Modes + (size_t) c * s->Layers * s->NS * s->Stride ;

        kernels->Fold (s, c) ;

        for (int p = 0 ; p < 2 ; p++)
        {
            double *out = modes + p * s->Odd ;
            int half = q->Half [p] ;

            if (!s->AlongRows)
                cblas_dgemm (CblasRowMajor, CblasNoTrans, CblasNoTrans,
                             s->Layers * s->NS, counts [p], half, 1.0, s->Folded [p], half,
                             q->Forward [p], counts [p], 0.0, out, s->Stride) ;
            else
                for (int l = 0 ; l < s->Layers ; l++)
                    cblas_dgemm (CblasRowMajor, CblasTrans, CblasNoTrans,
                                 s->NS, counts [p], half, 1.0,
                                 s->Folded [p] + (size_t) l * half * s->NS, s->NS,
                                 q->Forward [p], counts [p], 0.0,
                                 out + (size_t) l * s->NS * s->Stride, s->Stride) ;
        }
    }
}

/* Solution += inverse transform of Modes */

static Progress_t transform_backward (SpectralSolver_t *s, const Kernels_t *kernels)
{
    int counts [2] = {s->Even, s->Frequencies - s->Even} ;
    Progress_t progress = {0.0, 0.0, 0.0} ;

    for (int c = 0 ; c < s->NComponents ; c++)
    {
        const Component_t *q = s->Component + c ;
        const double *modes = s->Modes + (size_t) c * s->Layers * s->NS * s->Stride ;

        for (int p = 0 ; p < 2 ; p++)
        {
            const double *in = modes + p * s->Odd ;
            int half = q->Half [p] ;

            if (!s->AlongRows)
                cblas_dgemm (CblasRowMajor, CblasNoTrans, CblasTrans,
                             s->Layers * s->NS, half, counts [p], 1.0, in, s->Stride,
                             q->Inverse [p], counts [p], 0.0, s->Folded [p], half) ;
            else
                for (int l = 0 ; l < s->Layers ; l++)
                    cblas_dgemm (CblasRowMajor, CblasNoTrans, CblasTrans,
                                 half, s->NS, counts [p], 1.0, q->Inverse [p], counts [p],
                                 in + (size_t) l * s->NS * s->Stride, s->Stride, 0.0,
                                 s->Folded [p] + (size_t) l * half * s->NS, s->NS) ;
        }
        kernels->Unfold (s, c, &progress) ;
    }
    return progress ;
}

/******************************************************************************/
/*                          Block tridiagonal systems                         */
/******************************************************************************/

/* Block elimination along S. A group of frequencies whose low rank pivots are not
 * accurate is eliminated again with all the blocks */

static Error_t eliminate (SpectralSolver_t *s, const Model_t *m, const Kernels_t *kernels)
{
    int n = s->NBlock, nl = s->Layers, ns = s->NS, chunks = s->Stride / LANES ;
    size_t block = (size_t) n * n ;

    /* The memory of a group may be reserved twice, if the first time it fails */

    s->Pivot        = NEW (Lanes_t *, (size_t) ns * chunks) ;
    s->Rank         = NEW (int,       (size_t) ns * chunks) ;
    s->PivotStorage = NEW (Lanes_t *, (size_t) ns * chunks * 2u) ;
    s->Limit        = NEW (Lanes_t,   block * (size_t) chunks) ;

    double  *cosine = NEW (double, s->Stride) ;
    char    *same   = NEW (char, ns) ;
    Lanes_t *W      = NEW (Lanes_t, block * 11u) ;

    Error_t result = s->Pivot && s->Rank && s->PivotStorage && s->Limit && cosine && same && W

        ? TDICE_SUCCESS : TDICE_FAILURE ;

    for (int k = 0 ; k < s->Stride && result == TDICE_SUCCESS ; k++)
    {
        int frequency = spectral_frequency (s, k) ;
        cosine [k] = 2.0 * cos (M_PI * frequency / (s->NComponents == 1 ? s->NT : s->NT - 1)) ;
    }

    for (int j = 2 ; j < ns && result == TDICE_SUCCESS ; j++)
    {
        const double *diagonal = m->Diagonal + (size_t) j * n ;
        const double *vertical = m->Vertical + (size_t) j * block ;
        const double *along    = m->Along    + (size_t) j * nl ;
        const double *lower    = s->Lower    + (size_t) j * n ;
        const double *upper    = s->Upper    + ((size_t) j - 1) * n ;

        same [j] =
               !memcmp (diagonal, diagonal - n,     sizeof (double) * (size_t) n)
            && !memcmp (vertical, vertical - block, sizeof (double) * block)
            && !memcmp (along,    along    - nl,    sizeof (double) * (size_t) nl)
            && !memcmp (lower,    lower    - n,     sizeof (double) * (size_t) n)
            && !memcmp (upper,    upper    - n,     sizeof (double) * (size_t) n) ;
    }

    for (int k = 0 ; k < chunks && result == TDICE_SUCCESS ; k++)
    {
        int done = kernels->Eliminate (s, m, k, cosine, same, 1, W) ;

        if (done < 0) done = kernels->Eliminate (s, m, k, cosine, same, 0, W) ;

        if (done == 0) result = TDICE_FAILURE ;
    }

    free (cosine) ;
    free (same) ;
    free (W) ;
    return result ;
}

/******************************************************************************/
/*                    Coefficients constant in both directions                */
/******************************************************************************/

/* Same as above for the direction S. If it applies, only tridiagonal systems
 * along the layers are left. */

static int fit_separable (const SpectralSolver_t *s, const Model_t *m)
{
    int nl = s->Layers, ns = s->NS ;

    if (s->NComponents != 1 || ns < 4) return 0 ;

    size_t block = (size_t) nl * nl ;
    const double *diagonal = m->Diagonal + 2 * nl, *vertical = m->Vertical + 2 * block ;
    const double *along = m->Along + 2 * nl, *side = s->Upper + 2 * nl ;

    for (int j = 0 ; j < ns ; j++)
        for (int l = 0 ; l < nl ; l++)
        {
            size_t i = (size_t) j * nl + l ;
            double limit = STRUCTURE_TOLERANCE * fabs (diagonal [l]) ;
            int first = j == 0, last = j == ns - 1 ;

            if (   fabs (m->Diagonal [i] - diagonal [l] - (first || last ? side [l] : 0.0)) > limit
                || fabs (m->Along [i] - along [l]) > limit
                || fabs (s->Lower [i] - (first ? 0.0 : side [l])) > limit
                || fabs (s->Upper [i] - (last  ? 0.0 : side [l])) > limit) return 0 ;

            for (int c = 0 ; c < nl ; c++)
            {
                double value = m->Vertical [(size_t) j * block + (size_t) c * nl + l] ;
                if (fabs (value - vertical [c * nl + l]) > limit) return 0 ;
                if (abs (c - l) != 1 && value != 0.0)             return 0 ;
            }
        }
    return 1 ;
}

/* If rates is not NULL, prepares the solution after many steps */

static Error_t build_separable
    (SpectralSolver_t *s, const Model_t *m, const double *rates, int steps, const Kernels_t *kernels)
{
    int nl = s->Layers, ns = s->NS, stride = s->Stride ;
    int counts [2] = {(ns + 1) / 2, ns / 2} ;

    s->Below  = NEW (double, nl) ;
    s->Above  = NEW (double, nl) ;
    s->PivotZ = NEW (double, (size_t) nl * ns * stride) ;
    if (!s->Below || !s->Above || !s->PivotZ) return TDICE_FAILURE ;

    for (int p = 0 ; p < 2 ; p++)
    {
        int n = counts [p] ;
        double *f = s->ForwardS [p] = NEW (double, (size_t) n * n) ;
        double *b = s->InverseS [p] = NEW (double, (size_t) n * n) ;
        if (f == NULL || b == NULL) return TDICE_FAILURE ;

        for (int k = 0 ; k < n ; k++)
        {
            int frequency = 2 * k + p ;
            for (int j = 0 ; j < n ; j++)
            {
                double w = cos (M_PI * frequency * (j + 0.5) / ns) ;
                f [k * n + j] = w * (frequency == 0 ? 1.0 : 2.0) / ns ;
                b [j * n + k] = w ;
            }
        }
    }

    const double *vertical = m->Vertical + 2 * (size_t) nl * nl ;

    double *rest = NEW (double, (size_t) ns * stride), *wave_t = NEW (double, stride) ;
    if (rest == NULL || wave_t == NULL) { free (rest) ; free (wave_t) ; return TDICE_FAILURE ; }

    for (int k = 0 ; k < stride ; k++)
    {
        double wave = sin (0.5 * M_PI * spectral_frequency (s, k) / s->NT) ;
        wave_t [k] = wave * wave ;
    }

    for (int l = 0 ; l < nl ; l++)
    {
        double side = s->Upper [2 * nl + l], along = m->Along [2 * nl + l] ;
        double diagonal = m->Diagonal [2 * nl + l] ;

        s->Below [l] = l > 0      ? vertical [(l - 1) * nl + l] : 0.0 ;
        s->Above [l] = l < nl - 1 ? vertical [(l + 1) * nl + l] : 0.0 ;

        double below = s->Below [l], above = s->Above [l] ;

        /* The diagonal minus the conductances is much smaller than both, and it
         * decides the slowest changes. The pivot is written as
         *
         *    pivot = rest - above     rest = excess - below rest' / pivot'
         *
         * where ' is the layer below, and excess is the sum of the row for that
         * frequency. All the terms are positive: no digits are lost. */

        double excess = (double) (  (long double) diagonal + below + above
                                  + 2.0L * side + 2.0L * along) ;

        double *pivot = s->PivotZ + (size_t) l * ns * stride ;

        for (int j = 0 ; j < ns ; j++)
        {
            int fs = j < counts [0] ? 2 * j : 2 * (j - counts [0]) + 1 ;
            double wave_s = sin (0.5 * M_PI * fs / ns) ;
            double base   = excess - 4.0 * side * wave_s * wave_s ;

            #pragma omp simd
            for (int k = 0 ; k < stride ; k++)
            {
                double value = base - 4.0 * along * wave_t [k] ;
                if (l > 0) value -= below * rest [j * stride + k] * pivot [k - (long) ns * stride] ;
                rest [j * stride + k] = value ;
                pivot [k] = 1.0 / (value - above) ;
            }
            pivot += stride ;
        }
    }
    free (rest) ;
    free (wave_t) ;
    s->Separable = 1 ;

    if (steps == 0) return TDICE_SUCCESS ;

    size_t block = (size_t) nl * nl ;
    double  *rate = NEW (double, nl) ;
    Lanes_t *work = NEW (Lanes_t, 4 * block) ;
    Lanes_t *P    = s->Propagator = NEW (Lanes_t, block * ns * (stride / LANES)) ;
    Error_t result = rate && work && P ? TDICE_SUCCESS : TDICE_FAILURE ;

    for (int l = 0 ; l < nl && result == TDICE_SUCCESS ; l++)

        rate [l] = rates [(size_t) l * s->Rows * s->Columns] ;

    for (int j = 0 ; j < ns && result == TDICE_SUCCESS ; j++)
    {
        int fs = j < counts [0] ? 2 * j : 2 * (j - counts [0]) + 1 ;
        double cs = 2.0 * cos (M_PI * fs / ns) ;

        for (int k = 0 ; k < stride ; k += LANES, P += block)
        {
            for (int i = 0 ; i < LANES ; i++)
            {
                int ft = spectral_frequency (s, k + i) ;
                double ct = 2.0 * cos (M_PI * ft / s->NT) ;

                for (int l = 0 ; l < nl ; l++)
                {
                    P [l * nl + l][i] = m->Diagonal [2 * nl + l] + cs * s->Upper [2 * nl + l]
                                      + ct * m->Along [2 * nl + l] ;
                    if (l > 0)      P [(l - 1) * nl + l][i] = s->Below [l] ;
                    if (l < nl - 1) P [(l + 1) * nl + l][i] = s->Above [l] ;
                }
            }
            kernels->Power (nl, steps, rate, P, work) ;
        }
    }
    free (rate) ;
    free (work) ;
    return result ;
}

/* Checks that the rates (capacity / step time) are constant in each layer */

static int uniform_rates (const SpectralSolver_t *s, const double *rates)
{
    size_t layer = (size_t) s->Rows * s->Columns ;

    for (int l = 0 ; l < s->Layers ; l++)
    {
        const double *rate = rates + l * layer ;
        for (size_t i = 1 ; i < layer ; i++)
            if (fabs (rate [i] - rate [0]) > STRUCTURE_TOLERANCE * fabs (rate [0])) return 0 ;
    }
    return 1 ;
}

/* Transforms of a layer along S. in is overwritten by the result */

static void transform_side
    (SpectralSolver_t *s, const Kernels_t *kernels, int inverse, double *in, double *out)
{
    int ns = s->NS, stride = s->Stride, counts [2] = {(ns + 1) / 2, ns / 2} ;
    size_t second = (size_t) counts [0] * stride ;

    if (!inverse) kernels->Mirror (ns, stride, in, out) ;

    double *from = inverse ? in : out, *to = inverse ? out : in ;
    double **matrix = inverse ? s->InverseS : s->ForwardS ;

    for (int p = 0 ; p < 2 ; p++)
        cblas_dgemm (CblasRowMajor, CblasNoTrans, CblasNoTrans, counts [p], stride, counts [p],
                     1.0, matrix [p], counts [p], from + p * second, stride,
                     0.0, to + p * second, stride) ;

    if (inverse) kernels->Unmirror (ns, stride, out, in) ;
}

static void solve_separable (SpectralSolver_t *s, const Kernels_t *kernels)
{
    size_t layer = (size_t) s->NS * s->Stride ;

    for (int l = 0 ; l < s->Layers ; l++)
        transform_side (s, kernels, 0, s->Modes + l * layer, s->Modes2) ;

    if (s->Propagator != NULL) kernels->Propagate (s, s->Modes) ;
    else                       kernels->Vertical  (s, s->Modes) ;

    for (int l = 0 ; l < s->Layers ; l++)
        transform_side (s, kernels, 1, s->Modes + l * layer, s->Modes2) ;
}

/******************************************************************************/
/*                    First and last interface (Woodbury)                     */
/******************************************************************************/

/* A = A0 + sum of delta z z', where z is the difference between the first two
 * points (or the last two). With y = z' x:
 *
 *    x = A0^-1 (b - z delta y)       (I + z' A0^-1 z delta) y = z' A0^-1 b
 *
 * Even and odd frequencies are independent because of the mirror symmetry. */

/* y [parity][layer x S] = z' V */

static void edge_values (const SpectralSolver_t *s, const double *V, double *y)
{
    int nl = s->Layers, ns = s->NS, unknowns = nl * ns ;

    for (int i = 0 ; i < unknowns ; i++)
    {
        const double *wall  = V + (size_t) i * s->Stride ;
        const double *fluid = V + (size_t) (unknowns + i) * s->Stride ;
        const double *a = s->EdgeValue, *b = s->EdgeValue + s->Stride ;
        double even = 0.0, odd = 0.0 ;

        #pragma omp simd reduction(+:even)
        for (int k = 0 ; k < s->Even ; k++) even += a [k] * wall [k] + b [k] * fluid [k] ;
        #pragma omp simd reduction(+:odd)
        for (int k = s->Odd ; k < s->Stride ; k++) odd += a [k] * wall [k] + b [k] * fluid [k] ;

        y [i]            = even ;
        y [unknowns + i] = odd ;
    }
}

/* V = z delta y */

static void edge_forces (const SpectralSolver_t *s, const double *y, double *V)
{
    int unknowns = s->Layers * s->NS ;

    for (int i = 0 ; i < unknowns ; i++)
    {
        double *wall  = V + (size_t) i * s->Stride ;
        double *fluid = V + (size_t) (unknowns + i) * s->Stride ;
        const double *a = s->EdgeForce, *b = s->EdgeForce + s->Stride ;
        double even = s->Delta [i] * y [i], odd = s->Delta [i] * y [unknowns + i] ;

        #pragma omp simd
        for (int k = 0 ; k < s->Even ; k++) { wall [k] = a [k] * even ; fluid [k] = b [k] * even ; }
        #pragma omp simd
        for (int k = s->Odd ; k < s->Stride ; k++) { wall [k] = a [k] * odd ; fluid [k] = b [k] * odd ; }
    }
}

/* Inverses of the two dense Woodbury matrices */

static Error_t build_dense (SpectralSolver_t *s, const Kernels_t *kernels)
{
    int unknowns = s->Layers * s->NS, info = 0 ;
    size_t square = (size_t) unknowns * unknowns ;

    int lwork = 64 * unknowns ;
    int     *pivots = NEW (int, unknowns) ;
    double  *work   = NEW (double, lwork) ;
    Lanes_t *X      = NEW (Lanes_t, (size_t) unknowns * s->NBlock) ;
    s->Dense [0] = NEW (double, square) ;
    s->Dense [1] = NEW (double, square) ;

    if (!pivots || !work || !X || !s->Dense [0] || !s->Dense [1]) info = -1 ;

    for (int k = 0 ; k < s->Stride / LANES && info == 0 ; k++)

        kernels->Condense (s, k, X, s->Dense [0], s->Dense [1]) ;

    free (X) ;

    for (int i = 0 ; i < unknowns && info == 0 ; i++)

        for (int p = 0 ; p < 2 ; p++) s->Dense [p][(size_t) i * unknowns + i] += 1.0 ;

    for (int p = 0 ; p < 2 && info == 0 ; p++)
    {
        dgetrf_ (&unknowns, &unknowns, s->Dense [p], &unknowns, pivots, &info) ;
        if (info == 0) dgetri_ (&unknowns, s->Dense [p], &unknowns, pivots, work, &lwork, &info) ;
    }
    free (pivots) ;
    free (work) ;

    return info == 0 ? TDICE_SUCCESS : TDICE_FAILURE ;
}

/* Solves the Woodbury system with GMRES: y is the right hand side in input and
 * the solution in output. All the eigenvalues are close to 1. */

static Error_t iterate_edges (SpectralSolver_t *s, const Kernels_t *kernels, double *y)
{
    int n = 2 * s->Layers * s->NS ;
    double *Q = NEW (double, (size_t) n * (KRYLOV + 1)) ;
    double H [KRYLOV + 1][KRYLOV], cs [KRYLOV], sn [KRYLOV], g [KRYLOV + 1] ;
    if (Q == NULL) return TDICE_FAILURE ;

    double norm = cblas_dnrm2 (n, y, 1) ;
    int m = 0 ;

    if (norm > 0.0)
    {
        for (int i = 0 ; i < n ; i++) Q [i] = y [i] / norm ;
        g [0] = norm ;

        while (m < KRYLOV)
        {
            double *q = Q + (size_t) m * n, *w = q + n ;

            edge_forces (s, q, s->Modes2) ;
            kernels->Tridiagonal (s, s->Modes2) ;
            edge_values (s, s->Modes2, w) ;
            cblas_daxpy (n, 1.0, q, 1, w, 1) ;

            for (int i = 0 ; i <= m ; i++)
            {
                H [i][m] = cblas_ddot (n, w, 1, Q + (size_t) i * n, 1) ;
                cblas_daxpy (n, -H [i][m], Q + (size_t) i * n, 1, w, 1) ;
            }
            double h = cblas_dnrm2 (n, w, 1) ;

            for (int i = 0 ; i < m ; i++)
            {
                double t = cs [i] * H [i][m] + sn [i] * H [i+1][m] ;
                H [i+1][m] = cs [i] * H [i+1][m] - sn [i] * H [i][m] ;
                H [i][m] = t ;
            }
            double r = hypot (H [m][m], h) ;
            if (!(r > 0.0)) break ;
            cs [m] = H [m][m] / r ;
            sn [m] = h / r ;
            H [m][m] = r ;
            g [m+1] = -sn [m] * g [m] ;
            g [m]  *= cs [m] ;
            m++ ;

            if (fabs (g [m]) <= 1e-8 * norm || h == 0.0) break ;
            cblas_dscal (n, 1.0 / h, w, 1) ;
        }

        for (int i = m - 1 ; i >= 0 ; i--)
        {
            for (int j = i + 1 ; j < m ; j++) g [i] -= H [i][j] * g [j] ;
            g [i] /= H [i][i] ;
        }
        memset (y, 0, sizeof (double) * (size_t) n) ;
        for (int i = 0 ; i < m ; i++) cblas_daxpy (n, g [i], Q + (size_t) i * n, 1, y, 1) ;
    }
    free (Q) ;
    return TDICE_SUCCESS ;
}

/* Modes = A^-1 Modes */

static Error_t solve_modes (SpectralSolver_t *s, const Kernels_t *kernels)
{
    if (s->Separable)
    {
        solve_separable (s, kernels) ;
        return TDICE_SUCCESS ;
    }

    kernels->Tridiagonal (s, s->Modes) ;

    if (!s->Corrected) return TDICE_SUCCESS ;

    int unknowns = s->Layers * s->NS ;
    double *y = s->Reduced, *z = s->Reduced + 2 * unknowns ;

    edge_values (s, s->Modes, y) ;

    if (s->Dense [0] != NULL)
    {
        for (int p = 0 ; p < 2 ; p++)
            cblas_dgemv (CblasColMajor, CblasNoTrans, unknowns, unknowns, 1.0, s->Dense [p],
                         unknowns, y + p * unknowns, 1, 0.0, z + p * unknowns, 1) ;
        y = z ;
    }
    else if (iterate_edges (s, kernels, y) != TDICE_SUCCESS) return TDICE_FAILURE ;

    edge_forces (s, y, s->Modes2) ;
    kernels->Tridiagonal (s, s->Modes2) ;

    size_t total = (size_t) s->NBlock * s->NS * s->Stride ;
    cblas_daxpy ((int) total, -1.0, s->Modes2, 1, s->Modes, 1) ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

static void free_model (Model_t *m)
{
    free (m->Diagonal) ;
    free (m->Vertical) ;
    free (m->Along) ;
    m->Diagonal = m->Vertical = m->Along = NULL ;
}

static void set_sizes (SpectralSolver_t *s, int along_rows, int components)
{
    s->AlongRows   = along_rows ;
    s->NT          = along_rows ? s->Rows : s->Columns ;
    s->NS          = along_rows ? s->Columns : s->Rows ;
    s->NComponents = components ;
    s->NBlock      = s->Layers * components ;

    /* With two components even and odd frequencies are in distinct groups */

    s->Frequencies = components == 1 ? s->NT : (s->NT - 1) / 2 + 1 ;
    s->Even        = (s->Frequencies + 1) / 2 ;
    s->Odd         = components == 1 ? s->Even : (s->Even + LANES - 1) / LANES * LANES ;
    s->Stride      = (s->Odd + s->Frequencies - s->Even + LANES - 1) / LANES * LANES ;

    for (int c = 0 ; c < components ; c++)
    {
        Component_t *q = s->Component + c ;
        q->Start = c ;
        q->Step  = components ;
        q->Count = components == 1 ? s->NT : (s->NT - 1) / 2 + 1 - c ;
        q->Half [0] = (q->Count + 1) / 2 ;
        q->Half [1] = q->Count / 2 ;
    }
}

/* Prepares sizes and components for one of the supported structures */

static Error_t select_structure (SpectralSolver_t *s, int along_rows, int components, Model_t *m)
{
    set_sizes (s, along_rows, components) ;

    s->Corrected = 0 ;

    if (s->NT < 8 || s->NS < 2 || s->NBlock > MAX_BLOCK) return TDICE_FAILURE ;
    if (components == 2 && s->NT % 2 == 0)               return TDICE_FAILURE ;

    size_t n = (size_t) s->NBlock, ns = (size_t) s->NS ;

    free (s->Lower) ; free (s->Upper) ; free (s->Delta) ;
    free_model (m) ;
    s->Lower    = NEW (double, ns * n) ;
    s->Upper    = NEW (double, ns * n) ;
    s->Delta    = NEW (double, ns * n) ;
    m->Diagonal = NEW (double, ns * n) ;
    m->Vertical = NEW (double, ns * n * n) ;
    m->Along    = NEW (double, ns * n) ;

    if (   !s->Lower || !s->Upper || !s->Delta
        || !m->Diagonal || !m->Vertical || !m->Along) return TDICE_FAILURE ;

    return fit_model (s, m) ? TDICE_SUCCESS : TDICE_FAILURE ;
}

static SpectralSolver_t *create
(
    CellIndex_t                layers,
    CellIndex_t                rows,
    CellIndex_t                columns,
    const LUIndex_t           *column_pointers,
    const LUIndex_t           *row_indices,
    const SystemMatrixCoeff_t *values,
    int                        solutions,
    const double              *rates,       /* only to advance many steps */
    int                        steps        /* 0 to solve linear systems  */
)
{
    if (   layers < 1 || rows < 3 || columns < 4
        || (uint64_t) layers * rows * columns > INT32_MAX / 8) return NULL ;

    SpectralSolver_t *s = NEW (SpectralSolver_t, 1) ;
    if (s == NULL) return NULL ;

    const Kernels_t *kernels = select_kernels () ;
    Model_t model = {NULL, NULL, NULL} ;

    s->Layers  = (int) layers ;
    s->Rows    = (int) rows ;
    s->Columns = (int) columns ;
    s->Size    = (size_t) layers * rows * columns ;

    int ok = read_matrix (s, column_pointers, row_indices, values) == TDICE_SUCCESS ;

    /* The cost of the transform grows with its length: try the shortest one */

    int first = rows < columns ;
    ok = ok && (   select_structure (s, first,  1, &model) == TDICE_SUCCESS
                || select_structure (s, !first, 1, &model) == TDICE_SUCCESS
                || select_structure (s, 0,      2, &model) == TDICE_SUCCESS) ;

    if (ok)
    {
        size_t lines = (size_t) s->Layers * s->NS ;
        size_t total = (size_t) s->NBlock * s->NS * s->Stride ;
        size_t half  = lines * (size_t) s->Component [0].Half [0] ;

        s->EdgeValue  = NEW (double, 2 * (size_t) s->Stride) ;
        s->EdgeForce  = NEW (double, 2 * (size_t) s->Stride) ;
        s->Residual   = NEW (double, s->Size) ;
        s->Rhs        = steps > 0 ? NEW (double, s->Size) : NULL ;
        s->Folded [0] = NEW (double, half) ;
        s->Folded [1] = NEW (double, half) ;
        s->Modes      = NEW (double, total) ;
        /* With few layers the block elimination is faster than a transform. With
         * many its pivots, that grow with their square, do not fit in the cache */

        int separable = (steps > 0 || s->NS <= 12 * s->Layers) && fit_separable (s, &model) ;

        ok = steps == 0 || (separable && uniform_rates (s, rates)) ;

        s->Modes2     = s->Corrected ? NEW (double, total)
                      : separable    ? NEW (double, (size_t) s->NS * s->Stride) : NULL ;
        s->Reduced    = NEW (double, 4 * lines) ;

        /* Elements out of the grid are read, and multiplied by 0 */

        s->Padded     = NEW (double, s->Size + 16) ;
        s->Solution   = s->Padded ? s->Padded + 8 : NULL ;

        ok =   ok && s->EdgeValue && s->EdgeForce && s->Residual && (s->Rhs || steps == 0) && s->Folded [0]
            && s->Folded [1] && s->Modes && s->Reduced && s->Padded
            && (s->Modes2 || !(s->Corrected || separable))
            && build_transforms (s) == TDICE_SUCCESS
            && (separable ? build_separable (s, &model, rates, steps, kernels)
                          : eliminate (s, &model, kernels)) == TDICE_SUCCESS ;

        if (ok && s->Corrected && solutions > 1 && lines <= MAX_DENSE)
            ok = build_dense (s, kernels) == TDICE_SUCCESS ;
    }

    free_model (&model) ;

    if (!ok)
    {
        spectral_solver_destroy (s) ;
        return NULL ;
    }
    return s ;
}

SpectralSolver_t *spectral_solver_create
(
    CellIndex_t                layers,
    CellIndex_t                rows,
    CellIndex_t                columns,
    const LUIndex_t           *column_pointers,
    const LUIndex_t           *row_indices,
    const SystemMatrixCoeff_t *values,
    int                        solutions
)
{
    return create (layers, rows, columns, column_pointers, row_indices, values,
                   solutions, NULL, 0) ;
}

SpectralSolver_t *spectral_propagator_create
(
    CellIndex_t                layers,
    CellIndex_t                rows,
    CellIndex_t                columns,
    const LUIndex_t           *column_pointers,
    const LUIndex_t           *row_indices,
    const SystemMatrixCoeff_t *values,
    const double              *rates,
    int                        steps
)
{
    /* The preparation must be paid back by the first slot (operations for each
     * couple of frequencies and layer) */

    double prepare = 4.0 * log2 (steps) * layers * layers ;
    double advance = 2.0 * ((double) rows + columns) + 100.0 ;

    if (steps < 2 || prepare > (steps - 1) * advance) return NULL ;

    return create (layers, rows, columns, column_pointers, row_indices, values,
                   1, rates, steps) ;
}

/******************************************************************************/
/*                             Model from a twin                              */
/******************************************************************************/

int spectral_twin_size (int size)
{
    return size < 10 ? size : 8 + size % 2 ;
}

/* Line of the twin that corresponds to the line j of the whole grid */

static int twin_line (int j, int size, int twin)
{
    return j < 2 ? j : j >= size - 2 ? twin - (size - j) : 2 + j % 2 ;
}

static double *repeat_lines (double *source, int size, int twin, size_t width)
{
    double *lines = source ? NEW (double, (size_t) size * width) : NULL ;

    for (int j = 0 ; j < size && lines != NULL ; j++)

        memcpy (lines + (size_t) j * width,
                source + (size_t) twin_line (j, size, twin) * width, sizeof (double) * width) ;

    free (source) ;
    return lines ;
}

static Error_t enlarge (SpectralSolver_t *s, Model_t *m, int rows, int columns)
{
    int    twin = s->NS, nl = s->Layers ;
    size_t n = (size_t) s->NBlock ;

    /* The inner lines must be the same, or alternate between two values */

    for (int j = 2 ; j < twin - 2 ; j++)
    {
        size_t a = (size_t) j, b = (size_t) twin_line (j, twin + 2, twin) ;

        if (   memcmp (m->Diagonal + a * n, m->Diagonal + b * n, sizeof (double) * n)
            || memcmp (m->Vertical + a * n * n, m->Vertical + b * n * n, sizeof (double) * n * n)
            || memcmp (m->Along + a * (size_t) nl, m->Along + b * (size_t) nl, sizeof (double) * (size_t) nl)
            || memcmp (s->Lower + a * n, s->Lower + b * n, sizeof (double) * n)
            || memcmp (s->Upper + a * n, s->Upper + b * n, sizeof (double) * n)) return TDICE_FAILURE ;

        for (int l = 0 ; l < nl ; l++)
            if (s->Delta [(size_t) l * twin + a] != s->Delta [(size_t) l * twin + b]) return TDICE_FAILURE ;
    }

    s->Rows    = rows ;
    s->Columns = columns ;
    s->Size    = (size_t) nl * rows * columns ;
    set_sizes (s, s->AlongRows, s->NComponents) ;

    int     ns    = s->NS ;
    double *delta = NEW (double, (size_t) ns * n) ;

    m->Diagonal = repeat_lines (m->Diagonal, ns, twin, n) ;
    m->Vertical = repeat_lines (m->Vertical, ns, twin, n * n) ;
    m->Along    = repeat_lines (m->Along,    ns, twin, (size_t) nl) ;
    s->Lower    = repeat_lines (s->Lower,    ns, twin, n) ;
    s->Upper    = repeat_lines (s->Upper,    ns, twin, n) ;

    for (int i = 0 ; i < nl * ns && delta != NULL ; i++)

        delta [i] = s->Delta [i / ns * twin + twin_line (i % ns, ns, twin)] ;

    free (s->Delta) ;
    s->Delta = delta ;

    return m->Diagonal && m->Vertical && m->Along && s->Lower && s->Upper && delta
           ? TDICE_SUCCESS : TDICE_FAILURE ;
}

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
)
{
    if (   layers < 1 || twin_rows < 4 || twin_columns < 4
        || (uint64_t) layers * rows * columns > INT32_MAX / 8) return NULL ;

    SpectralSolver_t *s = NEW (SpectralSolver_t, 1) ;
    if (s == NULL) return NULL ;

    const Kernels_t *kernels = select_kernels () ;

    s->Layers  = (int) layers ;
    s->Rows    = (int) twin_rows ;
    s->Columns = (int) twin_columns ;
    s->Size    = (size_t) layers * twin_rows * twin_columns ;

    int first = rows < columns ;
    int ok = read_matrix (s, column_pointers, row_indices, values) == TDICE_SUCCESS
        && (   select_structure (s, first,  1, &s->Model) == TDICE_SUCCESS
            || select_structure (s, !first, 1, &s->Model) == TDICE_SUCCESS
            || select_structure (s, 0,      2, &s->Model) == TDICE_SUCCESS) ;

    /* The matrix of the twin is no longer needed */

    for (int i = 0 ; i < s->NStorage ; i++) free (s->Storage [i]) ;
    free (s->Storage) ;
    free (s->Lines) ;
    s->Storage  = NULL ;
    s->Lines    = NULL ;
    s->NStorage = 0 ;

    int separable = ok && fit_separable (s, &s->Model) ;

    if (ok) ok = enlarge (s, &s->Model, (int) rows, (int) columns) == TDICE_SUCCESS ;

    if (ok)
    {
        size_t lines = (size_t) s->Layers * s->NS ;
        size_t total = (size_t) s->NBlock * s->NS * s->Stride ;
        size_t half  = (size_t) s->NS * (size_t) s->Component [0].Half [0] ;

        s->EdgeValue  = NEW (double, 2 * (size_t) s->Stride) ;
        s->EdgeForce  = NEW (double, 2 * (size_t) s->Stride) ;
        s->Folded [0] = NEW (double, half) ;
        s->Folded [1] = NEW (double, half) ;
        s->Modes      = NEW (double, total) ;
        s->Modes2     = s->Corrected ? NEW (double, total) : NEW (double, (size_t) s->NS * s->Stride) ;
        s->Reduced    = NEW (double, 4 * lines) ;

        ok =   s->EdgeValue && s->EdgeForce && s->Folded [0] && s->Folded [1]
            && s->Modes && s->Modes2 && s->Reduced
            && build_transforms (s) == TDICE_SUCCESS
            && (separable ? build_separable (s, &s->Model, NULL, 0, kernels)
                          : eliminate (s, &s->Model, kernels)) == TDICE_SUCCESS ;

        if (ok && s->Corrected && solutions > 1 && lines <= MAX_DENSE)
            ok = build_dense (s, kernels) == TDICE_SUCCESS ;
    }

    if (!ok)
    {
        spectral_solver_destroy (s) ;
        return NULL ;
    }
    return s ;
}

/* The transforms work on all the layers: here on a copy of the solver with only
 * one layer, that shares everything else. */

void spectral_forward_layer (SpectralSolver_t *s, double *field, double *modes)
{
    const Kernels_t *kernels = select_kernels () ;
    SpectralSolver_t view = *s ;

    view.Layers   = 1 ;
    view.Residual = field ;
    view.Modes    = modes ;

    transform_forward (&view, kernels) ;

    if (s->Separable) transform_side (s, kernels, 0, modes, s->Modes2) ;
}

void spectral_backward_layer (SpectralSolver_t *s, double *modes, double *field)
{
    const Kernels_t *kernels = select_kernels () ;
    SpectralSolver_t view = *s ;

    if (s->Separable) transform_side (s, kernels, 1, modes, s->Modes2) ;

    view.Layers   = 1 ;
    view.Solution = field ;
    view.Modes    = modes ;

    transform_backward (&view, kernels) ;
}

Error_t spectral_solve_modes (SpectralSolver_t *s)
{
    return solve_modes (s, select_kernels ()) ;
}

void spectral_residual_modes
    (SpectralSolver_t *s, const double *b, const double *x, double *residual)
{
    double cosine [s->Stride], side [s->NS] ;

    for (int k = 0 ; k < s->Stride ; k++)
        cosine [k] = 2.0 * cos (M_PI * spectral_frequency (s, k)
                                     / (s->NComponents == 1 ? s->NT : s->NT - 1)) ;

    for (int j = 0 ; j < s->NS ; j++)
    {
        int half = (s->NS + 1) / 2 ;
        side [j] = 2.0 * cos (M_PI * (j < half ? 2 * j : 2 * (j - half) + 1) / s->NS) ;
    }

    select_kernels ()->ModalResidual (s, cosine, side, b, x, residual) ;

    if (s->Corrected)
    {
        size_t total = (size_t) s->NBlock * s->NS * s->Stride ;

        edge_values (s, x, s->Reduced) ;
        edge_forces (s, s->Reduced, s->Modes2) ;
        cblas_daxpy ((int) total, -1.0, s->Modes2, 1, residual, 1) ;
    }
}

/******************************************************************************/

Error_t spectral_propagator_advance
    (SpectralSolver_t *s, const double *sources, const double *rates, double *temperatures)
{
    const Kernels_t *kernels = select_kernels () ;

    memcpy (s->Solution, temperatures, sizeof (double) * s->Size) ;

    /* Right hand side of the first step */

    double *b = s->Rhs ;

    #pragma omp simd
    for (size_t i = 0 ; i < s->Size ; i++) b [i] = sources [i] + rates [i] * temperatures [i] ;

    kernels->Residual (s, b) ;
    transform_forward (s, kernels) ;
    solve_separable   (s, kernels) ;

    Progress_t p = transform_backward (s, kernels) ;

    if (!isfinite (p.Sum)) return TDICE_FAILURE ;

    memcpy (temperatures, s->Solution, sizeof (double) * s->Size) ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

void spectral_solver_destroy (SpectralSolver_t *s)
{
    if (s == NULL) return ;

    for (int i = 0 ; i < s->NStorage ; i++) free (s->Storage [i]) ;
    for (int i = 0 ; i < s->NPivots  ; i++) free (s->PivotStorage [i]) ;
    for (int c = 0 ; c < 2 ; c++)
    {
        for (int p = 0 ; p < 2 ; p++)
        {
            free (s->Component [c].Forward [p]) ;
            free (s->Component [c].Inverse [p]) ;
        }
        free (s->Dense  [c]) ;
        free (s->Folded [c]) ;
        free (s->ForwardS [c]) ;
        free (s->InverseS [c]) ;
    }
    free (s->Propagator) ; free (s->Rhs) ;
    free (s->Below) ;     free (s->Above) ;     free (s->PivotZ) ;
    free (s->Lines) ;     free (s->Storage) ;   free (s->Pivot) ;  free (s->PivotStorage) ;
    free (s->Rank) ;      free (s->Limit) ;
    free (s->Lower) ;     free (s->Upper) ;     free (s->Delta) ;
    free (s->EdgeValue) ; free (s->EdgeForce) ; free (s->Reduced) ;
    free_model (&s->Model) ;
    free (s->Padded) ;    free (s->Residual) ;  free (s->Modes) ;  free (s->Modes2) ;
    free (s) ;
}

/******************************************************************************/

Error_t spectral_solver_solve (SpectralSolver_t *s, double *vector)
{
    const Kernels_t *kernels = select_kernels () ;
    double previous = 0.0 ;

    /* The starting point is the last solution: the smaller the correction, the
     * smaller its rounding errors. */

    for (int iteration = 0 ; iteration < MAX_ITERATIONS ; iteration++)
    {
        kernels->Residual (s, vector) ;
        transform_forward (s, kernels) ;

        if (solve_modes (s, kernels) != TDICE_SUCCESS) break ;

        Progress_t p = transform_backward (s, kernels) ;

        if (!isfinite (p.Sum)) break ;

        /* The error left is estimated from the reduction observed in the first
         * system, that is always refined at least once. */

        if (iteration > 0)
        {
            double rate = p.Correction / previous ;
            if (rate > s->Rate) s->Rate = rate ;
            if (s->Rate < 1e-16) s->Rate = 1e-16 ;
        }

        if (   p.Correction == 0.0
            || (iteration > 0 && p.Correction <= TOLERANCE * p.Norm)
            || (s->Rate > 0.0 && 2.0 * s->Rate * p.Correction <= TOLERANCE * p.Norm))
        {
            memcpy (vector, s->Solution, sizeof (double) * s->Size) ;
            return TDICE_SUCCESS ;
        }

        if (iteration > 0 && p.Correction > 0.5 * previous) break ;

        previous = p.Correction ;
    }

    /* Do not start from an invalid solution if called again */

    memset (s->Solution, 0, sizeof (double) * s->Size) ;
    return TDICE_FAILURE ;
}
