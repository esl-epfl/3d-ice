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

#ifndef _3DICE_DIRECT_SOLVER_
#define _3DICE_DIRECT_SOLVER_

/*! \file direct_solver.h
 *
 *  Sparse direct solver specialized for the matrices built by 3D-ICE.
 *
 *  The matrix has a (nearly) symmetric pattern, its unknowns have a known
 *  position in space and it can be factorized without pivoting. This allows:
 *
 *   - a fill reducing ordering based on geometric nested dissection
 *   - a symbolic analysis that is computed once and reused if the values change
 *   - a supernodal multifrontal factorization based on level 3 BLAS
 *     (LDL' if the values are symmetric, LDU otherwise)
 *
 *  Factors are computed in single precision. Solutions are then refined to
 *  full double precision accuracy against the original matrix. In a transient
 *  simulation the previous steps are used to predict the starting point, that
 *  is usually so close to the solution that one correction is enough.
 */

#ifdef __cplusplus
extern "C"
{
#endif

/******************************************************************************/

#include "types.h"

    /*! Opaque type storing ordering, symbolic analysis and factors */

    typedef struct DirectSolver_t DirectSolver_t ;

    /*! Function computing an alternative ordering */

    typedef const LUIndex_t *(*CandidateOrder_t) (void *context) ;

    /*! Computes the ordering and the symbolic factorization
     *
     * \param size            number of unknowns
     * \param column_pointers CCS column pointers (\a size + 1 elements)
     * \param row_indices     CCS row indices
     * \param coordinates     position of each unknown. Only the relative order
     *                        along each axis matters, and it only affects
     *                        performance, not correctness.
     * \param candidate       optional (can be \c NULL) function returning the
     *                        position of each unknown in another ordering. It
     *                        is only called if that ordering may be better than
     *                        the one based on the coordinates.
     * \param context         argument for \a candidate
     * \param solutions       expected number of systems to solve for each
     *                        factorization, used to compare the orderings
     *
     * \return the solver, or \c NULL if it cannot be created
     */

    DirectSolver_t *direct_solver_create
    (
        LUIndex_t        size,
        const LUIndex_t *column_pointers,
        const LUIndex_t *row_indices,
        const double   (*coordinates)[3],
        CandidateOrder_t candidate,
        void            *context,
        int              solutions
    ) ;

    /*! Computes the factors for the given values
     *
     *  Can be called again when only the values change.
     *
     * \return \c TDICE_FAILURE if memory is exhausted or a pivot is not usable
     */

    Error_t direct_solver_factorize
        (DirectSolver_t *solver, const SystemMatrixCoeff_t *values) ;

    /*! Solves the linear system
     *
     * \param solver the factorized matrix
     * \param vector in input the right hand side, in output the solution.
     *
     * \return \c TDICE_FAILURE if the refinement does not converge. In this
     *         case \a vector is not modified.
     */

    Error_t direct_solver_solve (DirectSolver_t *solver, double *vector) ;

    /*! Releases the solver (\c NULL is accepted) */

    void direct_solver_destroy (DirectSolver_t *solver) ;

/******************************************************************************/

#ifdef __cplusplus
}
#endif

#endif /* _3DICE_DIRECT_SOLVER_ */
