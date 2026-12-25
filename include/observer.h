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

#ifndef _3DICE_OBSERVER_
#define _3DICE_OBSERVER_

/*! \file observer.h
 *
 *  Simulation of the requested outputs only.
 *
 *  An output file usually reads a few cells or a layer, at some instants. If
 *  the outputs are known before the simulation begins there is no need to
 *  compute the temperature of all the cells after every step. The result is the
 *  one of emulate_step, emulate_slot and emulate_steady.
 *
 *  In uniform grids the state of the simulation are the transformed
 *  temperatures (see modal_stepper.h). The matrix of the whole grid is not
 *  assembled: its coefficients come from the matrix of a small grid with the
 *  same layers.
 *
 *  In non-uniform grids the time steps are skipped if every slot is proved to
 *  end in the steady state (see equilibrium_solver.h). The averages of a few
 *  floorplan elements only need one linear system each for all the slots.
 */

#ifdef __cplusplus
extern "C"
{
#endif

/******************************************************************************/

#include "types.h"
#include "analysis.h"
#include "dimensions.h"
#include "output.h"
#include "stack_element_list.h"
#include "thermal_data.h"

    /*! Opaque type storing the state of the simulation */

    typedef struct Observer_t Observer_t ;

    /*! Prepares the simulation
     *
     * It is used in place of \a thermal_data_build
     *
     * \param observer   the state of the simulation, or \c NULL if this method
     *                   cannot be used. In this case \a tdata is the one of
     *                   \a thermal_data_build : go on with \a emulate_step ,
     *                   \a emulate_slot , or \a emulate_steady
     * \param tdata      thermal data, initialized but not built
     * \param list       the list of stack elements
     * \param dimensions the dimensions of the IC
     * \param analysis   the type of analysis
     * \param materials  the list of materials
     * \param output     the outputs to simulate
     *
     * \return \c TDICE_FAILURE if \a tdata cannot be built
     * \return \c TDICE_SUCCESS otherwise
     */

    Error_t observer_create
    (
        Observer_t        **observer,
        ThermalData_t      *tdata,
        StackElementList_t *list,
        Dimensions_t       *dimensions,
        Analysis_t         *analysis,
        MaterialList_t     *materials,
        Output_t           *output
    ) ;

    /*! Simulates until the next output
     *
     * Only the elements of \a tdata->Temperatures that are read by the outputs
     * of that instant are valid when the function returns: the ones of the time
     * step if the result is \c TDICE_STEP_DONE , also the ones of the slot if it
     * is \c TDICE_SLOT_DONE , and the final ones if it is
     * \c TDICE_END_OF_SIMULATION
     *
     * \return \c TDICE_STEP_DONE a step has been simulated. If there are no
     *                            outputs for every step it is never returned
     * \return \c TDICE_SLOT_DONE the end of a slot has been reached
     * \return \c TDICE_END_OF_SIMULATION there are no more power values, or the
     *                            steady state has been found
     * \return \c TDICE_SOLVER_ERROR in case of error
     */

    SimResult_t observer_advance
    (
        Observer_t    *observer,
        ThermalData_t *tdata,
        Dimensions_t  *dimensions,
        Analysis_t    *analysis
    ) ;

    /*! Releases the memory (\c NULL is accepted) */

    void observer_destroy (Observer_t *observer) ;

/******************************************************************************/

#ifdef __cplusplus
}
#endif

#endif /* _3DICE_OBSERVER_ */
