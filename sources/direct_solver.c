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

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sys/mman.h>
#endif
#include <cblas.h>
#ifdef __SSE2__
#include <xmmintrin.h>
#endif

#include "direct_solver.h"

extern void spotrf_
    (const char *uplo, const int *n, float *a, const int *lda, int *info) ;

#define FORCE_INLINE static inline __attribute__((always_inline))

#define LEAF_SIZE  48     /* subdomains up to this size are not dissected (<=64) */
#define LU_BLOCK   48     /* block size of the dense LU factorization            */

/* Refinement stops when the estimated error is below TOLERANCE * |x| */
#define TOLERANCE      1e-13
#define MAX_ITERATIONS 20

/* Number of previous steps used to predict the next solution */
#define HISTORY 4

/* The candidate ordering (minimum degree) can only beat the dissection on thin
 * stacks. It is not worth trying if L has more nonzeros per column than this. */
#define MAX_CANDIDATE_FILL 150

/* Rough cost (in seconds) of the operations, to choose among orderings */
#define SECONDS_PER_FLOP    2e-11   /* factorization                         */
#define SECONDS_PER_NONZERO 6e-10   /* one solution, for each nonzero of L   */

/******************************************************************************/

struct DirectSolver_t
{
    int      n ;

    /* The matrix by rows (32 bits indices), and where each value comes from */

    int     *RowPtr, *ColInd ;
    int     *FromCCS ;
    int     *ColPtr, *RowInd ;  /* the pattern by columns, as given */
    int     *ToRows ;           /* inverse of FromCCS */
    double  *Values ;

    int     *Perm, *InvPerm ;   /* Perm [new] = old */

    /* Supernodes. s owns columns First[s] .. First[s+1]-1, and the rows below
     * the diagonal block are Rows [RowsPtr[s]] .. Rows [RowsPtr[s+1]-1] */

    int      NSuper ;
    int     *First ;
    int     *NChildren ;
    size_t  *RowsPtr ;
    int     *Rows ;
    size_t  *PanelPtr ;
    size_t   StackSize ;        /* elements needed by the multifrontal stack */
    int      MaxFront ;

    /* A = L D U, both with unit diagonal. L and U' are stored by supernode as
     * dense column major panels. If A is symmetric, U' is an alias of L. */

    float   *L, *Ut, *UtStorage ;
    float   *InvD ;

    /* Work space for the solution */

    double  *Solution, *Trial ;
    float   *Work, *Local ;
    double   Rate ;             /* error reduction of one refinement step */

    /* Changes of right hand side and solution in the last steps, and the
     * products among the former. LastB is the last right hand side. */

    double  *LastB ;
    float   *DeltaB [HISTORY], *DeltaX [HISTORY] ;
    double   Gram   [HISTORY][HISTORY] ;
    double   Norm ;             /* largest element of the last refined solution */
    double   InverseNorm ;      /* bound for the infinity norm of the inverse of
                                 * A: 0 not computed, negative not available */
    int      Steps ;            /* solutions computed since the factorization */
} ;

/******************************************************************************/

/* Factors are read from memory at every solution: large arrays use huge pages,
 * if available, because address translation would be a significant cost. */

static void *alloc_array (size_t count, size_t size)
{
    const size_t huge = (size_t) 1 << 21 ;
    void *pointer = NULL ;

    size_t bytes     = (count * size + 64u) & ~(size_t) 63u ;
    size_t alignment = bytes >= huge ? huge : 64u ;

    if (posix_memalign (&pointer, alignment, bytes) != 0) return NULL ;

#ifdef MADV_HUGEPAGE
    if (bytes >= huge) madvise (pointer, bytes & ~(huge - 1), MADV_HUGEPAGE) ;
#endif

    return pointer ;
}

/* Elements of the factors and corrections can decay to subnormal numbers, that
 * are irrelevant but very slow to process: single precision computations treat
 * them as zeros. The previous mode is restored after each computation. */

static unsigned int flush_subnormals (void)
{
#ifdef __SSE2__
    unsigned int mode = _mm_getcsr () ;
    _mm_setcsr (mode | 0x8040u) ;       /* flush to zero, denormals are zero */
    return mode ;
#else
    return 0u ;
#endif
}

static void restore_mode (unsigned int mode)
{
#ifdef __SSE2__
    _mm_setcsr (mode) ;
#else
    (void) mode ;
#endif
}

#define NEW(type, count) ((type *) alloc_array ((size_t) (count), sizeof (type)))

/******************************************************************************/
/*                                 Ordering                                   */
/******************************************************************************/

typedef struct
{
    const int *Ptr, *Adj ;  /* graph of A + A', without diagonal */
    int  *Rank [3] ;        /* position of each node along each axis */
    int  *Side ;            /* 0 not in the current subdomain, 1 left, 2 right */
    int  *Count ;           /* histogram of ranks */
    int  *Temp ;

} Dissection_t ;

typedef struct { double Value ; int Node ; } SortItem_t ;

static int compare_items (const void *a, const void *b)
{
    double x = ((const SortItem_t *) a)->Value ;
    double y = ((const SortItem_t *) b)->Value ;

    return (x > y) - (x < y) ;
}

/* Minimum degree ordering of a small set of nodes. Edges towards already
 * separated nodes only contribute to the degree. */

static void order_leaf (Dissection_t *d, int *nodes, int count)
{
    uint64_t adj [64] ;
    int      external [64], original [64] ;

    for (int i = 0 ; i < count ; i++) d->Side [nodes [i]] = i + 1 ;

    for (int i = 0 ; i < count ; i++)
    {
        int v = nodes [i] ;
        original [i] = v ;
        adj      [i] = 0 ;
        external [i] = 0 ;

        for (int e = d->Ptr [v] ; e < d->Ptr [v+1] ; e++)
        {
            int side = d->Side [d->Adj [e]] ;
            if (side) adj [i] |= (uint64_t) 1 << (side - 1) ;
            else      external [i]++ ;
        }
    }

    for (int i = 0 ; i < count ; i++) d->Side [nodes [i]] = 0 ;

    uint64_t left = count == 64 ? ~(uint64_t) 0 : ((uint64_t) 1 << count) - 1 ;

    for (int k = 0 ; k < count ; k++)
    {
        int best = -1, best_degree = 0 ;

        for (uint64_t m = left ; m ; m &= m - 1)
        {
            int i = __builtin_ctzll (m) ;
            int degree = __builtin_popcountll (adj [i]) + external [i] ;
            if (best < 0 || degree < best_degree) { best = i ; best_degree = degree ; }
        }

        nodes [k] = original [best] ;
        left &= ~((uint64_t) 1 << best) ;

        for (uint64_t m = adj [best] ; m ; m &= m - 1)
        {
            int i = __builtin_ctzll (m) ;
            adj [i] = (adj [i] | adj [best])
                      & ~((uint64_t) 1 << i) & ~((uint64_t) 1 << best) ;
            if (external [best] > external [i]) external [i] = external [best] ;
        }
    }
}

/* Reorders nodes so that the ones in the two halves come first, followed by
 * the ones that separate them. */

