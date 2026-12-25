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

#ifndef _3DICE_MODAL_STEPPER_
#define _3DICE_MODAL_STEPPER_

/*! \file modal_stepper.h
 *
 *  Time steps in the space of the transformed temperatures.
 *
 *  If the matrix can be transformed (see spectral_solver.h) there is no need to
 *  go back to the temperatures of the cells after every step: a step only
 *  couples the unknowns with the same frequencies. The sources are transformed
 *  when they change, and the temperatures are computed only for the cells that
 *  are observed: single cells at every step, or a layer when it is needed.
 *
 *  The unknowns are the changes of temperature. With A = C/dt + G:
 *
 *      A d(1)   = sources + C/dt x(0) - A x(0)      x(k) = x(k-1) + d(k)
 *      A d(k+1) = C/dt d(k) + change of the sources
 *
 *  so that rounding errors are relative to the changes, that vanish as the
 *  temperatures settle. Frequencies whose change is negligible are skipped
 *  until the sources change again: most of them settle in a few steps.
 */

#ifdef __cplusplus
extern "C"
{
#endif

/******************************************************************************/

#include "types.h"
#include "spectral_solver.h"

    /*! Opaque type storing the state of the simulation */

    typedef struct ModalStepper_t ModalStepper_t ;

    /*! Prepares a simulation. All the changes of temperature are zero
     *
     * \param solver solver returned by \a spectral_model_create . It is released
     *               by \a modal_stepper_destroy , or if this function fails
     * \param rates  capacity divided by the step time of the inner cells of each
     *               layer: first the cells with even position along the direction
     *               of the transform, then the odd ones (only if they differ).
     *               \c NULL for steady state simulations
     * \param largest order of magnitude of the temperatures: changes are
     *               negligible if they do not modify a number as large as this
     * \param probes number of cells to observe
     * \param cells  layer, row and column of each one
     *
     * \return \c NULL if memory is exhausted
     */

    ModalStepper_t *modal_stepper_create
    (
        SpectralSolver_t   *solver,
        const double       *rates,
        double              largest,
        int                 probes,
        const CellIndex_t (*cells) [3]
    ) ;

    /*! Adds a change of the sources of a layer, from the next step on
     *
     * \param field change of the source of each cell of the layer
     */

    void modal_stepper_add_sources (ModalStepper_t *stepper, CellIndex_t layer, double *field) ;

    /*! Same as \a modal_stepper_add_sources , if the sources are constant along
     *  the direction of the transform (for inner cells)
     *
     * \param odd     0 for the cells in even positions, 1 for the odd ones
     * \param profile value for each position in the other direction
     */

    void modal_stepper_add_profile
        (ModalStepper_t *stepper, CellIndex_t layer, int odd, const double *profile) ;

    /*! Simulates some steps
     *
     * \param observed if not \c NULL, total change of temperature of the
     *                 observed cells after every step [steps x probes]
     *
     * \return \c TDICE_FAILURE if the result is not finite
     */

    Error_t modal_stepper_advance (ModalStepper_t *stepper, int steps, double *observed) ;

    /*! Steady state: the changes of temperature that balance the sources
     *
     * \return \c TDICE_FAILURE if the required accuracy is not reached
     */

    Error_t modal_stepper_settle (ModalStepper_t *stepper) ;

    /*! Total change of temperature of the observed cells */

    void modal_stepper_observe (const ModalStepper_t *stepper, double *observed) ;

    /*! Adds to \a field the total change of temperature of a layer */

    void modal_stepper_get_layer (ModalStepper_t *stepper, CellIndex_t layer, double *field) ;

    /*! Releases the memory (\c NULL is accepted) */

    void modal_stepper_destroy (ModalStepper_t *stepper) ;

/******************************************************************************/

#ifdef __cplusplus
}
#endif

#endif /* _3DICE_MODAL_STEPPER_ */
