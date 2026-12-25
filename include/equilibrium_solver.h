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

#ifndef _3DICE_EQUILIBRIUM_SOLVER_
#define _3DICE_EQUILIBRIUM_SOLVER_

/*! \file equilibrium_solver.h
 *
 *  End of a slot without its time steps.
 *
 *  The power is constant during a slot. If the slot is much longer than the
 *  time constants of the chip then it ends in the steady state, that does not
 *  depend on how the slot began. The solver proves it before it is used: with
 *  A = R + G (R = capacity / step time) and a vector v > 0 such that
 *
 *      (G v)i >= u (R v)i       for every cell i
 *
 *  the distance from the steady state, measured relative to v, is divided at
 *  least by 1 + u in every step. After all the steps of the slot what is left
 *  must be below the rounding error of the temperatures.
 *
 *  The steady state is found with the conjugate gradient method, preconditioned
 *  with an incomplete Cholesky factorization.
 */

#ifdef __cplusplus
extern "C"
{
#endif

/******************************************************************************/

#include "types.h"

    /*! Opaque type storing the matrix and its incomplete factorization */

    typedef struct EquilibriumSolver_t EquilibriumSolver_t ;

    /*! Prepares the solver
     *
     * \param size            order of the matrix
     * \param column_pointers CCS column pointers
     * \param row_indices     CCS row indices, sorted in every column
     * \param values          CCS values of the matrix A
     * \param rates           capacity of each cell divided by the step time
     * \param steps           number of steps in a slot, 0 if only the steady state is
     *                        requested
     *
     * \return \c NULL if the matrix is not symmetric (there are coolants), if a
     *         slot may end before the steady state, or if memory is exhausted
     */

    EquilibriumSolver_t *equilibrium_solver_create
    (
        CellIndex_t                size,
        const LUIndex_t           *column_pointers,
        const LUIndex_t           *row_indices,
        const SystemMatrixCoeff_t *values,
        const double              *rates,
        Quantity_t                 steps
    ) ;

    /*! Heat that every cell gives to the ambient for each kelvin: the sums of
     *  the rows of G */

    const double *equilibrium_solver_losses (const EquilibriumSolver_t *solver) ;

    /*! Solves G x = b
     *
     * \return \c TDICE_FAILURE if the required accuracy is not reached
     */

    Error_t equilibrium_solver_solve

        (EquilibriumSolver_t *solver, const double *b, double *x) ;

    /*! Releases the memory (\c NULL is accepted) */

    void equilibrium_solver_destroy (EquilibriumSolver_t *solver) ;

/******************************************************************************/

#ifdef __cplusplus
}
#endif

#endif /* _3DICE_EQUILIBRIUM_SOLVER_ */