static void dissect (Dissection_t *d, int *nodes, int count)
{
    if (count <= LEAF_SIZE)
    {
        order_leaf (d, nodes, count) ;
        return ;
    }

    int    best_axis = -1, best_cut = 0, best_side = 0 ;
    double best_score = 0.0 ;

    for (int axis = 0 ; axis < 3 ; axis++)
    {
        const int *rank = d->Rank [axis] ;

        int min = rank [nodes [0]], max = min ;
        for (int i = 1 ; i < count ; i++)
        {
            int r = rank [nodes [i]] ;
            if (r < min) min = r ;
            if (r > max) max = r ;
        }
        if (min == max) continue ;

        memset (d->Count, 0, sizeof (int) * (size_t) (max - min + 1)) ;
        for (int i = 0 ; i < count ; i++) d->Count [rank [nodes [i]] - min]++ ;

        /* left: rank < cut. Take the cut that is the closest to the middle */

        int cut = min + 1, below = d->Count [0] ;
        while (cut < max && abs (2 * (below + d->Count [cut - min]) - count)
                            <= abs (2 * below - count))
        {
            below += d->Count [cut - min] ;
            cut++ ;
        }

        for (int i = 0 ; i < count ; i++)
            d->Side [nodes [i]] = rank [nodes [i]] < cut ? 1 : 2 ;

        int size [3] = {0, 0, 0} ;
        for (int i = 0 ; i < count ; i++)
        {
            int v = nodes [i], other = 3 - d->Side [v] ;
            for (int e = d->Ptr [v] ; e < d->Ptr [v+1] ; e++)
                if (d->Side [d->Adj [e]] == other) { size [3 - other]++ ; break ; }
        }

        int side = size [1] <= size [2] ? 1 : 2 ;
        double a = below, b = count - below ;
        if (side == 1) a -= size [1] ; else b -= size [2] ;

        double score = a > 0 && b > 0 ? (size [side] + 0.5) / (a * b) : DBL_MAX ;

        if (score < DBL_MAX && (best_axis < 0 || score < best_score))
        {
            best_axis  = axis ;
            best_cut   = cut ;
            best_side  = side ;
            best_score = score ;
        }
    }

    if (best_axis < 0)
    {
        for (int i = 0 ; i < count ; i++) d->Side [nodes [i]] = 0 ;
        return ;
    }

    for (int i = 0 ; i < count ; i++)
        d->Side [nodes [i]] = d->Rank [best_axis][nodes [i]] < best_cut ? 1 : 2 ;

    int nleft = 0, nright = 0, nsep = 0 ;
    int *right = d->Temp, *sep = d->Temp + count ;  /* sep grows backward */

    for (int i = 0 ; i < count ; i++)
    {
        int v = nodes [i], s = d->Side [v], separator = 0 ;

        if (s == best_side)
            for (int e = d->Ptr [v] ; e < d->Ptr [v+1] && !separator ; e++)
                separator = d->Side [d->Adj [e]] == 3 - s ;

        if      (separator) sep   [- ++nsep] = v ;
        else if (s == 1)    nodes [nleft++]  = v ;
        else                right [nright++] = v ;
    }

    memcpy (nodes + nleft, right, sizeof (int) * (size_t) nright) ;
    for (int i = 0 ; i < nsep ; i++) nodes [nleft + nright + i] = sep [- (i + 1)] ;
    for (int i = 0 ; i < count ; i++) d->Side [nodes [i]] = 0 ;

    dissect (d, nodes, nleft) ;
    dissect (d, nodes + nleft, nright) ;
}

static Error_t nested_dissection
    (int n, const int *ptr, const int *adj, const double (*coordinates)[3], int *perm)
{
    Error_t result = TDICE_FAILURE ;

    Dissection_t d = { .Ptr = ptr, .Adj = adj } ;

    SortItem_t *items = NEW (SortItem_t, n) ;
    d.Side  = (int *) calloc ((size_t) n, sizeof (int)) ;
    d.Count = NEW (int, n) ;
    d.Temp  = NEW (int, n) ;
    for (int axis = 0 ; axis < 3 ; axis++) d.Rank [axis] = NEW (int, n) ;

    if (   items && d.Side && d.Count && d.Temp
        && d.Rank [0] && d.Rank [1] && d.Rank [2])
    {
        for (int axis = 0 ; axis < 3 ; axis++)
        {
            int sorted = 1 ;
            for (int i = 0 ; i < n ; i++)
            {
                items [i].Value = coordinates [i][axis] ;
                items [i].Node  = i ;
                if (i > 0 && items [i].Value < items [i-1].Value) sorted = 0 ;
            }
            if (!sorted) qsort (items, (size_t) n, sizeof *items, compare_items) ;

            for (int i = 0, rank = 0 ; i < n ; i++)
            {
                if (i > 0 && items [i].Value > items [i-1].Value) rank++ ;
                d.Rank [axis][items [i].Node] = rank ;
            }
        }

        for (int i = 0 ; i < n ; i++) perm [i] = i ;

        dissect (&d, perm, n) ;

        result = TDICE_SUCCESS ;
    }

    for (int axis = 0 ; axis < 3 ; axis++) free (d.Rank [axis]) ;
    free (d.Temp) ;
    free (d.Count) ;
    free (d.Side) ;
    free (items) ;

    return result ;
}

/******************************************************************************/
/*                            Symbolic analysis                               */
/******************************************************************************/

/* Rows of A from its columns, remembering the origin of the values */

static Error_t build_rows
    (DirectSolver_t *s, const LUIndex_t *colptr, const LUIndex_t *rowind)
{
    int n = s->n ;
    size_t nnz = (size_t) colptr [n] ;

    s->RowPtr  = (int *) calloc ((size_t) n + 2, sizeof (int)) ;
    s->ColInd  = NEW (int, nnz) ;
    s->FromCCS = NEW (int, nnz) ;
    s->Values  = NEW (double, nnz) ;

    s->ColPtr  = NEW (int, n + 1) ;
    s->RowInd  = NEW (int, nnz) ;
    s->ToRows  = NEW (int, nnz) ;

    if (   !s->RowPtr || !s->ColInd || !s->FromCCS || !s->Values
        || !s->ColPtr || !s->RowInd || !s->ToRows) return TDICE_FAILURE ;

    int *next = s->RowPtr + 1 ;

    for (size_t e = 0 ; e < nnz ; e++)
    {
        if (rowind [e] < 0 || rowind [e] >= n) return TDICE_FAILURE ;
        next [rowind [e] + 1]++ ;
    }
    for (int i = 0 ; i < n ; i++) next [i+1] += next [i] ;

    for (int j = 0 ; j < n ; j++)
        for (LUIndex_t e = colptr [j] ; e < colptr [j+1] ; e++)
        {
            int position = next [rowind [e]]++ ;
            s->ColInd  [position] = j ;
            s->FromCCS [position] = (int) e ;
            s->ToRows  [e] = position ;
            s->RowInd  [e] = (int) rowind [e] ;
        }

    for (int j = 0 ; j <= n ; j++) s->ColPtr [j] = (int) colptr [j] ;

    return TDICE_SUCCESS ;
}

/* Graph of A + A' without diagonal */

static Error_t build_graph
    (const DirectSolver_t *s, const LUIndex_t *colptr, const LUIndex_t *rowind,
     int **ptr_out, int **adj_out)
{
    int n = s->n ;
    int *ptr  = *ptr_out = NEW (int, n + 1) ;
    int *adj  = *adj_out = NEW (int, 2 * (size_t) colptr [n]) ;
    int *mark = NEW (int, n) ;

    if (!ptr || !adj || !mark) { free (mark) ; return TDICE_FAILURE ; }

    int count = 0 ;
    for (int i = 0 ; i < n ; i++) mark [i] = -1 ;

    for (int j = 0 ; j < n ; j++)
    {
        ptr  [j] = count ;
        mark [j] = j ;

        for (LUIndex_t e = colptr [j] ; e < colptr [j+1] ; e++)
            if (mark [rowind [e]] != j)
                mark [adj [count++] = (int) rowind [e]] = j ;

        for (int e = s->RowPtr [j] ; e < s->RowPtr [j+1] ; e++)
            if (mark [s->ColInd [e]] != j)
                mark [adj [count++] = s->ColInd [e]] = j ;
    }
    ptr [n] = count ;
    free (mark) ;

    return TDICE_SUCCESS ;
}

