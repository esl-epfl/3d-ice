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
#include <stdlib.h>
#include <string.h>
#include <cblas.h>

#include "modal_stepper.h"
#include "spectral_internal.h"

/* A change is negligible below this fraction of the temperatures: it is well
 * below their rounding error, also after adding the following ones */

#define NEGLIGIBLE 1e-19

/* Required accuracy of a steady state, relative to the largest mode */

#define TOLERANCE      1e-13
#define MAX_ITERATIONS 10

/* Groups of frequencies of separable problems that are processed together */

#define BATCH 4

/* Unknowns are stored by group of LANES frequencies:
 *
 *   - separable problems: a group is a couple (group of frequencies along T,
 *     frequency along S), with one unknown for each layer. BATCH of them are
 *     interleaved: [batches][Layers][BATCH]
 *   - otherwise [groups][NS][NBlock]                                          */

struct ModalStepper_t
{
    SpectralSolver_t *Solver ;

    int       Chunks ;          /* groups of frequencies along T */
    int       Groups ;          /* batches if the problem is separable */
    int       Length ;          /* unknowns of a group, in units of LANES */
    size_t    Size ;            /* Groups x Length */

    double   *Rates ;           /* [NBlock] */
    double    Threshold ;       /* square of a negligible change */

    Lanes_t  *Change ;          /* d(k) */
    Lanes_t  *Total ;           /* sum of all the changes */
    Lanes_t  *Force ;           /* change of the sources, not yet applied */
    Lanes_t  *Pivots ;          /* separable problems: same order as above */
    char     *Active ;          /* groups with a change that is not negligible */
    char     *Forced ;          /* groups with a force not yet applied */

    int       Probes ;
    Lanes_t  *Weights ;         /* [Probes][Groups (x BATCH)] */
    int      *Positions ;       /* [Probes] unknown of the group */

    Lanes_t  *Work ;            /* two groups */
    Lanes_t  *Edge ;            /* [Layers x NS] */
    double   *EdgeSum ;         /* [2][Layers x NS] */
    Lanes_t  *Observed ;        /* [steps][Probes] */
    int       ObservedSteps ;
    double   *Layer ;           /* modes of a layer */
} ;

/******************************************************************************/

static inline size_t unknown (const ModalStepper_t *m, int block, int side, int chunk)
{
    const SpectralSolver_t *s = m->Solver ;

    if (!s->Separable) return ((size_t) chunk * s->NS + side) * s->NBlock + block ;

    size_t group = (size_t) side * m->Chunks + chunk ;

    return (group / BATCH * s->Layers + block) * BATCH + group % BATCH ;
}

/******************************************************************************/
/*                                  Kernels                                   */
/******************************************************************************/

FORCE_INLINE double sum_lanes (Lanes_t v)
{
    double sum = 0.0 ;
    for (int i = 0 ; i < LANES ; i++) sum += v [i] ;
    return sum ;
}

/* Steps of a batch of separable problems: tridiagonal systems along the layers.
 * Returns the number of steps done before the change became negligible, -1 if
 * it is still not. */

