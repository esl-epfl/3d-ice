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

#ifndef _3DICE_SPECTRAL_SOLVER_
#define _3DICE_SPECTRAL_SOLVER_

/*! \file spectral_solver.h
 *
 *  Direct solver for uniform grids, that avoids factorizing the matrix.
 *
 *  If the coefficients do not change along one direction of the grid, then a
 *  cosine transform along that direction splits the linear system in many
 *  small independent ones (one per frequency), that are block tridiagonal with
 *  blocks as large as the number of layers. This is exact, not approximated.
 *
 *  With 4RM microchannels walls and channels alternate along the direction of
 *  the transform. The two sets of columns are transformed separately, and each
 *  frequency couples one unknown of each set. The first and last interfaces,
 *  that have another conductance, are treated with the Woodbury identity.
 *
 *  The structure is not assumed: it is searched in the values of the matrix.
 *  Residuals are always computed with the original matrix.
 */

#ifdef __cplusplus
extern "C"
{
#endif

/******************************************************************************/

#include "types.h"

    /*! Opaque type storing the transformed matrix */

    typedef struct SpectralSolver_t SpectralSolver_t ;

    /*! Analyzes and transforms the matrix
     *
     *  Unknowns are numbered by layer, then row, then column.
     *
     * \param layers          number of layers
     * \param rows            number of rows
     * \param columns         number of columns
     * \param column_pointers CCS column pointers
     * \param row_indices     CCS row indices
     * \param values          CCS values
     * \param solutions       expected number of systems to solve
     *
     * \return the solver, or \c NULL if the matrix does not have the required
     *         structure (or memory is exhausted)
     */

    SpectralSolver_t *spectral_solver_create
    (
        CellIndex_t                layers,
        CellIndex_t                rows,
        CellIndex_t                columns,
        const LUIndex_t           *column_pointers,
        const LUIndex_t           *row_indices,
        const SystemMatrixCoeff_t *values,
        int                        solutions
    ) ;

    /*! Solves the linear system
     *
     * \param solver the transformed matrix
     * \param vector in input the right hand side, in output the solution.
     *
     * \return \c TDICE_FAILURE if the required accuracy is not reached. In this
     *         case \a vector is not modified.
     */

    Error_t spectral_solver_solve (SpectralSolver_t *solver, double *vector) ;

    /*! Prepares the simulation of many time steps at once
     *
     *  A step solves <tt>A x' = sources + rates * x</tt>. If the coefficients of
     *  every layer are constant, then cosine transforms along rows and columns
     *  leave a small system for each couple of frequencies (as large as the
     *  number of layers), and the state after \a steps steps with the same
     *  sources is a product with a small matrix, that is computed once. The
     *  result is the one of the single steps, not of a longer time step.
     *
     * \param rates capacity of each cell divided by the step time
     * \param steps number of steps
     *
     * \return \c NULL if the matrix does not have the required structure, if
     *         it is not worth, or if memory is exhausted. The other parameters
     *         are the ones of \a spectral_solver_create
     */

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
    ) ;

    /*! Advances the temperatures by the number of steps given to
     *  \a spectral_propagator_create
     *
     * \return \c TDICE_FAILURE if the result is not finite. In this case
     *         \a temperatures is not modified.
     */

    Error_t spectral_propagator_advance
    (
        SpectralSolver_t *solver,
        const double     *sources,
        const double     *rates,
        double           *temperatures
    ) ;

    /*! Releases the solver (\c NULL is accepted) */

    void spectral_solver_destroy (SpectralSolver_t *solver) ;

/******************************************************************************/

#ifdef __cplusplus
}
#endif

#endif /* _3DICE_SPECTRAL_SOLVER_ */