static void elimination_tree
    (int n, const int *ptr, const int *adj, const int *perm, const int *inv,
     int *parent, int *ancestor)
{
    for (int k = 0 ; k < n ; k++)
    {
        parent [k] = ancestor [k] = -1 ;

        for (int e = ptr [perm [k]] ; e < ptr [perm [k] + 1] ; e++)
            for (int i = inv [adj [e]], next ; i != -1 && i < k ; i = next)
            {
                next = ancestor [i] ;
                ancestor [i] = k ;
                if (next == -1) parent [i] = k ;
            }
    }
}

/* Applies a postorder of the tree to the permutation and to the tree itself */

static void postorder (int n, int *perm, int *inv, int *parent, int *work)
{
    int *head = work, *next = work + n, *stack = work + 2 * n, *post = work + 3 * n ;

    for (int i = 0 ; i < n ; i++) head [i] = -1 ;
    for (int i = n - 1 ; i >= 0 ; i--)
        if (parent [i] != -1) { next [i] = head [parent [i]] ; head [parent [i]] = i ; }

    int k = 0 ;
    for (int root = 0 ; root < n ; root++)
    {
        if (parent [root] != -1) continue ;

        int top = 0 ;
        stack [0] = root ;
        while (top >= 0)
        {
            int node = stack [top], child = head [node] ;
            if (child == -1) { post [k++] = node ; top-- ; }
            else             { head [node] = next [child] ; stack [++top] = child ; }
        }
    }

    /* inv is used as temporary storage: position of the old labels */

    for (int i = 0 ; i < n ; i++) inv  [post [i]] = i ;
    for (int i = 0 ; i < n ; i++) head [i] = perm [post [i]] ;
    for (int i = 0 ; i < n ; i++)
        next [i] = parent [post [i]] == -1 ? -1 : inv [parent [post [i]]] ;

    memcpy (perm,   head, sizeof (int) * (size_t) n) ;
    memcpy (parent, next, sizeof (int) * (size_t) n) ;
    for (int i = 0 ; i < n ; i++) inv [perm [i]] = i ;
}

/* Number of nonzeros in each column of L, including the diagonal
 * (Gilbert, Ng and Peyton). The matrix must be postordered. */

static void column_counts
    (int n, const int *ptr, const int *adj, const int *perm, const int *inv,
     const int *parent, int *count, int *work)
{
    int *ancestor = work,         *max_first = work + n ;
    int *previous = work + 2 * n, *first     = work + 3 * n ;

    for (int i = 0 ; i < n ; i++)
    {
        ancestor [i] = i ;
        max_first [i] = previous [i] = first [i] = -1 ;
    }

    for (int k = 0 ; k < n ; k++)
    {
        count [k] = first [k] == -1 ;
        for (int j = k ; j != -1 && first [j] == -1 ; j = parent [j]) first [j] = k ;
    }

    for (int j = 0 ; j < n ; j++)
    {
        if (parent [j] != -1) count [parent [j]]-- ;

        for (int e = ptr [perm [j]] ; e < ptr [perm [j] + 1] ; e++)
        {
            int i = inv [adj [e]] ;
            if (i <= j || first [j] <= max_first [i]) continue ;

            int last = previous [i] ;
            max_first [i] = first [j] ;
            previous  [i] = j ;
            count [j]++ ;

            if (last != -1)
            {
                int q = last ;
                while (q != ancestor [q]) q = ancestor [q] ;
                for (int t = last, up ; t != q ; t = up) { up = ancestor [t] ; ancestor [t] = q ; }
                count [q]-- ;
            }
        }
        if (parent [j] != -1) ancestor [j] = parent [j] ;
    }

    for (int j = 0 ; j < n ; j++)
        if (parent [j] != -1) count [parent [j]] += count [j] ;
}

/* Groups columns with the same structure in supernodes, and merges small
 * supernodes with their parent when this adds few explicit zeros. */

static void find_supernodes (DirectSolver_t *s, const int *parent, const int *count, double *nonzeros)
{
    int n = s->n, top = -1 ;
    int *first = s->First ;

    for (int j = 0 ; j < n ; )
    {
        int begin = j ;
        double nnz = count [j] ;
        while (j + 1 < n && parent [j] == j + 1 && count [j] == count [j+1] + 1)
            nnz += count [++j] ;
        j++ ;

        first    [++top] = begin ;
        nonzeros [top]   = nnz ;

        while (top > 0)
        {
            int up = parent [first [top] - 1] ;
            if (up < first [top] || up >= j) break ;

            double cols   = j - first [top-1] ;
            double stored = cols * (cols + 1) / 2 + cols * (count [j-1] - 1) ;
            double nnz2   = nonzeros [top-1] + nonzeros [top] ;
            double zeros  = (stored - nnz2) / stored ;

            if (   (cols >  8 || zeros > 0.60) && (cols > 16 || zeros > 0.30)
                && (cols > 48 || zeros > 0.10) && zeros > 0.04) break ;

            nonzeros [--top] = nnz2 ;
        }
    }

    s->NSuper = top + 1 ;
    first [s->NSuper] = n ;
}

/* Rows of each supernode, memory needed by the factorization */