FORCE_INLINE int chains_body
(
    const ModalStepper_t *m, int batch, int steps, Lanes_t *restrict observed
)
{
    const SpectralSolver_t *s = m->Solver ;
    int n = s->Layers ;
    const double  *rates = m->Rates, *below = s->Below, *above = s->Above ;
    const Lanes_t *P = m->Pivots + (size_t) batch * m->Length ;
    Lanes_t *restrict D = m->Change + (size_t) batch * m->Length ;
    Lanes_t *restrict T = m->Total  + (size_t) batch * m->Length ;
    Lanes_t *F = m->Forced [batch] ? m->Force + (size_t) batch * m->Length : NULL ;

    for (int step = 0 ; step < steps ; step++)
    {
        Lanes_t y [BATCH], norm = D [0] * 0.0 ;

        for (int l = 0 ; l < n ; l++)
        {
            Lanes_t *restrict d = D + l * BATCH ;
            const Lanes_t *p = P + l * BATCH ;

            for (int v = 0 ; v < BATCH ; v++)
            {
                Lanes_t r = rates [l] * d [v] ;
                if (F != NULL) r += F [l * BATCH + v] ;
                if (l > 0)     r -= below [l] * y [v] ;
                d [v] = y [v] = r * p [v] ;
            }
        }
        for (int l = n - 1 ; l >= 0 ; l--)
        {
            Lanes_t *restrict d = D + l * BATCH, *restrict t = T + l * BATCH ;
            const Lanes_t *p = P + l * BATCH ;

            for (int v = 0 ; v < BATCH ; v++)
            {
                if (l < n - 1) y [v] = d [v] - p [v] * (above [l] * y [v]) ;
                d [v]  = y [v] ;
                t [v] += y [v] ;
                norm  += y [v] * y [v] ;
            }
        }
        if (observed != NULL)
            for (int i = 0 ; i < m->Probes ; i++)
            {
                const Lanes_t *w = m->Weights + ((size_t) i * m->Groups + batch) * BATCH ;
                const Lanes_t *d = D + m->Positions [i] * BATCH ;
                Lanes_t sum = observed [step * m->Probes + i] ;
                for (int v = 0 ; v < BATCH ; v++) sum += w [v] * d [v] ;
                observed [step * m->Probes + i] = sum ;
            }

        if (F != NULL)
        {
            memset (F, 0, sizeof (Lanes_t) * (size_t) m->Length) ;
            F = NULL ;
        }
        if (sum_lanes (norm) <= m->Threshold) return step + 1 ;
    }
    return -1 ;
}

/* out = P in, where P is a matrix of order n stored by columns */

FORCE_INLINE void product_rows
    (int count, int n, const Lanes_t *restrict P, const Lanes_t *restrict in, Lanes_t *restrict out)
{
    Lanes_t t [16] ;
    for (int i = 0 ; i < count ; i++) t [i] = P [i] * in [0] ;
    for (int j = 1 ; j < n ; j++)
        for (int i = 0 ; i < count ; i++) t [i] += P [j * n + i] * in [j] ;
    for (int i = 0 ; i < count ; i++) out [i] = t [i] ;
}

FORCE_INLINE void product
    (int n, const Lanes_t *restrict P, const Lanes_t *restrict in, Lanes_t *restrict out)
{
    /* Loops with a constant number of rows are unrolled */

    int i = 0 ;
    for ( ; n - i > 16 ; i += 8) product_rows (8, n, P + i, in, out + i) ;

    P += i ; out += i ;

#define CASE(count) case count : product_rows (count, n, P, in, out) ; break ;
    switch (n - i)
    {
        CASE (1)  CASE (2)  CASE (3)  CASE (4)  CASE (5)  CASE (6)  CASE (7)  CASE (8)
        CASE (9)  CASE (10) CASE (11) CASE (12) CASE (13) CASE (14) CASE (15) CASE (16)
    }
#undef CASE
}

/* Solves the block tridiagonal system of a group of frequencies */

FORCE_INLINE void sweep_body (const SpectralSolver_t *s, int k, Lanes_t *restrict x)
{
    int n = s->NBlock, ns = s->NS, chunks = s->Stride / LANES ;
    Lanes_t *const *pivot = s->Pivot + k ;
    Lanes_t y [MAX_BLOCK], w [MAX_BLOCK] ;

    product (n, pivot [0], x, w) ;
    for (int i = 0 ; i < n ; i++) x [i] = w [i] ;

    for (int j = 1 ; j < ns ; j++)
    {
        const double *lower = s->Lower + (size_t) j * n ;
        Lanes_t *v = x + (size_t) j * n ;
        for (int i = 0 ; i < n ; i++) y [i] = v [i] - lower [i] * v [i - n] ;
        product (n, pivot [(size_t) j * chunks], y, v) ;
    }
    for (int j = ns - 2 ; j >= 0 ; j--)
    {
        const double *upper = s->Upper + (size_t) j * n ;
        Lanes_t *v = x + (size_t) j * n ;
        for (int i = 0 ; i < n ; i++) y [i] = upper [i] * v [i + n] ;
        product (n, pivot [(size_t) j * chunks], y, w) ;
        for (int i = 0 ; i < n ; i++) v [i] -= w [i] ;
    }
}