static Error_t supernode_structure
    (DirectSolver_t *s, const int *ptr, const int *adj, const int *parent,
     const int *count, int *work)
{
    int n = s->n, ns = s->NSuper ;
    int *owner = work, *mark = work + n, *head = work + 2 * n, *next = work + 3 * n ;

    s->RowsPtr   = NEW (size_t, ns + 1) ;
    s->PanelPtr  = NEW (size_t, ns + 1) ;
    s->NChildren = (int *) calloc ((size_t) ns + 1, sizeof (int)) ;
    if (!s->RowsPtr || !s->PanelPtr || !s->NChildren) return TDICE_FAILURE ;

    s->RowsPtr [0] = s->PanelPtr [0] = 0 ;
    s->MaxFront = 0 ;
    for (int k = 0 ; k < ns ; k++)
    {
        int cols = s->First [k+1] - s->First [k] ;
        int rows = count [s->First [k+1] - 1] - 1 ;
        s->RowsPtr  [k+1] = s->RowsPtr  [k] + (size_t) rows ;
        s->PanelPtr [k+1] = s->PanelPtr [k] + (size_t) cols * (size_t) (rows + cols) ;
        if (rows + cols > s->MaxFront) s->MaxFront = rows + cols ;
        for (int j = s->First [k] ; j < s->First [k+1] ; j++) owner [j] = k ;
        head [k] = -1 ;
    }

    size_t total = s->RowsPtr [ns] ;
    s->Rows = NEW (int, total) ;
    int    *unsorted = NEW (int, total) ;
    size_t *position = (size_t *) calloc ((size_t) n + 1, sizeof (size_t)) ;
    if (!s->Rows || !unsorted || !position)
    {
        free (unsorted) ; free (position) ;
        return TDICE_FAILURE ;
    }

    Error_t result = TDICE_SUCCESS ;

    for (int j = 0 ; j < n ; j++) mark [j] = -1 ;

    for (int k = 0 ; k < ns && result == TDICE_SUCCESS ; k++)
    {
        size_t fill = s->RowsPtr [k], end = s->RowsPtr [k+1] ;
        int last = s->First [k+1] - 1 ;

#define ADD_ROW(row)                                         \
        if ((row) > last && mark [row] != k)                 \
        {                                                    \
            if (fill == end) { result = TDICE_FAILURE ; break ; } \
            mark [row] = k ;                                 \
            unsorted [fill++] = (row) ;                      \
            position [(row) + 1]++ ;                         \
        }

        for (int j = s->First [k] ; j <= last ; j++)
            for (int e = ptr [s->Perm [j]] ; e < ptr [s->Perm [j] + 1] ; e++)
            {
                int row = s->InvPerm [adj [e]] ;
                ADD_ROW (row)
            }
        for (int c = head [k] ; c != -1 ; c = next [c])
            for (size_t e = s->RowsPtr [c] ; e < s->RowsPtr [c+1] ; e++)
            {
                int row = unsorted [e] ;
                ADD_ROW (row)
            }
#undef ADD_ROW

        if (fill != end) result = TDICE_FAILURE ;

        if (parent [last] != -1)
        {
            int up = owner [parent [last]] ;
            next [k]  = head [up] ;
            head [up] = k ;
            s->NChildren [up]++ ;
        }
    }

    if (result == TDICE_SUCCESS)
    {
        /* Sort the rows of all the supernodes with two bucket passes */

        int *bucket = NEW (int, total) ;
        size_t *fill = NEW (size_t, ns + 1) ;

        if (bucket && fill)
        {
            for (int i = 0 ; i < n ; i++) position [i+1] += position [i] ;
            for (int k = 0 ; k < ns ; k++)
                for (size_t e = s->RowsPtr [k] ; e < s->RowsPtr [k+1] ; e++)
                    bucket [position [unsorted [e]]++] = k ;

            memcpy (fill, s->RowsPtr, sizeof (size_t) * (size_t) ns) ;
            size_t e = 0 ;
            for (int i = 0 ; i < n ; i++)
                for ( ; e < position [i] ; e++)
                    s->Rows [fill [bucket [e]]++] = i ;
        }
        else result = TDICE_FAILURE ;

        free (bucket) ;
        free (fill) ;
    }

    free (unsorted) ;
    free (position) ;

    /* Peak of the stack: contributions waiting + current front */

    size_t *size = NEW (size_t, ns + 1) ;
    if (!size) return TDICE_FAILURE ;

    size_t top = 0 ;
    int depth = 0 ;
    s->StackSize = 0 ;
    for (int k = 0 ; k < ns ; k++)
    {
        size_t rows  = s->RowsPtr [k+1] - s->RowsPtr [k] ;
        size_t front = rows + (size_t) (s->First [k+1] - s->First [k]) ;

        if (top + front * front > s->StackSize) s->StackSize = top + front * front ;

        for (int c = 0 ; c < s->NChildren [k] ; c++) top -= size [--depth] ;
        size [depth++] = rows * rows ;
        top += rows * rows ;
    }
    free (size) ;

    return result ;
}

/******************************************************************************/

/* Analyzes the ordering in s->Perm (updated with an equivalent postorder) and
 * returns the estimated cost of a factorization and the given solutions */

static double analyze
    (DirectSolver_t *s, const int *ptr, const int *adj, int *parent, int *count,
     int *work, int solutions)
{
    int n = s->n ;

    for (int i = 0 ; i < n ; i++) s->InvPerm [s->Perm [i]] = i ;

    elimination_tree (n, ptr, adj, s->Perm, s->InvPerm, parent, work) ;
    postorder        (n, s->Perm, s->InvPerm, parent, work) ;
    column_counts    (n, ptr, adj, s->Perm, s->InvPerm, parent, count, work) ;

    double nonzeros = 0.0, flops = 0.0 ;
    for (int j = 0 ; j < n ; j++)
    {
        nonzeros += count [j] ;
        flops    += (double) count [j] * count [j] ;
    }
    return flops * SECONDS_PER_FLOP + nonzeros * SECONDS_PER_NONZERO * solutions ;
}

/* perm [position [i]] = i. Returns 0 if position is not a permutation */

static int invert_permutation (int n, const LUIndex_t *position, int *perm)
{
    for (int i = 0 ; i < n ; i++) perm [i] = -1 ;
    for (int i = 0 ; i < n ; i++)
    {
        if (position [i] < 0 || position [i] >= n || perm [position [i]] != -1) return 0 ;
        perm [position [i]] = i ;
    }
    return 1 ;
}

/******************************************************************************/

DirectSolver_t *direct_solver_create
(
    LUIndex_t        size,
    const LUIndex_t *column_pointers,
    const LUIndex_t *row_indices,
    const double   (*coordinates)[3],
    CandidateOrder_t candidate,
    void            *context,
    int              solutions
)
{
    if (   size <= 0 || size > INT32_MAX / 8 || coordinates == NULL
        || column_pointers [size] > INT32_MAX / 2) return NULL ;

    DirectSolver_t *s = (DirectSolver_t *) calloc (1, sizeof *s) ;
    if (s == NULL) return NULL ;

    int n = s->n = (int) size ;
    int *ptr = NULL, *adj = NULL ;
    int *parent = NEW (int, n), *count = NEW (int, n), *work = NEW (int, 4 * (size_t) n) ;
    double *nonzeros = NEW (double, n) ;

    s->Perm    = NEW (int, n) ;
    s->InvPerm = NEW (int, n) ;
    s->First   = NEW (int, n + 1) ;

    int ok = parent && count && work && nonzeros && s->Perm && s->InvPerm && s->First
        && build_rows  (s, column_pointers, row_indices) == TDICE_SUCCESS
        && build_graph (s, column_pointers, row_indices, &ptr, &adj) == TDICE_SUCCESS
        && nested_dissection (n, ptr, adj, coordinates, s->Perm) == TDICE_SUCCESS ;

    double cost = ok ? analyze (s, ptr, adj, parent, count, work, solutions) : 0.0 ;

    double fill = 0.0 ;
    for (int j = 0 ; ok && j < n ; j++) fill += count [j] ;

    if (ok && candidate != NULL && solutions > 1 && fill < MAX_CANDIDATE_FILL * n)
    {
        /* Keep the candidate ordering if it is better. Otherwise restore the
         * first one: it is postordered, repeating the analysis is harmless. */

        int *dissection = NEW (int, n) ;
        ok = dissection != NULL ;
        if (ok)
        {
            memcpy (dissection, s->Perm, sizeof (int) * (size_t) n) ;

            if (   !invert_permutation (n, candidate (context), s->Perm)
                || analyze (s, ptr, adj, parent, count, work, solutions) > cost)
            {
                memcpy (s->Perm, dissection, sizeof (int) * (size_t) n) ;
                analyze (s, ptr, adj, parent, count, work, solutions) ;
            }
        }
        free (dissection) ;
    }

    if (ok)
    {
        find_supernodes (s, parent, count, nonzeros) ;

        ok = supernode_structure (s, ptr, adj, parent, count, work) == TDICE_SUCCESS ;
    }

    free (ptr) ;
    free (adj) ;
    free (parent) ;
    free (count) ;
    free (work) ;
    free (nonzeros) ;

    if (ok)
    {
        s->L        = NEW (float,  s->PanelPtr [s->NSuper]) ;
        s->InvD     = NEW (float,  n) ;
        s->Work     = NEW (float,  n) ;
        s->Local    = NEW (float,  s->MaxFront) ;
        s->Trial    = NEW (double, n) ;
        s->Solution = (double *) calloc ((size_t) n, sizeof (double)) ;

        s->LastB    = NEW (double, n) ;

        ok = s->L && s->InvD && s->Work && s->Local && s->Trial && s->Solution && s->LastB ;

        for (int i = 0 ; i < HISTORY ; i++)
        {
            s->DeltaB [i] = NEW (float, n) ;
            s->DeltaX [i] = NEW (float, n) ;
            ok = ok && s->DeltaB [i] && s->DeltaX [i] ;
        }
    }

    if (!ok)
    {
        direct_solver_destroy (s) ;
        return NULL ;
    }

    return s ;
}

/******************************************************************************/

void direct_solver_destroy (DirectSolver_t *s)
{
    if (s == NULL) return ;

    free (s->RowPtr) ;    free (s->ColInd) ;   free (s->FromCCS) ; free (s->Values) ;
    free (s->ColPtr) ;    free (s->RowInd) ;   free (s->ToRows) ;
    free (s->Perm) ;      free (s->InvPerm) ;  free (s->First) ;   free (s->NChildren) ;
    free (s->RowsPtr) ;   free (s->Rows) ;     free (s->PanelPtr) ;
    free (s->L) ;         free (s->UtStorage) ; free (s->InvD) ;
    free (s->Solution) ;  free (s->Trial) ;    free (s->Work) ;    free (s->Local) ;
    free (s->LastB) ;
    for (int i = 0 ; i < HISTORY ; i++) { free (s->DeltaB [i]) ; free (s->DeltaX [i]) ; }
    free (s) ;
}

/******************************************************************************/
/*                          Numerical factorization                           */
/******************************************************************************/

/* Partial LU factorization, without pivoting, of the first k columns and rows
 * of the m x m matrix F. */

static Error_t factorize_lu (float *F, int m, int k)
{
#define AT(i,j) (F + (size_t) (i) + (size_t) (j) * (size_t) m)

    for (int b = 0 ; b < k ; b += LU_BLOCK)
    {
        int nb = k - b < LU_BLOCK ? k - b : LU_BLOCK, e = b + nb ;

        for (int j = b ; j < e ; j++)
        {
            float pivot = *AT (j,j) ;
            if (!(fabsf (pivot) > FLT_MIN) || !isfinite (pivot)) return TDICE_FAILURE ;

            float *restrict cj = AT (0,j) ;
            for (int i = j + 1 ; i < e ; i++) cj [i] /= pivot ;
            for (int c = j + 1 ; c < e ; c++)
            {
                float *restrict cc = AT (0,c), f = cc [j] ;
                for (int i = j + 1 ; i < e ; i++) cc [i] -= cj [i] * f ;
            }
        }

        if (e == m) break ;

        cblas_strsm (CblasColMajor, CblasRight, CblasUpper, CblasNoTrans, CblasNonUnit,
                     m - e, nb, 1.0f, AT (b,b), m, AT (e,b), m) ;
        cblas_strsm (CblasColMajor, CblasLeft, CblasLower, CblasNoTrans, CblasUnit,
                     nb, m - e, 1.0f, AT (b,b), m, AT (b,e), m) ;

        if (e < k)
        {
            cblas_sgemm (CblasColMajor, CblasNoTrans, CblasNoTrans, m - e, k - e, nb,
                         -1.0f, AT (e,b), m, AT (b,e), m, 1.0f, AT (e,e), m) ;
            if (k < m)
                cblas_sgemm (CblasColMajor, CblasNoTrans, CblasNoTrans, k - e, m - k, nb,
                             -1.0f, AT (e,b), m, AT (b,k), m, 1.0f, AT (e,k), m) ;
        }
    }

    if (k < m)
        cblas_sgemm (CblasColMajor, CblasNoTrans, CblasNoTrans, m - k, m - k, k,
                     -1.0f, AT (k,0), m, AT (0,k), m, 1.0f, AT (k,k), m) ;

    return TDICE_SUCCESS ;
}

/* Same for a symmetric positive definite matrix, using the lower part only */

static Error_t factorize_cholesky (float *F, int m, int k)
{
    int info = 0, r = m - k ;

    spotrf_ ("L", &k, F, &m, &info) ;
    if (info != 0) return TDICE_FAILURE ;

    if (r > 0)
    {
        cblas_strsm (CblasColMajor, CblasRight, CblasLower, CblasTrans, CblasNonUnit,
                     r, k, 1.0f, F, m, AT (k,0), m) ;
        cblas_ssyrk (CblasColMajor, CblasLower, CblasNoTrans, r, k,
                     -1.0f, AT (k,0), m, 1.0f, AT (k,k), m) ;
    }
    return TDICE_SUCCESS ;
}

/* Adds the contribution of a child to the front of its parent */

static void extend_add
    (float *restrict F, int m, const float *restrict C, int r, const int *index, int symmetric)
{
    for (int j = 0 ; j < r ; j++, C += r)
    {
        float *restrict column = F + (size_t) index [j] * (size_t) m ;

        for (int i = symmetric ? j : 0 ; i < r ; )
        {
            /* index is increasing: look for a run of consecutive rows */

            int begin = i, offset = index [i] - i ;
            if (index [r-1] - (r-1) == offset) i = r ;
            else do i++ ; while (i < r && index [i] - i == offset) ;

            for (int t = begin ; t < i ; t++) column [t + offset] += C [t] ;
        }
    }
}