/* Right hand side of the next step */

FORCE_INLINE void prepare_body (const ModalStepper_t *m, int k, Lanes_t *restrict D)
{
    const SpectralSolver_t *s = m->Solver ;
    int n = s->NBlock, ns = s->NS ;

    for (int j = 0 ; j < ns ; j++)
        for (int i = 0 ; i < n ; i++) D [j * n + i] *= m->Rates [i] ;

    if (!m->Forced [k]) return ;

    Lanes_t *F = m->Force + (size_t) k * m->Length ;
    for (int i = 0 ; i < m->Length ; i++) D [i] += F [i] ;
    memset (F, 0, sizeof (Lanes_t) * (size_t) m->Length) ;
    m->Forced [k] = 0 ;
}

FORCE_INLINE double record_body
    (const ModalStepper_t *m, int k, const Lanes_t *restrict D, Lanes_t *restrict observed)
{
    Lanes_t *restrict T = m->Total + (size_t) k * m->Length ;
    Lanes_t norm [4] = {D [0] * 0.0, D [0] * 0.0, D [0] * 0.0, D [0] * 0.0} ;

    for (int i = 0 ; i < m->Length ; i++)
    {
        T [i] += D [i] ;
        norm [i & 3] += D [i] * D [i] ;
    }
    if (observed != NULL)
        for (int i = 0 ; i < m->Probes ; i++)
            observed [i] += m->Weights [(size_t) i * m->Groups + k] * D [m->Positions [i]] ;

    return sum_lanes (norm [0] + norm [1] + norm [2] + norm [3]) ;
}

/* Steps of a group of frequencies of a block tridiagonal problem. Same result
 * as above */

FORCE_INLINE int blocks_body
    (const ModalStepper_t *m, int k, int steps, Lanes_t *restrict observed)
{
    Lanes_t *D = m->Change + (size_t) k * m->Length ;

    for (int step = 0 ; step < steps ; step++)
    {
        prepare_body (m, k, D) ;
        sweep_body (m->Solver, k, D) ;

        double norm = record_body (m, k, D, observed ? observed + step * m->Probes : NULL) ;
        if (norm <= m->Threshold) return step + 1 ;
    }
    return -1 ;
}

/* The same if the first and the last interface couple the frequencies with the
 * same parity (see the Woodbury identity in spectral_solver.c). Each step needs
 * two solutions,
 *
 *    v = A0^-1 b      f = W (z' v)      d = v - A0^-1 z f
 *
 * and f depends on all the frequencies. The second solution of a step and the
 * first one of the following are done together, when the coefficients of the
 * group are in the cache. */