static Error_t multifrontal (DirectSolver_t *s, int symmetric)
{
    int    n = s->n, ns = s->NSuper ;
    Error_t result = TDICE_SUCCESS ;

    float *stack    = NEW (float, s->StackSize) ;
    int    *map      = NEW (int, n) ;
    int    *index    = NEW (int, s->MaxFront) ;
    int    *children = NEW (int, ns) ;

    if (!stack || !map || !index || !children) { result = TDICE_FAILURE ; ns = 0 ; }

    size_t top = 0 ;
    int depth = 0 ;

    unsigned int mode = flush_subnormals () ;

    for (int k = 0 ; k < ns ; k++)
    {
        int first = s->First [k], cols = s->First [k+1] - first ;
        int r = (int) (s->RowsPtr [k+1] - s->RowsPtr [k]), m = cols + r ;
        const int *rows = s->Rows + s->RowsPtr [k] ;

        float *F = stack + top ;
        if (symmetric)
            for (int j = 0 ; j < m ; j++) memset (AT (j,j), 0, sizeof (float) * (size_t) (m - j)) ;
        else
            memset (F, 0, sizeof (float) * (size_t) m * (size_t) m) ;

        for (int j = 0 ; j < cols ; j++) map [first + j] = j ;
        for (int i = 0 ; i < r    ; i++) map [rows [i]]  = cols + i ;

        /* Columns of A from the diagonal block down and, if not symmetric,
         * the rows of A on the right of the diagonal block. */

        for (int j = 0 ; j < cols ; j++)
        {
            int old = s->Perm [first + j] ;
            for (int e = s->ColPtr [old] ; e < s->ColPtr [old+1] ; e++)
            {
                int row = s->InvPerm [s->RowInd [e]] ;
                if (row >= (symmetric ? first + j : first))
                    *AT (map [row], j) += (float) s->Values [s->ToRows [e]] ;
            }
            if (!symmetric)
                for (int e = s->RowPtr [old] ; e < s->RowPtr [old+1] ; e++)
                {
                    int column = s->InvPerm [s->ColInd [e]] ;
                    if (column >= first + cols)
                        *AT (j, map [column]) += (float) s->Values [e] ;
                }
        }

        size_t base = top ;
        for (int c = 0 ; c < s->NChildren [k] ; c++)
        {
            int child = children [--depth] ;
            const int *child_rows = s->Rows + s->RowsPtr [child] ;
            int cr = (int) (s->RowsPtr [child+1] - s->RowsPtr [child]) ;

            base -= (size_t) cr * (size_t) cr ;
            for (int i = 0 ; i < cr ; i++) index [i] = map [child_rows [i]] ;
            extend_add (F, m, stack + base, cr, index, symmetric) ;
        }

        result = symmetric ? factorize_cholesky (F, m, cols) : factorize_lu (F, m, cols) ;
        if (result != TDICE_SUCCESS) break ;

        /* Store the factors, scaled to have unit diagonals */

        float *L = s->L + s->PanelPtr [k] ;
        for (int j = 0 ; j < cols ; j++, L += m)
        {
            const float *column = AT (0,j) ;
            float inverse = 1.0f / column [j] ;

            memset (L, 0, sizeof (float) * (size_t) j) ;
            L [j] = 1.0f ;

            if (symmetric)
            {
                s->InvD [first + j] = inverse * inverse ;
                for (int i = j + 1 ; i < m ; i++) L [i] = column [i] * inverse ;
            }
            else
            {
                s->InvD [first + j] = inverse ;
                for (int i = j + 1 ; i < m ; i++) L [i] = column [i] ;

            }
        }

        /* U' is transposed by blocks of rows, to use the cache efficiently */

        if (!symmetric)
            for (int b = 0 ; b < m ; b += 16)
            {
                int e = b + 16 < m ? b + 16 : m ;
                float *U = s->Ut + s->PanelPtr [k] ;
                for (int j = 0 ; j < cols ; j++, U += m)
                {
                    const float *row = AT (j,0) ;
                    float inverse = s->InvD [first + j] ;
                    for (int i = b ; i < e ; i++)
                        U [i] = i > j ? row [(size_t) i * (size_t) m] * inverse : i == j ;
                }
            }

        /* The contribution block replaces the ones of the children */

        float *C = stack + base ;
        for (int j = 0 ; j < r ; j++)
        {
            int skip = symmetric ? j : 0 ;
            memmove (C + (size_t) j * (size_t) r + skip, AT (cols + skip, cols + j),
                     sizeof (float) * (size_t) (r - skip)) ;
        }
        top = base + (size_t) r * (size_t) r ;
        children [depth++] = k ;
    }
#undef AT

    restore_mode (mode) ;

    free (stack) ;
    free (map) ;
    free (index) ;
    free (children) ;

    return result ;
}

/* Checks whether A is symmetric up to rounding errors (that are corrected by
 * the refinement). Column indices are sorted within each row. */

static int is_symmetric (const DirectSolver_t *s, const SystemMatrixCoeff_t *values)
{
    int symmetric = 1 ;
    int *next = NEW (int, s->n) ;
    if (next == NULL) return 0 ;

    memcpy (next, s->RowPtr, sizeof (int) * (size_t) s->n) ;

    /* Visiting rows in order, the elements (j,i) of each row j are found in
     * increasing order of i: one cursor per row is enough. */

    for (int i = 0 ; i < s->n && symmetric ; i++)
        for (int e = s->RowPtr [i] ; e < s->RowPtr [i+1] ; e++)
        {
            int j = s->ColInd [e], t = next [j]++ ;
            if (t >= s->RowPtr [j+1] || s->ColInd [t] != i) { symmetric = 0 ; break ; }

            double a = values [s->FromCCS [e]], b = values [s->FromCCS [t]] ;
            if (!(fabs (a - b) <= 1e-12 * fabs (a))) { symmetric = 0 ; break ; }
        }

    free (next) ;
    return symmetric ;
}

Error_t direct_solver_factorize (DirectSolver_t *s, const SystemMatrixCoeff_t *values)
{
    int nnz = s->RowPtr [s->n] ;

    int symmetric = is_symmetric (s, values) ;

    for (int e = 0 ; e < nnz ; e++) s->Values [e] = values [s->FromCCS [e]] ;

    s->Rate  = 0.0 ;
    s->Steps = 0 ;
    s->InverseNorm = 0.0 ;

    if (symmetric)
    {
        s->Ut = s->L ;
        if (multifrontal (s, 1) == TDICE_SUCCESS) return TDICE_SUCCESS ;
    }

    if (s->UtStorage == NULL)
        s->UtStorage = NEW (float, s->PanelPtr [s->NSuper]) ;
    if (s->UtStorage == NULL) return TDICE_FAILURE ;

    s->Ut = s->UtStorage ;
    return multifrontal (s, 0) ;
}

/******************************************************************************/
/*                                 Solution                                   */
/******************************************************************************/

/* y -= P x and x -= P' y for a panel P with nc (1, 2, 4 or 8) columns */

FORCE_INLINE void panel_multiply
    (int nc, int m, const float *restrict P, int ld, const float *restrict x, float *restrict y)
{
    const float *p0 = P,                    *p1 = P + ld ;
    const float *p2 = P + 2 * (size_t) ld,  *p3 = P + 3 * (size_t) ld ;
    const float *p4 = P + 4 * (size_t) ld,  *p5 = P + 5 * (size_t) ld ;
    const float *p6 = P + 6 * (size_t) ld,  *p7 = P + 7 * (size_t) ld ;

    #pragma omp simd
    for (int i = 0 ; i < m ; i++)
    {
        float t = p0 [i] * x [0] ;
        if (nc > 1) t += p1 [i] * x [1] ;
        if (nc > 2) t += p2 [i] * x [2] + p3 [i] * x [3] ;
        if (nc > 4) t += p4 [i] * x [4] + p5 [i] * x [5] + p6 [i] * x [6] + p7 [i] * x [7] ;
        y [i] -= t ;
    }
}

FORCE_INLINE void panel_multiply_transposed
    (int nc, int m, const float *restrict P, int ld, const float *restrict y, float *restrict x)
{
    const float *p0 = P,                    *p1 = P + ld ;
    const float *p2 = P + 2 * (size_t) ld,  *p3 = P + 3 * (size_t) ld ;
    const float *p4 = P + 4 * (size_t) ld,  *p5 = P + 5 * (size_t) ld ;
    const float *p6 = P + 6 * (size_t) ld,  *p7 = P + 7 * (size_t) ld ;
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0 ;

    #pragma omp simd reduction(+:s0,s1,s2,s3,s4,s5,s6,s7)
    for (int i = 0 ; i < m ; i++)
    {
        float t = y [i] ;
        s0 += p0 [i] * t ;
        if (nc > 1) s1 += p1 [i] * t ;
        if (nc > 2) { s2 += p2 [i] * t ; s3 += p3 [i] * t ; }
        if (nc > 4) { s4 += p4 [i] * t ; s5 += p5 [i] * t ; s6 += p6 [i] * t ; s7 += p7 [i] * t ; }
    }

    x [0] -= s0 ;
    if (nc > 1) x [1] -= s1 ;
    if (nc > 2) { x [2] -= s2 ; x [3] -= s3 ; }
    if (nc > 4) { x [4] -= s4 ; x [5] -= s5 ; x [6] -= s6 ; x [7] -= s7 ; }
}

/* Eliminates nc unknowns of a unit triangular block and updates the others */

FORCE_INLINE void forward_block (int nc, int m, const float *P, int ld, float *w)
{
    for (int j = 0 ; j < nc ; j++)
        for (int i = j + 1 ; i < nc ; i++) w [i] -= P [i + (size_t) j * ld] * w [j] ;

    panel_multiply (nc, m - nc, P + nc, ld, w, w + nc) ;
}

FORCE_INLINE void backward_block (int nc, int m, const float *P, int ld, float *w)
{
    panel_multiply_transposed (nc, m - nc, P + nc, ld, w + nc, w) ;

    for (int j = nc - 1 ; j >= 0 ; j--)
        for (int i = j + 1 ; i < nc ; i++) w [j] -= P [i + (size_t) j * ld] * w [i] ;
}

/* Blocks are 8 columns wide, the remainder is split in 4 + 2 + 1 */

FORCE_INLINE int next_width (int left)
{
    return left >= 8 ? 8 : left >= 4 ? 4 : left >= 2 ? 2 : 1 ;
}

FORCE_INLINE void forward_body (const DirectSolver_t *s, float *restrict x, float *restrict w)
{
    for (int k = 0 ; k < s->NSuper ; k++)
    {
        int first = s->First [k], cols = s->First [k+1] - first ;
        const int *rows = s->Rows + s->RowsPtr [k] ;
        int r = (int) (s->RowsPtr [k+1] - s->RowsPtr [k]), m = cols + r ;
        const float *P = s->L + s->PanelPtr [k] ;

        memcpy (w, x + first, sizeof (float) * (size_t) cols) ;
        memset (w + cols, 0, sizeof (float) * (size_t) r) ;

        for (int j = 0 ; j < cols ; )
        {
            int nc = next_width (cols - j) ;
            const float *B = P + (size_t) j * m + j ;
            switch (nc)
            {
                case 8  : forward_block (8, m - j, B, m, w + j) ; break ;
                case 4  : forward_block (4, m - j, B, m, w + j) ; break ;
                case 2  : forward_block (2, m - j, B, m, w + j) ; break ;
                default : forward_block (1, m - j, B, m, w + j) ; break ;
            }
            j += nc ;
        }

        for (int j = 0 ; j < cols ; j++) x [first + j] = w [j] ;
        #pragma omp simd            /* rows are all different */
        for (int i = 0 ; i < r    ; i++) x [rows [i]] += w [cols + i] ;
    }
}

FORCE_INLINE void backward_body (const DirectSolver_t *s, float *restrict x, float *restrict w)
{
    for (int k = s->NSuper - 1 ; k >= 0 ; k--)
    {
        int first = s->First [k], cols = s->First [k+1] - first ;
        const int *rows = s->Rows + s->RowsPtr [k] ;
        int r = (int) (s->RowsPtr [k+1] - s->RowsPtr [k]), m = cols + r ;
        const float *P = s->Ut + s->PanelPtr [k] ;

        for (int j = 0 ; j < cols ; j++) w [j] = x [first + j] * s->InvD [first + j] ;
        #pragma omp simd
        for (int i = 0 ; i < r    ; i++) w [cols + i] = x [rows [i]] ;

        for (int done = 0 ; done < cols ; )
        {
            /* same blocks as above, from the last to the first */

            int left = cols - done ;
            int nc = (left & 7) == 0 ? 8 : left & -left ;
            int j  = left - nc ;
            const float *B = P + (size_t) j * m + j ;
            switch (nc)
            {
                case 8  : backward_block (8, m - j, B, m, w + j) ; break ;
                case 4  : backward_block (4, m - j, B, m, w + j) ; break ;
                case 2  : backward_block (2, m - j, B, m, w + j) ; break ;
                default : backward_block (1, m - j, B, m, w + j) ; break ;
            }
            done += nc ;
        }

        memcpy (x + first, w, sizeof (float) * (size_t) cols) ;
    }
}

/* work = b - A x, permuted. Returns its largest element */

FORCE_INLINE double residual_body
    (const DirectSolver_t *s, const double *restrict b, const double *restrict x,
     float *restrict work)
{
    double largest = 0.0 ;

    for (int i = 0 ; i < s->n ; i++)
    {
        double t = b [i] ;
        for (int e = s->RowPtr [i] ; e < s->RowPtr [i+1] ; e++)
            t -= s->Values [e] * x [s->ColInd [e]] ;
        work [s->InvPerm [i]] = (float) t ;
        largest = fabs (t) > largest ? fabs (t) : largest ;
    }
    return largest ;
}

/* Predicts the solution for b from the last ones: the change of b is
 * approximated, in the least squares sense, by a combination of the previous
 * changes, and the same combination is applied to the changes of solution.
 * The result is only a starting point, its accuracy is not critical. */

FORCE_INLINE void predict_body (const DirectSolver_t *s, const double *restrict b, double *restrict x)
{
    int n = s->n, m = s->Steps - 1 < HISTORY ? s->Steps - 1 : HISTORY ;

    memcpy (x, s->Solution, sizeof (double) * (size_t) n) ;
    if (m <= 0) return ;

    double g [HISTORY], G [HISTORY][HISTORY], c [HISTORY] = {0} ;
    const double *last = s->LastB ;

    for (int k = 0 ; k < m ; k++)
    {
        const float *d = s->DeltaB [k] ;
        double sum = 0.0 ;
        #pragma omp simd reduction(+:sum)
        for (int i = 0 ; i < n ; i++) sum += (b [i] - last [i]) * d [i] ;
        g [k] = sum ;
    }

    /* Cholesky factorization with diagonal pivoting of the Gram matrix,
     * stopped when the remaining changes are linearly dependent */

    int order [HISTORY], rank = 0 ;
    memcpy (G, s->Gram, sizeof G) ;
    for (int k = 0 ; k < m ; k++) order [k] = k ;

    for ( ; rank < m ; rank++)
    {
        int best = rank ;
        double best_ratio = 0.0 ;
        for (int k = rank ; k < m ; k++)
        {
            int o = order [k] ;
            double ratio = s->Gram [o][o] > 0.0 ? G [o][o] / s->Gram [o][o] : 0.0 ;
            if (ratio > best_ratio) { best = k ; best_ratio = ratio ; }
        }
        if (!(best_ratio > 1e-9)) break ;

        int p = order [best] ; order [best] = order [rank] ; order [rank] = p ;

        for (int k = rank + 1 ; k < m ; k++)
        {
            int o = order [k] ;
            double f = G [o][p] / G [p][p] ;
            for (int l = rank + 1 ; l < m ; l++) G [o][order [l]] -= f * G [p][order [l]] ;
            g [o] -= f * g [p] ;
        }
    }
    for (int k = rank - 1 ; k >= 0 ; k--)
    {
        int p = order [k] ;
        double t = g [p] ;
        for (int l = k + 1 ; l < rank ; l++) t -= G [p][order [l]] * c [order [l]] ;
        c [p] = t / G [p][p] ;
    }

    for (int k = 0 ; k < m ; k++)
    {
        const float *d = s->DeltaX [k] ;
        double f = c [k] ;
        #pragma omp simd
        for (int i = 0 ; i < n ; i++) x [i] += f * d [i] ;
    }
}

/* Records the solution x of the system with right hand side b */