FORCE_INLINE int coupled_body
    (const ModalStepper_t *m, int parity, int steps, Lanes_t *restrict observed)
{
    const SpectralSolver_t *s = m->Solver ;
    int nl = s->Layers, n = s->NBlock, ns = s->NS, unknowns = nl * ns ;
    int first = parity ? s->Odd / LANES : 0, last = parity ? m->Chunks : s->Odd / LANES ;
    const Lanes_t *value = (const Lanes_t *) s->EdgeValue, *force = (const Lanes_t *) s->EdgeForce ;
    Lanes_t *E = m->Edge, *Z = m->Work ;
    double  *e = m->EdgeSum, *f = m->EdgeSum + unknowns ;

    for (int step = 0 ; step <= steps ; step++)
    {
        double norm = 0.0 ;

        for (int i = 0 ; i < unknowns ; i++) E [i] = value [0] * 0.0 ;

        for (int k = first ; k < last ; k++)
        {
            Lanes_t *D = m->Change + (size_t) k * m->Length ;

            if (step > 0)
            {
                Lanes_t wall = force [k], fluid = force [m->Chunks + k] ;

                for (int j = 0 ; j < ns ; j++)
                    for (int l = 0 ; l < nl ; l++)
                    {
                        Z [j * n + l]      = wall  * f [l * ns + j] ;
                        Z [j * n + nl + l] = fluid * f [l * ns + j] ;
                    }

                sweep_body (s, k, Z) ;
                for (int i = 0 ; i < m->Length ; i++) D [i] -= Z [i] ;

                norm += record_body (m, k, D, observed ? observed + (step - 1) * m->Probes : NULL) ;
            }
            if (step == steps) continue ;

            prepare_body (m, k, D) ;
            sweep_body (s, k, D) ;

            Lanes_t wall = value [k], fluid = value [m->Chunks + k] ;

            for (int j = 0 ; j < ns ; j++)
                for (int l = 0 ; l < nl ; l++)
                    E [l * ns + j] += wall * D [j * n + l] + fluid * D [j * n + nl + l] ;
        }

        /* If the change is negligible, so is the one after it */

        if (step > 0 && norm <= m->Threshold) return step ;
        if (step == steps) break ;

        for (int i = 0 ; i < unknowns ; i++) e [i] = sum_lanes (E [i]) ;

        cblas_dgemv (CblasColMajor, CblasNoTrans, unknowns, unknowns, 1.0,
                     s->Dense [parity], unknowns, e, 1, 0.0, f, 1) ;

        for (int i = 0 ; i < unknowns ; i++) f [i] *= s->Delta [i] ;
    }
    return -1 ;
}

typedef struct
{
    int (*Chains)  (const ModalStepper_t *, int, int, Lanes_t *restrict) ;
    int (*Blocks)  (const ModalStepper_t *, int, int, Lanes_t *restrict) ;
    int (*Coupled) (const ModalStepper_t *, int, int, Lanes_t *restrict) ;

} Kernels_t ;