FORCE_INLINE void record_body (DirectSolver_t *s, const double *restrict b, const double *restrict x)
{
    int n = s->n ;

    if (s->Steps > 0)
    {
        int slot = (s->Steps - 1) % HISTORY, m = s->Steps < HISTORY ? s->Steps : HISTORY ;
        float *restrict db = s->DeltaB [slot], *restrict dx = s->DeltaX [slot] ;
        const double *last_b = s->LastB, *last_x = s->Solution ;

        #pragma omp simd
        for (int i = 0 ; i < n ; i++)
        {
            db [i] = (float) (b [i] - last_b [i]) ;
            dx [i] = (float) (x [i] - last_x [i]) ;
        }
        for (int k = 0 ; k < m ; k++)
        {
            const float *d = s->DeltaB [k] ;
            double sum = 0.0 ;
            #pragma omp simd reduction(+:sum)
            for (int i = 0 ; i < n ; i++) sum += (double) db [i] * d [i] ;
            s->Gram [slot][k] = s->Gram [k][slot] = sum ;
        }
    }
    memcpy (s->LastB, b, sizeof (double) * (size_t) n) ;

    /* only the relation with HISTORY matters: do not overflow */
    if (++s->Steps > 1000 * HISTORY) s->Steps -= HISTORY ;
}

/* x += correction. Returns the largest correction and element of x */

FORCE_INLINE int correct_body
    (const DirectSolver_t *s, double *restrict x, double *correction, double *norm)
{
    double c = 0.0, m = 0.0, sum = 0.0 ;

    #pragma omp simd reduction(max:c,m) reduction(+:sum)
    for (int i = 0 ; i < s->n ; i++)
    {
        double d = s->Work [s->InvPerm [i]], t = x [i] + d ;
        x [i] = t ;
        sum  += t ;
        c = fabs (d) > c ? fabs (d) : c ;
        m = fabs (t) > m ? fabs (t) : m ;
    }
    *correction = c ;
    *norm       = m ;

    return isfinite (sum) ;
}

/* The kernels are compiled for several instruction sets and the best one is
 * selected at run time, so that the binary remains portable. */

typedef struct
{
    void (*Forward)  (const DirectSolver_t *, float *restrict, float *restrict) ;
    void (*Backward) (const DirectSolver_t *, float *restrict, float *restrict) ;
    double (*Residual) (const DirectSolver_t *, const double *restrict, const double *restrict, float *restrict) ;
    void (*Predict)  (const DirectSolver_t *, const double *restrict, double *restrict) ;
    void (*Record)   (DirectSolver_t *, const double *restrict, const double *restrict) ;
    int  (*Correct)  (const DirectSolver_t *, double *restrict, double *, double *) ;

} Kernels_t ;

#define KERNELS(suffix, attributes)                                                          \
    attributes static void forward_##suffix                                                  \
        (const DirectSolver_t *s, float *restrict x, float *restrict w)                      \
    { forward_body (s, x, w) ; }                                                             \
    attributes static void backward_##suffix                                                 \
        (const DirectSolver_t *s, float *restrict x, float *restrict w)                      \
    { backward_body (s, x, w) ; }                                                            \
    attributes static double residual_##suffix                                               \
        (const DirectSolver_t *s, const double *restrict b, const double *restrict x,        \
         float *restrict work)                                                               \
    { return residual_body (s, b, x, work) ; }                                               \
    attributes static void predict_##suffix                                                  \
        (const DirectSolver_t *s, const double *restrict b, double *restrict x)              \
    { predict_body (s, b, x) ; }                                                             \
    attributes static void record_##suffix                                                   \
        (DirectSolver_t *s, const double *restrict b, const double *restrict x)              \
    { record_body (s, b, x) ; }                                                              \
    attributes static int correct_##suffix                                                   \
        (const DirectSolver_t *s, double *restrict x, double *correction, double *norm)      \
    { return correct_body (s, x, correction, norm) ; }                                       \
    static const Kernels_t kernels_##suffix =                                                \
    {                                                                                        \
        forward_##suffix, backward_##suffix, residual_##suffix,                              \
        predict_##suffix, record_##suffix,   correct_##suffix                                \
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

/* s->Work = A^-1 s->Work, in single precision */

static void sweep (DirectSolver_t *s, const Kernels_t *kernels)
{
    unsigned int mode = flush_subnormals () ;

    kernels->Forward  (s, s->Work, s->Local) ;
    kernels->Backward (s, s->Work, s->Local) ;

    restore_mode (mode) ;
}

/* If no element out of the diagonal of A is positive and there is a y > 0 such
 * that A y = (1 1 .. 1) then A is an M-matrix, its inverse is not negative and
 * the infinity norm of the inverse is exactly the largest element of y.
 * This holds for all the stacks without liquid cooling. */

static void bound_inverse (DirectSolver_t *s, const Kernels_t *kernels)
{
    s->InverseNorm = -1.0 ;             /* not available */

    for (int i = 0 ; i < s->n ; i++)
        for (int e = s->RowPtr [i] ; e < s->RowPtr [i+1] ; e++)
            if (s->ColInd [e] != i && s->Values [e] > 0.0) return ;

    for (int i = 0 ; i < s->n ; i++) s->Work [i] = 1.0f ;

    sweep (s, kernels) ;

    /* y has a relative error in the order of Rate: check A y to be safe */

    double largest = 0.0 ;
    for (int i = 0 ; i < s->n ; i++)
    {
        double y = s->Work [s->InvPerm [i]], t = 0.0 ;
        if (!(y > 0.0)) return ;
        if (y > largest) largest = y ;
        for (int e = s->RowPtr [i] ; e < s->RowPtr [i+1] ; e++)
            t += s->Values [e] * s->Work [s->InvPerm [s->ColInd [e]]] ;
        if (!(t > 0.5)) return ;
    }

    /* A y >= 1/2 implies A^-1 (1 1 .. 1) <= 2 y */

    s->InverseNorm = 2.0 * largest ;
}

/* s->Trial is the solution for the given right hand side, that it replaces */

static void accept (DirectSolver_t *s, const Kernels_t *kernels, double *vector)
{
    double *x = s->Trial ;

    kernels->Record (s, vector, x) ;

    s->Trial    = s->Solution ;
    s->Solution = x ;

    memcpy (vector, x, sizeof (double) * (size_t) s->n) ;
}

Error_t direct_solver_solve (DirectSolver_t *s, double *vector)
{
    const Kernels_t *kernels = select_kernels () ;
    double *x = s->Trial, previous = 0.0 ;

    if (s->Steps == HISTORY && s->InverseNorm == 0.0) bound_inverse (s, kernels) ;

    kernels->Predict (s, vector, x) ;

    for (int iteration = 0 ; iteration < MAX_ITERATIONS ; iteration++)
    {
        double correction, norm ;

        double r = kernels->Residual (s, vector, x, s->Work) ;

        /* If the prediction is already as accurate as required, use it */

        if (iteration == 0 && s->InverseNorm > 0.0 && s->Steps > 0
            && r * s->InverseNorm <= TOLERANCE * s->Norm)
        {
            accept (s, kernels, vector) ;
            return TDICE_SUCCESS ;
        }

        sweep (s, kernels) ;

        if (!kernels->Correct (s, x, &correction, &norm)) return TDICE_FAILURE ;

        /* The error left is estimated with the reduction observed so far.
         * It is unknown (Rate = 0) for the first system after a factorization,
         * that is therefore refined at least once. */

        double target = TOLERANCE * norm ;

        if (iteration > 0 && previous > 0.0 && correction > 1e-15 * norm)
        {
            double rate = correction / previous ;
            if (rate > s->Rate) s->Rate = rate ;
        }

        if (   correction <= target
            || (s->Rate > 0.0 && 2.0 * s->Rate * correction <= target))
        {
            s->Norm = norm ;
            accept (s, kernels, vector) ;
            return TDICE_SUCCESS ;
        }

        if (iteration > 0 && correction > 0.5 * previous) return TDICE_FAILURE ;

        previous = correction ;
    }

    return TDICE_FAILURE ;
}