#define KERNELS(suffix, attributes)                                                        \
    attributes static int chains_##suffix                                                  \
        (const ModalStepper_t *m, int batch, int steps, Lanes_t *restrict observed)        \
    { return chains_body (m, batch, steps, observed) ; }                                   \
    attributes static int blocks_##suffix                                                  \
        (const ModalStepper_t *m, int group, int steps, Lanes_t *restrict observed)        \
    { return blocks_body (m, group, steps, observed) ; }                                   \
    attributes static int coupled_##suffix                                                 \
        (const ModalStepper_t *m, int parity, int steps, Lanes_t *restrict observed)       \
    { return coupled_body (m, parity, steps, observed) ; }                                 \
    static const Kernels_t kernels_##suffix =                                              \
    { chains_##suffix, blocks_##suffix, coupled_##suffix } ;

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

ModalStepper_t *modal_stepper_create
(
    SpectralSolver_t   *solver,
    const double       *rates,
    double              largest,
    int                 probes,
    const CellIndex_t (*cells) [3]
)
{
    const SpectralSolver_t *s = solver ;
    ModalStepper_t *m = solver ? NEW (ModalStepper_t, 1) : NULL ;

    if (m == NULL)
    {
        spectral_solver_destroy (solver) ;
        return NULL ;
    }

    m->Solver = solver ;
    m->Chunks = s->Stride / LANES ;
    m->Probes = probes ;

    if (s->Separable)
    {
        m->Groups = (s->NS * m->Chunks + BATCH - 1) / BATCH ;
        m->Length = s->Layers * BATCH ;
    }
    else
    {
        m->Groups = m->Chunks ;
        m->Length = s->NS * s->NBlock ;
    }
    m->Size = (size_t) m->Groups * m->Length ;

    size_t lines = (size_t) s->Layers * s->NS, width = s->Separable ? BATCH : 1 ;

    m->Rates     = NEW (double,  s->NBlock) ;
    m->Total     = NEW (Lanes_t, m->Size) ;
    m->Force     = NEW (Lanes_t, m->Size) ;
    m->Change    = rates ? NEW (Lanes_t, m->Size) : NULL ;
    m->Active    = NEW (char, m->Groups) ;
    m->Forced    = NEW (char, m->Groups) ;
    m->Weights   = NEW (Lanes_t, (size_t) probes * m->Groups * width) ;
    m->Positions = NEW (int, probes) ;
    m->Layer     = NEW (double, (size_t) s->NComponents * s->NS * s->Stride) ;
    m->Threshold = largest * largest * NEGLIGIBLE * NEGLIGIBLE ;

    int ok = m->Rates && m->Total && m->Force && (m->Change || !rates) && m->Active
          && m->Forced && m->Weights && m->Positions && m->Layer ;

    if (ok && rates != NULL && s->Corrected)
    {
        m->Work    = NEW (Lanes_t, m->Length) ;
        m->Edge    = NEW (Lanes_t, lines) ;
        m->EdgeSum = NEW (double,  2 * lines) ;

        ok = m->Work && m->Edge && m->EdgeSum && s->Dense [0] && s->Dense [1] ;
    }

    if (ok && rates != NULL && s->Separable)
    {
        const Lanes_t *pivots = (const Lanes_t *) s->PivotZ ;

        m->Pivots = NEW (Lanes_t, m->Size) ;
        ok = m->Pivots != NULL ;

        for (int l = 0 ; ok && l < s->Layers ; l++)
            for (int j = 0 ; j < s->NS ; j++)
                for (int k = 0 ; k < m->Chunks ; k++)
                    m->Pivots [unknown (m, l, j, k)] = *pivots++ ;
    }

    if (!ok)
    {
        modal_stepper_destroy (m) ;
        return NULL ;
    }

    if (rates != NULL) memcpy (m->Rates, rates, sizeof (double) * (size_t) s->NBlock) ;

    /* The temperature of a cell is a weighted sum of the modes */

    for (int i = 0 ; i < probes ; i++)
    {
        int layer = (int) cells [i][0] ;
        int t     = (int) cells [i][s->AlongRows ? 1 : 2] ;
        int side  = (int) cells [i][s->AlongRows ? 2 : 1] ;
        int odd   = s->NComponents == 2 ? t & 1 : 0 ;
        int block = odd * s->Layers + layer ;

        Lanes_t *w = m->Weights + (size_t) i * m->Groups * width ;

        m->Positions [i] = s->Separable ? layer : side * s->NBlock + block ;

        for (int k = 0 ; k < s->Stride ; k++)
        {
            int frequency = spectral_frequency (s, k) ;
            int padding   = frequency == 0 && k > 0 ;

            /* the highest frequency is null in all the channels */

            int null = odd && frequency == s->Frequencies - 1 ;

            double value = padding || null ? 0.0 : spectral_wave (s, frequency, t) ;

            if (!s->Separable) { w [k / LANES][k % LANES] = value ; continue ; }

            for (int j = 0 ; j < s->NS ; j++)
            {
                int half = (s->NS + 1) / 2, fs = j < half ? 2 * j : 2 * (j - half) + 1 ;
                size_t group = (size_t) j * m->Chunks + k / LANES ;
                w [group][k % LANES] = value * cos (M_PI * fs * (side + 0.5) / s->NS) ;
            }
        }
    }
    return m ;
}

void modal_stepper_destroy (ModalStepper_t *m)
{
    if (m == NULL) return ;

    spectral_solver_destroy (m->Solver) ;

    free (m->Rates) ;   free (m->Change) ;    free (m->Total) ;  free (m->Force) ;
    free (m->Pivots) ;  free (m->Active) ;    free (m->Forced) ; free (m->Weights) ;
    free (m->Work) ;    free (m->Positions) ; free (m->Edge) ;   free (m->EdgeSum) ;
    free (m->Layer) ;   free (m->Observed) ;
    free (m) ;
}

/******************************************************************************/

/* Adds the modes in m->Layer to the forces */

static void add_force (ModalStepper_t *m, int layer, int component)
{
    const SpectralSolver_t *s = m->Solver ;
    const Lanes_t *modes = (const Lanes_t *) m->Layer + (size_t) component * s->NS * m->Chunks ;
    int block = component * s->Layers + layer ;

    for (int j = 0 ; j < s->NS ; j++)
        for (int k = 0 ; k < m->Chunks ; k++)
            m->Force [unknown (m, block, j, k)] += *modes++ ;

    memset (m->Forced, 1, (size_t) m->Groups) ;
}

void modal_stepper_add_sources (ModalStepper_t *m, CellIndex_t layer, double *field)
{
    spectral_forward_layer (m->Solver, field, m->Layer) ;

    for (int c = 0 ; c < m->Solver->NComponents ; c++) add_force (m, (int) layer, c) ;
}

void modal_stepper_add_profile
    (ModalStepper_t *m, CellIndex_t layer, int odd, const double *profile)
{
    /* The transform of a constant only has the first frequency */

    SpectralSolver_t *s = m->Solver ;
    int size = s->NS * s->Stride, component = s->NComponents == 2 ? odd : 0 ;
    double *modes = m->Layer + component * size ;

    memset (modes, 0, sizeof (double) * (size_t) size) ;

    if (!s->Separable)

        for (int j = 0 ; j < s->NS ; j++) modes [j * s->Stride] = profile [j] ;

    else
    {
        int counts [2] = {(s->NS + 1) / 2, s->NS / 2} ;

        for (int p = 0 ; p < 2 ; p++)
            for (int k = 0 ; k < counts [p] ; k++)
            {
                double sum = 0.0 ;
                for (int j = 0 ; j < counts [p] ; j++)
                {
                    int    mirror = s->NS - 1 - j ;
                    double other  = mirror == j ? 0.0 : profile [mirror] ;
                    sum += s->ForwardS [p][k * counts [p] + j]
                         * (p == 0 ? profile [j] + other : profile [j] - other) ;
                }
                modes [(p * counts [0] + k) * s->Stride] = sum ;
            }
    }
    add_force (m, (int) layer, component) ;
}

/******************************************************************************/

void modal_stepper_observe (const ModalStepper_t *m, double *observed)
{
    int width = m->Solver->Separable ? BATCH : 1 ;

    for (int i = 0 ; i < m->Probes ; i++)
    {
        const Lanes_t *w = m->Weights + (size_t) i * m->Groups * width ;
        Lanes_t sum = {0.0} ;

        for (int g = 0 ; g < m->Groups ; g++)
        {
            const Lanes_t *t = m->Total + (size_t) g * m->Length + m->Positions [i] * width ;
            for (int v = 0 ; v < width ; v++) sum += *w++ * t [v] ;
        }
        observed [i] = sum_lanes (sum) ;
    }
}

void modal_stepper_get_layer (ModalStepper_t *m, CellIndex_t layer, double *field)
{
    SpectralSolver_t *s = m->Solver ;
    Lanes_t *modes = (Lanes_t *) m->Layer ;

    for (int c = 0 ; c < s->NComponents ; c++)
        for (int j = 0 ; j < s->NS ; j++)
            for (int k = 0 ; k < m->Chunks ; k++)
                *modes++ = m->Total [unknown (m, c * s->Layers + (int) layer, j, k)] ;

    spectral_backward_layer (s, m->Layer, field) ;
}

/******************************************************************************/

Error_t modal_stepper_advance (ModalStepper_t *m, int steps, double *observed)
{
    const Kernels_t *kernels = select_kernels () ;
    const SpectralSolver_t *s = m->Solver ;
    size_t count = (size_t) steps * m->Probes ;

    if (observed != NULL)
    {
        if (steps > m->ObservedSteps)
        {
            free (m->Observed) ;
            m->Observed      = NEW (Lanes_t, count) ;
            m->ObservedSteps = m->Observed ? steps : 0 ;
            if (m->Observed == NULL) return TDICE_FAILURE ;
        }
        memset (m->Observed, 0, sizeof (Lanes_t) * count) ;
        modal_stepper_observe (m, observed) ;       /* the starting point */
    }

    Lanes_t *lanes = observed ? m->Observed : NULL ;

    if (s->Corrected)
    {
        int middle = s->Odd / LANES ;

        for (int parity = 0 ; parity < 2 ; parity++)
        {
            int first = parity ? middle : 0, last = parity ? m->Groups : middle ;
            int active = 0 ;
            for (int k = first ; k < last ; k++) active |= m->Active [k] | m->Forced [k] ;

            if (!active) continue ;

            int left = kernels->Coupled (m, parity, steps, lanes) < 0 ;
            memset (m->Active + first, left, (size_t) (last - first)) ;
        }
    }
    else
        for (int g = 0 ; g < m->Groups ; g++)
        {
            if (!m->Active [g] && !m->Forced [g]) continue ;

            m->Active [g] = (s->Separable ? kernels->Chains : kernels->Blocks) (m, g, steps, lanes) < 0 ;
            m->Forced [g] = 0 ;
        }

    /* The change of the groups that are not active is not used any more */

    for (int g = 0 ; g < m->Groups ; g++)
        if (!m->Active [g])
            memset (m->Change + (size_t) g * m->Length, 0, sizeof (Lanes_t) * (size_t) m->Length) ;

    if (observed != NULL)
        for (int i = 0 ; i < m->Probes ; i++)
        {
            double value = observed [i] ;
            for (int step = 0 ; step < steps ; step++)
            {
                value += sum_lanes (m->Observed [step * m->Probes + i]) ;
                observed [step * m->Probes + i] = value ;
            }
            if (!isfinite (value)) return TDICE_FAILURE ;
        }

    return TDICE_SUCCESS ;
}

/******************************************************************************/

Error_t modal_stepper_settle (ModalStepper_t *m)
{
    SpectralSolver_t *s = m->Solver ;
    size_t total = (size_t) s->NBlock * s->NS * s->Stride ;
    double *b = NEW (double, total), *x = NEW (double, total) ;
    double previous = 0.0 ;
    int done = b == NULL || x == NULL ? -1 : 0 ;

    /* Here all the frequencies of a cell are contiguous */

    for (int i = 0 ; i < s->NBlock && done == 0 ; i++)
        for (int j = 0 ; j < s->NS ; j++)
            for (int k = 0 ; k < m->Chunks ; k++)
                ((Lanes_t *) b) [((size_t) i * s->NS + j) * m->Chunks + k] = m->Force [unknown (m, i, j, k)] ;

    if (done == 0) memcpy (s->Modes, b, sizeof (double) * total) ;

    /* Iterative refinement */

    for (int iteration = 0 ; iteration < MAX_ITERATIONS && done == 0 ; iteration++)
    {
        if (spectral_solve_modes (s) != TDICE_SUCCESS) break ;

        cblas_daxpy ((int) total, 1.0, s->Modes, 1, x, 1) ;

        double correction = fabs (s->Modes [cblas_idamax ((int) total, s->Modes, 1)]) ;
        double norm       = fabs (x        [cblas_idamax ((int) total, x,        1)]) ;

        if (!isfinite (correction + norm)) break ;

        /* The next correction is estimated from the last two */

        if (   correction == 0.0
            || (iteration > 0 && correction * (correction / previous) <= TOLERANCE * norm)) done = 1 ;

        else if (iteration > 0 && correction > 0.5 * previous) break ;

        else spectral_residual_modes (s, b, x, s->Modes) ;

        previous = correction ;
    }

    for (int i = 0 ; i < s->NBlock && done == 1 ; i++)
        for (int j = 0 ; j < s->NS ; j++)
            for (int k = 0 ; k < m->Chunks ; k++)
                m->Total [unknown (m, i, j, k)] = ((Lanes_t *) x) [((size_t) i * s->NS + j) * m->Chunks + k] ;

    free (b) ;
    free (x) ;

    return done == 1 ? TDICE_SUCCESS : TDICE_FAILURE ;
}
