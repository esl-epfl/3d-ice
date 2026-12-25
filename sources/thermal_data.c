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

#include <stdio.h> // For the file type FILE
#include <omp.h>
#include "thermal_data.h"
#include "macros.h"
#include "nonuniform_spatial_index.h"
#include "nonuniform_connections.h"
#include "time.h"
#include <cblas.h> 
/******************************************************************************/

static void set_openblas_threads (void)
{
    openblas_set_num_threads (1) ;
}

/******************************************************************************/

static void init_data (double* data, uint32_t size, double init_value)
{
    while (size--) *data++ = init_value ;
}

/******************************************************************************/

void thermal_data_init (ThermalData_t *tdata)
{
    tdata->Size = (CellIndex_t) 0u ;

    tdata->Temperatures = NULL ;

    thermal_grid_init  (&tdata->ThermalGrid) ;
    power_grid_init    (&tdata->PowerGrid) ;
    system_matrix_init (&tdata->SM_A) ;

    tdata->SLUMatrix_B.Store = NULL ;

    tdata->CapacityRates = NULL ;
    tdata->RatesStepTime = (Time_t) 0.0 ;
}

/******************************************************************************/
// update the numver of cells in non-uniform grid scenario
void update_number_of_cells (Dimensions_t *dimensions, StackElementList_t *stack_elements_list)
{
    CellIndex_t cell_num_non_uniform = 0;
    CellIndex_t cell_num_die;
    CellIndex_t discr_x_element = 0;
    CellIndex_t discr_y_element = 0;
    // enumerate all the stack elements (dies)
    StackElementListNode_t *stkeln ;
    for (stkeln  = stack_elements_list->First ;
        stkeln != NULL ;
        stkeln  = stkeln->Next)
    {
        StackElement_t *stkel = &stkeln->Data ;
        switch (stkel->SEType)
        {
            case TDICE_STACK_ELEMENT_DIE:
            {
                CellIndex_t discr_x_die = stkel->Pointer.Die->Discr_X;
                CellIndex_t discr_y_die = stkel->Pointer.Die->Discr_Y;

                // enumerate all the floorplan elements
                FloorplanElementListNode_t *ele_flp ;
                cell_num_die = 0;
                for (ele_flp  = stkel->Pointer.Die->Floorplan.ElementsList.First ;
                    ele_flp != NULL ;
                    ele_flp  = ele_flp->Next)
                {
                    FloorplanElement_t *ele_flpi = &ele_flp->Data ;
                    discr_x_element = ele_flpi->ICElements.First->Data.Discr_X;
                    discr_y_element = ele_flpi->ICElements.First->Data.Discr_Y;
                    if (discr_x_element != 0 && discr_y_element != 0)
                    {
                        cell_num_die += discr_x_element*discr_y_element;
                    }
                    else
                    {
                        cell_num_die += discr_x_die*discr_y_die;
                        ele_flpi->ICElements.First->Data.Discr_X = discr_x_die;
                        ele_flpi->ICElements.First->Data.Discr_Y = discr_y_die;
                    } 
                }
                cell_num_die = cell_num_die*stkel->NLayers;
                cell_num_non_uniform += cell_num_die;
                break ;
            }
            case TDICE_STACK_ELEMENT_LAYER:
            {
                CellIndex_t discr_x = stkel->Pointer.Layer->Discr_X;
                CellIndex_t discr_y = stkel->Pointer.Layer->Discr_Y;
                cell_num_non_uniform += discr_x*discr_y;
                break ;
            }
            case TDICE_STACK_ELEMENT_CHANNEL:
            {
                cell_num_non_uniform += stkel->NLayers * dimensions->Grid.NRows * dimensions->Grid.NColumns;
                break ;
            }
            case TDICE_STACK_ELEMENT_NONE :
            {
                fprintf (stderr, "Unsupported stack element type\n") ;
                break ;
            }
            default :
            {
                fprintf (stderr, "Unsupported stack element type\n") ;
                break ;
            }
        }
        // if(stkel->SEType!=TDICE_STACK_ELEMENT_DIE)
        // {
        //     continue;
        // }

        // Total cell number in all the layers the die has
    }

    if(stack_elements_list->First->Data.TopSink->SinkModel == TDICE_HEATSINK_TOP_PLUGGABLE)
    {
            cell_num_non_uniform += dimensions->Grid.NRows * dimensions->Grid.NColumns;
    }
    dimensions->Grid.NCells = cell_num_non_uniform;
}

/******************************************************************************/
// get cell position for each cell and save info to arrays position_info and layer_cell_record
void get_cell_position(ChipDimension_t (*position_info)[4], CellIndex_t *layer_cell_record, CellIndex_t *layer_type_record, StackElementList_t *stack_elements_list, Dimensions_t* dimensions, MaterialList_t* materials)
{
    CellIndex_t current_layer = 0;
    CellIndex_t cell_num_non_uniform = 0;
    CellIndex_t cell_num_layer;
    // enumerate all the stack elements (dies)
    StackElementListNode_t *stkeln ;

    ChipDimension_t current_height = 0;
    CellDimension_t *height_tmp = dimensions->Cell.Heights;

    for (stkeln  = stack_elements_list->Last ;
        stkeln != NULL ;
        stkeln  = stkeln->Prev)
    { 
        StackElement_t *stkel = &stkeln->Data ;
        // Darong_TODO: support more layer types
        // default discretization level for the die
        switch (stkel->SEType)
        {
            case TDICE_STACK_ELEMENT_DIE:
            {
                CellIndex_t discr_x_element = 0;
                CellIndex_t discr_y_element = 0;
                CellIndex_t discr_x_die = stkel->Pointer.Die->Discr_X;
                CellIndex_t discr_y_die = stkel->Pointer.Die->Discr_Y;
                // enumerate all the layers in the die
                CellIndex_t total_layer_number_die = stkel->Pointer.Die->NLayers;
                for (CellIndex_t layer_index = 0; layer_index< total_layer_number_die; layer_index++)
                {

                    LayerListNode_t *lnd = layer_list_end(&stkel->Pointer.Die->Layers);
                    for (CellIndex_t i = 0; i < layer_index ; i++ )
                        lnd = layer_list_prev (lnd);

                    // enumerate all the floorplan elements
                    FloorplanElementListNode_t *ele_flp ;
                    for (ele_flp  = stkel->Pointer.Die->Floorplan.ElementsList.First ;
                        ele_flp != NULL ;
                        ele_flp  = ele_flp->Next)
                    {
                        FloorplanElement_t *ele_flpi = &ele_flp->Data ;
                        discr_x_element = ele_flpi->ICElements.First->Data.Discr_X;
                        discr_y_element = ele_flpi->ICElements.First->Data.Discr_Y;
                        // take default discretization level if the floorplan unit does not define the disretization level
                        if (discr_x_element == 0 || discr_y_element == 0)
                        {
                            discr_x_element = discr_x_die;
                            discr_y_element = discr_y_die;
                        }
                        cell_num_layer = discr_x_element*discr_y_element;

                        // fill position info
                        // generate the thermal grid first from left to right (x->), bottom to up (y->) for each floorplan element
                        ChipDimension_t ori_element_x = ele_flpi->ICElements.First->Data.SW_X;
                        ChipDimension_t ori_element_y = ele_flpi->ICElements.First->Data.SW_Y;
                        ChipDimension_t ori_element_length = ele_flpi->ICElements.First->Data.Length;
                        ChipDimension_t ori_element_width = ele_flpi->ICElements.First->Data.Width;
                        CellIndex_t position_info_index;
                        CellIndex_t discr_x_position;
                        CellIndex_t discr_y_position;
                        for (CellIndex_t sub_element = 0; sub_element < cell_num_layer; sub_element++)
                        {
                            position_info_index = sub_element+cell_num_non_uniform;
                            discr_x_position = sub_element % discr_x_element;
                            discr_y_position = sub_element / discr_x_element;
                            // left corner coordinate (left_x, left_y)
                            position_info[position_info_index][0] = ori_element_x + (ori_element_length/discr_x_element)*discr_x_position;
                            position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y_element)*discr_y_position;
                            // right corner coordinate (right_x, right_y)
                            position_info[position_info_index][2] = ori_element_x + (ori_element_length/discr_x_element)*(discr_x_position + 1);
                            position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y_element)*(discr_y_position + 1);
                            Non_uniform_cell_t new_cell;
                            non_uniform_cell_init(&new_cell);
                            new_cell.layer_info =  current_layer;
                            new_cell.left_x = position_info[position_info_index][0] ;
                            new_cell.left_y = position_info[position_info_index][1] ;
                            new_cell.left_z = current_height;
                            new_cell.length = position_info[position_info_index][2] - position_info[position_info_index][0];
                            new_cell.width = position_info[position_info_index][3] - position_info[position_info_index][1];
                            new_cell.height = *height_tmp;
                            ////copy material struct to cell
                            if (layer_index == stkel->Pointer.Die->SourceLayerOffset)
                            {
                                if (ele_flpi->ICElements.First->Data.Material.Id != NULL)
                                {
                                    //Material defined in the floorplan element
                                    Material_t *tmp = material_list_find(materials, &ele_flpi->ICElements.First->Data.Material) ;
                                    if (tmp == NULL)      
                                        fprintf (stderr, "Unsupported material defined in the floorplan element\n") ;
                                    else
                                    {
                                        material_copy (&new_cell.Material, tmp) ;
                                        //fprintf (stdout, "Material defined in floorplanelement: %s\n", new_cell.Material.Id) ;
                                    }
                                        
                                }
                                else   //Adopt default Material defined in this layer
                                {
                                    material_copy (&new_cell.Material, &layer_list_data(lnd)->Material) ;
                                    //fprintf (stdout, "Material defined in layer: %s\n", new_cell.Material.Id) ;
                                }
                            }
                            else  //can be commented, copy material for no source layer
                            {       
                                material_copy (&new_cell.Material, &layer_list_data(lnd)->Material) ;
                                //fprintf (stdout, "Material defined in layer: %s\n", new_cell.Material.Id) ;
                            }

                            non_uniform_cell_list_insert_end(&dimensions->Cell_list, &new_cell);
                            material_destroy(&new_cell.Material);
                            dimensions->Cell_pointer[cell_num_non_uniform + sub_element] = dimensions->Cell_list.Last;    
                        }

                        cell_num_non_uniform += cell_num_layer;

                        // In the non-uniform scenario, record start and end index of the element in thermal cells
                        if (layer_index == stkel->Pointer.Die->SourceLayerOffset)
                        {
                            ele_flpi->ICElements.First->Data.Index_start = cell_num_non_uniform-cell_num_layer;
                            ele_flpi->ICElements.First->Data.Index_end = cell_num_non_uniform-1;
                        }
                    }
                    // record the end index of cell number in the layer
                    layer_cell_record[current_layer] = cell_num_non_uniform;
                    layer_type_record[current_layer] = 0;
                    current_layer++;
                    //update the height information for cell
                    current_height += *height_tmp;
                    height_tmp ++;
                }

                break ;
            }
            case TDICE_STACK_ELEMENT_LAYER:
            {
                CellIndex_t discr_x = stkel->Pointer.Layer->Discr_X;
                CellIndex_t discr_y = stkel->Pointer.Layer->Discr_Y;
                cell_num_layer = discr_x*discr_y;

                CellIndex_t position_info_index;
                CellIndex_t discr_x_position;
                CellIndex_t discr_y_position;
                ChipDimension_t ori_element_x = 0.0;
                ChipDimension_t ori_element_y = 0.0;
                ChipDimension_t ori_element_length = dimensions->Chip.Length;
                ChipDimension_t ori_element_width = dimensions->Chip.Width;
                for (CellIndex_t sub_element = 0; sub_element < cell_num_layer; sub_element++)
                {
                    position_info_index = sub_element+cell_num_non_uniform;
                    discr_x_position = sub_element % discr_x;
                    discr_y_position = sub_element / discr_x;
                    // left corner coordinate (left_x, left_y)
                    position_info[position_info_index][0] = ori_element_x + (ori_element_length/discr_x)*discr_x_position;
                    position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                    // right corner coordinate (right_x, right_y)
                    position_info[position_info_index][2] = ori_element_x + (ori_element_length/discr_x)*(discr_x_position + 1);
                    position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                    Non_uniform_cell_t new_cell;
                    non_uniform_cell_init(&new_cell);
                    new_cell.layer_info =  current_layer;
                    new_cell.left_x = position_info[position_info_index][0] ;
                    new_cell.left_y = position_info[position_info_index][1] ;
                    new_cell.left_z = current_height;
                    new_cell.length = position_info[position_info_index][2] - position_info[position_info_index][0];
                    new_cell.width = position_info[position_info_index][3] - position_info[position_info_index][1];
                    new_cell.height = *height_tmp;
                    non_uniform_cell_list_insert_end(&dimensions->Cell_list, &new_cell);
                    dimensions->Cell_pointer[cell_num_non_uniform + sub_element] = dimensions->Cell_list.Last;     
                }

                cell_num_non_uniform += cell_num_layer;
                layer_cell_record[current_layer] = cell_num_non_uniform;
                layer_type_record[current_layer] = 0;
                current_layer++;

                //update height for cell
                current_height += *height_tmp;
                height_tmp ++;

                break ;
            }
            case TDICE_STACK_ELEMENT_CHANNEL:
            {
                if (stkel->Pointer.Channel->ChannelModel == TDICE_CHANNEL_MODEL_MC_2RM)
                {
                    CellIndex_t discr_x = dimensions->Grid.NColumns;
                    CellIndex_t discr_y = dimensions->Grid.NRows;
                    cell_num_layer = discr_x*discr_y;
                    
                    CellIndex_t isChannel = 0;
                    CellIndex_t position_info_index;
                    CellIndex_t discr_x_position;
                    CellIndex_t discr_y_position;
                    // ChipDimension_t ori_element_x = 0.0;
                    ChipDimension_t ori_element_y = 0.0;
                    // ChipDimension_t ori_element_length = dimensions->Chip.Length;
                    ChipDimension_t ori_element_width = dimensions->Chip.Width;
                    for (CellIndex_t layer_i = 0; layer_i < stkel->Pointer.Channel->NLayers; layer_i++)
                    {
                        if (layer_i == 2)
                            isChannel = 1;
                        else
                            isChannel = 0;

                        for (CellIndex_t sub_element = 0; sub_element < cell_num_layer; sub_element++)
                        {

                            position_info_index = sub_element+cell_num_non_uniform;
                            discr_x_position = sub_element % discr_x;
                            discr_y_position = sub_element / discr_x;
                            if (discr_x_position == 0) //first column (wall)
                            {
                                // left corner coordinate (left_x, left_y)
                                position_info[position_info_index][0] = 0.0;
                                position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                // right corner coordinate (right_x, right_y)
                                position_info[position_info_index][2] = dimensions->Cell.FirstWallLength;
                                position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                            }
                            else if (discr_x_position == discr_x-1) //last column (wall)
                            {
                                // left corner coordinate (left_x, left_y)
                                position_info[position_info_index][0] = dimensions->Chip.Length - dimensions->Cell.LastWallLength;
                                position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                // right corner coordinate (right_x, right_y)
                                position_info[position_info_index][2] = dimensions->Chip.Length;
                                position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                            }
                            else
                            {
                                if (discr_x_position % 2 != 0)  //channel position
                                {
                                    // left corner coordinate (left_x, left_y)
                                    CellIndex_t index_channel = (discr_x_position-1)/2;
                                    position_info[position_info_index][0] = dimensions->Cell.FirstWallLength + index_channel*(dimensions->Cell.WallLength+dimensions->Cell.ChannelLength);
                                    position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                    // right corner coordinate (right_x, right_y)
                                    position_info[position_info_index][2] = position_info[position_info_index][0] + dimensions->Cell.ChannelLength;;
                                    position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);

                                }
                                else                        //wall
                                {
                                    // left corner coordinate (left_x, left_y)
                                    CellIndex_t index_wall = (discr_x_position-2)/2;
                                    position_info[position_info_index][0] = (dimensions->Cell.FirstWallLength + dimensions->Cell.ChannelLength) + index_wall*(dimensions->Cell.WallLength+dimensions->Cell.ChannelLength);
                                    position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                    // right corner coordinate (right_x, right_y)
                                    position_info[position_info_index][2] = position_info[position_info_index][0] + dimensions->Cell.WallLength;
                                    position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                                }

                            }

                            Non_uniform_cell_t new_cell;
                            non_uniform_cell_init(&new_cell);
                            new_cell.layer_info =  current_layer;
                            new_cell.left_x = position_info[position_info_index][0] ;
                            new_cell.left_y = position_info[position_info_index][1] ;
                            new_cell.left_z = current_height;
                            new_cell.length = position_info[position_info_index][2] - position_info[position_info_index][0];
                            new_cell.width = position_info[position_info_index][3] - position_info[position_info_index][1];
                            new_cell.height = *height_tmp;
                            if (isChannel)
                                new_cell.isChannel = 1;
                            non_uniform_cell_list_insert_end(&dimensions->Cell_list, &new_cell);
                            dimensions->Cell_pointer[cell_num_non_uniform + sub_element] = dimensions->Cell_list.Last;     
                        }

                        cell_num_non_uniform += cell_num_layer;
                        layer_cell_record[current_layer] = cell_num_non_uniform;
                        if (layer_i == 0 || layer_i == 3)
                            layer_type_record[current_layer] = 1;
                        else
                            layer_type_record[current_layer] = 2;
                        current_layer++;

                        //update height for cell
                        current_height += *height_tmp;
                        height_tmp ++;
                    }

                    break ;
                }
                else if (stkel->Pointer.Channel->ChannelModel == TDICE_CHANNEL_MODEL_PF_INLINE || stkel->Pointer.Channel->ChannelModel == TDICE_CHANNEL_MODEL_PF_STAGGERED)
                {
                    CellIndex_t discr_x = dimensions->Grid.NColumns;
                    CellIndex_t discr_y = dimensions->Grid.NRows;
                    cell_num_layer = discr_x*discr_y;
                    
                    CellIndex_t isChannel = 0;
                    CellIndex_t position_info_index;
                    CellIndex_t discr_x_position;
                    CellIndex_t discr_y_position;
                    // ChipDimension_t ori_element_x = 0.0;
                    ChipDimension_t ori_element_y = 0.0;
                    // ChipDimension_t ori_element_length = dimensions->Chip.Length;
                    ChipDimension_t ori_element_width = dimensions->Chip.Width;
                    for (CellIndex_t layer_i = 0; layer_i < stkel->Pointer.Channel->NLayers; layer_i++)
                    {
                        if (layer_i == 2)
                            isChannel = 1;
                        else
                            isChannel = 0;

                        for (CellIndex_t sub_element = 0; sub_element < cell_num_layer; sub_element++)
                        {

                            position_info_index = sub_element+cell_num_non_uniform;
                            discr_x_position = sub_element % discr_x;
                            discr_y_position = sub_element / discr_x;
                            if (discr_x_position == 0) //first column (wall)
                            {
                                // left corner coordinate (left_x, left_y)
                                position_info[position_info_index][0] = 0.0;
                                position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                // right corner coordinate (right_x, right_y)
                                position_info[position_info_index][2] = dimensions->Cell.FirstWallLength;
                                position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                            }
                            else if (discr_x_position == discr_x-1) //last column (wall)
                            {
                                // left corner coordinate (left_x, left_y)
                                position_info[position_info_index][0] = dimensions->Chip.Length - dimensions->Cell.LastWallLength;
                                position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                // right corner coordinate (right_x, right_y)
                                position_info[position_info_index][2] = dimensions->Chip.Length;
                                position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                            }
                            else
                            {
                                if (discr_x_position % 2 != 0)  //channel position
                                {
                                    // left corner coordinate (left_x, left_y)
                                    CellIndex_t index_channel = (discr_x_position-1)/2;
                                    position_info[position_info_index][0] = dimensions->Cell.FirstWallLength + index_channel*(dimensions->Cell.WallLength+dimensions->Cell.ChannelLength);
                                    position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                    // right corner coordinate (right_x, right_y)
                                    position_info[position_info_index][2] = position_info[position_info_index][0] + dimensions->Cell.ChannelLength;;
                                    position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);

                                }
                                else                        //wall
                                {
                                    // left corner coordinate (left_x, left_y)
                                    CellIndex_t index_wall = (discr_x_position-2)/2;
                                    position_info[position_info_index][0] = (dimensions->Cell.FirstWallLength + dimensions->Cell.ChannelLength) + index_wall*(dimensions->Cell.WallLength+dimensions->Cell.ChannelLength);
                                    position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                    // right corner coordinate (right_x, right_y)
                                    position_info[position_info_index][2] = position_info[position_info_index][0] + dimensions->Cell.WallLength;
                                    position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                                }

                            }

                            Non_uniform_cell_t new_cell;
                            non_uniform_cell_init(&new_cell);
                            new_cell.layer_info =  current_layer;
                            new_cell.left_x = position_info[position_info_index][0] ;
                            new_cell.left_y = position_info[position_info_index][1] ;
                            new_cell.left_z = current_height;
                            new_cell.length = position_info[position_info_index][2] - position_info[position_info_index][0];
                            new_cell.width = position_info[position_info_index][3] - position_info[position_info_index][1];
                            new_cell.height = *height_tmp;
                            if (isChannel)
                                new_cell.isChannel = 1;
                            non_uniform_cell_list_insert_end(&dimensions->Cell_list, &new_cell);
                            dimensions->Cell_pointer[cell_num_non_uniform + sub_element] = dimensions->Cell_list.Last;   
                        }

                        cell_num_non_uniform += cell_num_layer;
                        layer_cell_record[current_layer] = cell_num_non_uniform;
                        if (layer_i == 0 || layer_i == 3)
                        {
                            layer_type_record[current_layer] = 1;
                        }
                        else if (layer_i == 1)
                        {
                            layer_type_record[current_layer] = 3;
                        }
                        else
                        {
                            layer_type_record[current_layer] = 2;
                        }
                        current_layer++;

                        //update height for cell
                        current_height += *height_tmp;
                        height_tmp ++;
                    }

                    break ;
                }
                else
                {
                    CellIndex_t discr_x = dimensions->Grid.NColumns;
                    CellIndex_t discr_y = dimensions->Grid.NRows;
                    cell_num_layer = discr_x*discr_y;
                    
                    CellIndex_t isChannel = 0;
                    CellIndex_t position_info_index;
                    CellIndex_t discr_x_position;
                    CellIndex_t discr_y_position;
                    // ChipDimension_t ori_element_x = 0.0;
                    ChipDimension_t ori_element_y = 0.0;
                    // ChipDimension_t ori_element_length = dimensions->Chip.Length;
                    ChipDimension_t ori_element_width = dimensions->Chip.Width;
                    for (CellIndex_t sub_element = 0; sub_element < cell_num_layer; sub_element++)
                    {
                        position_info_index = sub_element+cell_num_non_uniform;
                        discr_x_position = sub_element % discr_x;
                        discr_y_position = sub_element / discr_x;
                        if (discr_x_position == 0) //first column (wall)
                        {
                            isChannel = 0; //first wall
                            // left corner coordinate (left_x, left_y)
                            position_info[position_info_index][0] = 0.0;
                            position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                            // right corner coordinate (right_x, right_y)
                            position_info[position_info_index][2] = dimensions->Cell.FirstWallLength;
                            position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                        }
                        else if (discr_x_position == discr_x-1) //last column (wall)
                        {
                            isChannel = 0; //last wall
                            // left corner coordinate (left_x, left_y)
                            position_info[position_info_index][0] = dimensions->Chip.Length - dimensions->Cell.LastWallLength;
                            position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                            // right corner coordinate (right_x, right_y)
                            position_info[position_info_index][2] = dimensions->Chip.Length;
                            position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                        }
                        else
                        {
                            if (discr_x_position % 2 != 0)  //channel
                            {
                                isChannel = 1;
                                // left corner coordinate (left_x, left_y)
                                CellIndex_t index_channel = (discr_x_position-1)/2;
                                position_info[position_info_index][0] = dimensions->Cell.FirstWallLength + index_channel*(dimensions->Cell.WallLength+dimensions->Cell.ChannelLength);
                                position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                // right corner coordinate (right_x, right_y)
                                position_info[position_info_index][2] = position_info[position_info_index][0] + dimensions->Cell.ChannelLength;;
                                position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);

                            }
                            else                        //wall
                            {
                                isChannel = 0;
                                // left corner coordinate (left_x, left_y)
                                CellIndex_t index_wall = (discr_x_position-2)/2;
                                position_info[position_info_index][0] = (dimensions->Cell.FirstWallLength + dimensions->Cell.ChannelLength) + index_wall*(dimensions->Cell.WallLength+dimensions->Cell.ChannelLength);
                                position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
                                // right corner coordinate (right_x, right_y)
                                position_info[position_info_index][2] = position_info[position_info_index][0] + dimensions->Cell.WallLength;
                                position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
                            }

                        }

                        Non_uniform_cell_t new_cell;
                        non_uniform_cell_init(&new_cell);
                        new_cell.layer_info =  current_layer;
                        new_cell.left_x = position_info[position_info_index][0] ;
                        new_cell.left_y = position_info[position_info_index][1] ;
                        new_cell.left_z = current_height;
                        new_cell.length = position_info[position_info_index][2] - position_info[position_info_index][0];
                        new_cell.width = position_info[position_info_index][3] - position_info[position_info_index][1];
                        new_cell.height = *height_tmp;
                        if (isChannel)
                            new_cell.isChannel = 1;
                        non_uniform_cell_list_insert_end(&dimensions->Cell_list, &new_cell);
                        dimensions->Cell_pointer[cell_num_non_uniform + sub_element] = dimensions->Cell_list.Last;     
                    }

                    cell_num_non_uniform += cell_num_layer;
                    layer_cell_record[current_layer] = cell_num_non_uniform;
                    layer_type_record[current_layer] = 0;
                    current_layer++;

                    //update height for cell
                    current_height += *height_tmp;
                    height_tmp ++;
                    break ;
                }

            }
            case TDICE_STACK_ELEMENT_NONE :
            {
                fprintf (stderr, "Unsupported stack element type\n") ;
                break ;
            }
            default :
            {
                fprintf (stderr, "Unsupported stack element type\n") ;
                break ;
            }
        }
        // if(stkel->SEType!=TDICE_STACK_ELEMENT_DIE)
        // {
        //     continue;
        // }
    }
    //print material list of each layer within die
    //print_die_cell_material_non_uniform(layer_cell_record, stack_elements_list, dimensions);

    // print conductance for each cell and total z-conductance for each layer
    print_conductance_map_non_uniform(layer_cell_record, stack_elements_list, dimensions);
    
    if(stack_elements_list->First->Data.TopSink->SinkModel == TDICE_HEATSINK_TOP_PLUGGABLE)
    {
        CellIndex_t discr_x = dimensions->Grid.NColumns;
        CellIndex_t discr_y = dimensions->Grid.NRows;
        cell_num_layer = discr_x*discr_y;

        CellIndex_t position_info_index;
        CellIndex_t discr_x_position;
        CellIndex_t discr_y_position;
        ChipDimension_t ori_element_x = 0.0;
        ChipDimension_t ori_element_y = 0.0;
        ChipDimension_t ori_element_length = dimensions->Chip.Length;
        ChipDimension_t ori_element_width = dimensions->Chip.Width;
        for (CellIndex_t sub_element = 0; sub_element < cell_num_layer; sub_element++)
        {
            position_info_index = sub_element+cell_num_non_uniform;
            discr_x_position = sub_element % discr_x;
            discr_y_position = sub_element / discr_x;
            // left corner coordinate (left_x, left_y)
            position_info[position_info_index][0] = ori_element_x + (ori_element_length/discr_x)*discr_x_position;
            position_info[position_info_index][1] = ori_element_y + (ori_element_width/discr_y)*discr_y_position;
            // right corner coordinate (right_x, right_y)
            position_info[position_info_index][2] = ori_element_x + (ori_element_length/discr_x)*(discr_x_position + 1);
            position_info[position_info_index][3] = ori_element_y + (ori_element_width/discr_y)*(discr_y_position + 1);
            Non_uniform_cell_t new_cell;
            non_uniform_cell_init(&new_cell);
            new_cell.layer_info =  current_layer;
            new_cell.left_x = position_info[position_info_index][0] ;
            new_cell.left_y = position_info[position_info_index][1] ;
            new_cell.left_z = current_height;
            new_cell.length = position_info[position_info_index][2] - position_info[position_info_index][0];
            new_cell.width = position_info[position_info_index][3] - position_info[position_info_index][1];
            new_cell.height = *height_tmp;
            non_uniform_cell_list_insert_end(&dimensions->Cell_list, &new_cell); 
            dimensions->Cell_pointer[cell_num_non_uniform + sub_element] = dimensions->Cell_list.Last;     
        }

        cell_num_non_uniform += cell_num_layer;
        layer_cell_record[current_layer] = cell_num_non_uniform;
        layer_type_record[current_layer] = 4;
        current_layer++;

        //no need to the update height, the last layer
    }
}


/******************************************************************************/
// Get the Minkowski difference between two cells
void get_minkowski_difference(ChipDimension_t *minkowski_diff, ChipDimension_t (*position_info)[4], int i_x, int i_y)
{
    minkowski_diff[0] = position_info[i_x][0] - position_info[i_y][2];
    minkowski_diff[1] = position_info[i_x][1] - position_info[i_y][3];
    minkowski_diff[2] = position_info[i_x][2] - position_info[i_y][0];
    minkowski_diff[3] = position_info[i_x][3] - position_info[i_y][1];
}

/******************************************************************************/
// Get the overlap area between two cells
ChipDimension_t get_overlap_area(ChipDimension_t *minkowski_diff, ChipDimension_t (*position_info_ptr)[4], int i_x, int i_y)
{
    ChipDimension_t length = (fabs(minkowski_diff[0]) <= fabs(minkowski_diff[2])) ? fabs(minkowski_diff[0]) : fabs(minkowski_diff[2]);
    ChipDimension_t width = (fabs(minkowski_diff[1]) <= fabs(minkowski_diff[3])) ? fabs(minkowski_diff[1]) : fabs(minkowski_diff[3]);
    ChipDimension_t node1_length = position_info_ptr[i_x][2]-position_info_ptr[i_x][0];
    ChipDimension_t node1_width = position_info_ptr[i_x][3]-position_info_ptr[i_x][1];
    ChipDimension_t node2_length = position_info_ptr[i_y][2]-position_info_ptr[i_y][0];
    ChipDimension_t node2_width = position_info_ptr[i_y][3]-position_info_ptr[i_y][1];
    
    ChipDimension_t node_length = (node1_length <= node2_length) ? node1_length : node2_length;
    ChipDimension_t node_width = (node1_width <= node2_width) ? node1_width : node2_width;
    

    length = (length <= node_length) ? length : node_length;
    width = (width <= node_width) ? width : node_width;
    if (fabs(length) < EPSILON||fabs(width) < EPSILON)
    {
        printf("Connection length/width of cells between layers < EPSILON");
    }
    return length*width;

}

/******************************************************************************/
// get connections of each grid in the same layer
typedef struct ConnectionVector_t
{
    Connection_t *Values;
    size_t Size;
    size_t Capacity;
} ConnectionVector_t;

static bool connection_vector_append
(
    ConnectionVector_t *vector,
    Connection_t       *connection
)
{
    if (vector->Size == vector->Capacity)
    {
        size_t capacity = vector->Capacity == 0u
            ? 4096u : vector->Capacity * 2u;
        if (capacity < vector->Capacity
            || capacity > SIZE_MAX / sizeof(Connection_t))
            return false;

        Connection_t *values = (Connection_t *) realloc
            (vector->Values, capacity * sizeof(Connection_t));
        if (values == NULL)
            return false;

        vector->Values = values;
        vector->Capacity = capacity;
    }

    vector->Values[vector->Size++] = *connection;
    return true;
}

static ConnectionVector_t *connection_vectors_create
(
    int *number_of_vectors
)
{
    int count = omp_get_max_threads();
    if (count < 1)
        count = 1;

    ConnectionVector_t *vectors = (ConnectionVector_t *) calloc
        ((size_t) count, sizeof(ConnectionVector_t));
    if (vectors != NULL)
        *number_of_vectors = count;
    return vectors;
}

static void connection_vectors_destroy
(
    ConnectionVector_t *vectors,
    int                 number_of_vectors
)
{
    if (vectors == NULL)
        return;

    for (int index = 0; index != number_of_vectors; index++)
        free (vectors[index].Values);
    free (vectors);
}

static Error_t connection_vectors_commit
(
    Dimensions_t       *dimensions,
    ConnectionVector_t *vectors,
    int                 number_of_vectors
)
{
    uint64_t added = 0u;
    for (int index = 0; index != number_of_vectors; index++)
        added += vectors[index].Size;

    if (added == 0u)
        return TDICE_SUCCESS;

    uint64_t total = (uint64_t) dimensions->NNonUniformConnections + added;
    if (total > (uint64_t) ((Quantity_t) -1)
        || total > SIZE_MAX / sizeof(Connection_t))
        return TDICE_FAILURE;

    Connection_t *connections = total == 0u ? NULL
        : (Connection_t *) realloc
            (dimensions->Connections, (size_t) total * sizeof(Connection_t));
    if (total != 0u && connections == NULL)
        return TDICE_FAILURE;

    dimensions->Connections = connections;
    size_t output = dimensions->NNonUniformConnections;
    for (int index = 0; index != number_of_vectors; index++)
    {
        if (vectors[index].Size != 0u)
            memcpy (dimensions->Connections + output, vectors[index].Values,
                    vectors[index].Size * sizeof(Connection_t));
        output += vectors[index].Size;
    }

    dimensions->NNonUniformConnections = (Quantity_t) total;
    return TDICE_SUCCESS;
}

/******************************************************************************/
static Error_t get_connections_in_layer_indexed
(
    CellIndex_t* layer_cell_record,
    CellIndex_t* layer_type_record,
    ChipDimension_t (*position_info_ptr)[4],
    Dimensions_t* dimensions,
    NonuniformSpatialCache_t *cache
)
{
    int number_of_vectors = 0;
    ConnectionVector_t *vectors =
        connection_vectors_create (&number_of_vectors);
    if (vectors == NULL)
        return TDICE_FAILURE;

    CellIndex_t layer_start_index = 0u;
    int failed = 0;
    double start_time = omp_get_wtime();
    /* Legacy direction tests compare products to EPSILON. For disjoint
     * intervals with gap g the product is >= g*g, so an EPSILON-only margin
     * would miss accepted pairs of very thin cells. Keep the exact tests below. */
    const ChipDimension_t padding = fmax (EPSILON, sqrt (EPSILON));

    for (CellIndex_t layer_index = 0;
         layer_index < dimensions->Grid.NLayers + 1u;
         layer_index++)
    {
        CellIndex_t layer_end_index = layer_cell_record[layer_index];
        CellIndex_t layer_type = layer_type_record[layer_index];
        if (layer_index == dimensions->Grid.NLayers && layer_type != 4)
            continue;

        const NonuniformSpatialIndex_t *index =
            nonuniform_spatial_cache_get
                (cache, layer_start_index, layer_end_index);
        if (index == NULL)
        {
            failed = 1;
            break;
        }

        #pragma omp parallel shared(failed)
        {
            ConnectionVector_t *local_vector =
                vectors + omp_get_thread_num();
            NonuniformSpatialCandidates_t candidates = {0};

            #pragma omp for schedule(static, 1)
            for (CellIndex_t i_x = layer_start_index;
                 i_x < layer_end_index; i_x++)
            {
                if (!nonuniform_spatial_query
                        (index, position_info_ptr[i_x], padding, i_x + 1u,
                         &candidates, NULL))
                {
                    #pragma omp atomic write
                    failed = 1;
                    continue;
                }
                for (size_t candidate = 0; candidate < candidates.Size; candidate++)
                {
                    CellIndex_t i_y = candidates.Values[candidate];
                    ChipDimension_t minkowski_diff[4];
                    get_minkowski_difference
                        (minkowski_diff, position_info_ptr, i_x, i_y);

                    if (   fabs(minkowski_diff[0]) < EPSILON
                        || fabs(minkowski_diff[1]) < EPSILON
                        || fabs(minkowski_diff[2]) < EPSILON
                        || fabs(minkowski_diff[3]) < EPSILON)
                    {
                        if (minkowski_diff[0] * minkowski_diff[2]
                            + minkowski_diff[1] * minkowski_diff[3]
                            < -EPSILON)
                        {
                            Connection_t connection;
                            connection_init (&connection);
                            connection.node1 = i_x;
                            connection.node2 = i_y;
                            connection.node1_layer = layer_index;
                            connection.node2_layer = layer_index;

                            if (fabs(minkowski_diff[0] * minkowski_diff[2])
                                < EPSILON)
                            {
                                if (layer_type == 1 || layer_type == 2
                                    || layer_type == 3)
                                    continue;
                                connection.value =
                                    fabs(minkowski_diff[1])
                                        <= fabs(minkowski_diff[3])
                                    ? fabs(minkowski_diff[1])
                                    : fabs(minkowski_diff[3]);
                                connection.direction = 1;
                            }
                            else if (fabs
                                (minkowski_diff[1] * minkowski_diff[3])
                                < EPSILON)
                            {
                                if (layer_type == 1 || layer_type == 3)
                                    continue;
                                connection.value =
                                    fabs(minkowski_diff[0])
                                        <= fabs(minkowski_diff[2])
                                    ? fabs(minkowski_diff[0])
                                    : fabs(minkowski_diff[2]);
                                connection.direction = 2;
                            }
                            else
                            {
                                fprintf (stderr,
                                    "Cannot determine interconnect length\n");
                                /* Preserve the original zero-valued record. */
                            }

                            if (connection_vector_append
                                    (local_vector, &connection) == false)
                            {
                                #pragma omp atomic write
                                failed = 1;
                            }
                        }
                    }
                }
            }
            nonuniform_spatial_candidates_destroy (&candidates);
        }

        if (failed != 0)
            break;
        layer_start_index = layer_end_index;
    }

    Error_t result = failed == 0
        ? connection_vectors_commit
            (dimensions, vectors, number_of_vectors)
        : TDICE_FAILURE;
    connection_vectors_destroy (vectors, number_of_vectors);

    fprintf (stdout,
        "  (1.2) build connections in the same layer took %.5f sec\n",
        omp_get_wtime() - start_time);
    return result;
}

/******************************************************************************/
Error_t get_connections_in_layer
(
    CellIndex_t* layer_cell_record,
    CellIndex_t* layer_type_record,
    ChipDimension_t (*position_info_ptr)[4],
    Dimensions_t* dimensions
)
{
    NonuniformSpatialCache_t cache;
    nonuniform_spatial_cache_init (&cache, position_info_ptr);
    Error_t result = get_connections_in_layer_indexed
        (layer_cell_record, layer_type_record, position_info_ptr, dimensions,
         &cache);
    nonuniform_spatial_cache_destroy (&cache);
    return result;
}

/******************************************************************************/
// get connections between layers (bottom->top)
static void build_connections_between_ranges
(
    ConnectionVector_t *vectors,
    NonuniformSpatialCache_t *cache,
    ChipDimension_t   (*position_info_ptr)[4],
    CellIndex_t         bottom_start,
    CellIndex_t         bottom_end,
    CellIndex_t         top_start,
    CellIndex_t         top_end,
    CellIndex_t         bottom_layer,
    CellIndex_t         top_layer,
    int                *failed
)
{
    if (*failed != 0)
        return;
    const NonuniformSpatialIndex_t *index =
        nonuniform_spatial_cache_get (cache, top_start, top_end);
    if (index == NULL)
    {
        *failed = 1;
        return;
    }
    #pragma omp parallel shared(failed)
    {
        ConnectionVector_t *local_vector =
            vectors + omp_get_thread_num();
        NonuniformSpatialCandidates_t candidates = {0};

        #pragma omp for schedule(static)
        for (CellIndex_t bottom = bottom_start;
             bottom < bottom_end; bottom++)
        {
            if (!nonuniform_spatial_query
                    (index, position_info_ptr[bottom], 0.0, top_start,
                     &candidates, NULL))
            {
                #pragma omp atomic write
                *failed = 1;
                continue;
            }
            for (size_t candidate = 0; candidate < candidates.Size; candidate++)
            {
                CellIndex_t top = candidates.Values[candidate];
                ChipDimension_t minkowski_diff[4];
                get_minkowski_difference
                    (minkowski_diff, position_info_ptr, bottom, top);

                if (   fabs(minkowski_diff[0] * minkowski_diff[2])
                           > EPSILON
                    && fabs(minkowski_diff[1] * minkowski_diff[3])
                           > EPSILON
                    && minkowski_diff[0] * minkowski_diff[2] < -EPSILON
                    && minkowski_diff[1] * minkowski_diff[3] < -EPSILON)
                {
                    Connection_t connection;
                    connection_init (&connection);
                    connection.node1 = bottom;
                    connection.node2 = top;
                    connection.node1_layer = bottom_layer;
                    connection.node2_layer = top_layer;
                    connection.value = get_overlap_area
                        (minkowski_diff, position_info_ptr, bottom, top);
                    connection.direction = 0;

                    if (connection_vector_append
                            (local_vector, &connection) == false)
                    {
                        #pragma omp atomic write
                        *failed = 1;
                    }
                }
            }
        }
        nonuniform_spatial_candidates_destroy (&candidates);
    }
}

static Error_t get_connections_between_layer_indexed
(
    CellIndex_t* layer_cell_record,
    CellIndex_t* layer_type_record,
    ChipDimension_t (*position_info_ptr)[4],
    Dimensions_t* dimensions,
    NonuniformSpatialCache_t *cache
)
{
    int number_of_vectors = 0;
    ConnectionVector_t *vectors =
        connection_vectors_create (&number_of_vectors);
    if (vectors == NULL)
        return TDICE_FAILURE;

    CellIndex_t bottom_start = 0u;
    int failed = 0;
    double start_time = omp_get_wtime();

    for (CellIndex_t layer_index = 1u;
         layer_index < dimensions->Grid.NLayers + 1u;
         layer_index++)
    {
        CellIndex_t bottom_type = layer_type_record[layer_index - 1u];
        CellIndex_t top_type = layer_type_record[layer_index];
        if (layer_index == dimensions->Grid.NLayers && top_type != 4)
            continue;

        if ((bottom_type == 2 && top_type == 2)
            || (bottom_type == 3 && top_type == 2))
        {
            if (layer_index < 3u || layer_index >= dimensions->Grid.NLayers)
            {
                failed = 1;
                break;
            }
            build_connections_between_ranges
                (vectors, cache, position_info_ptr,
                 layer_cell_record[layer_index - 3u],
                 layer_cell_record[layer_index - 2u],
                 layer_cell_record[layer_index - 1u],
                 layer_cell_record[layer_index],
                 layer_index - 1u, layer_index, &failed);

            build_connections_between_ranges
                (vectors, cache, position_info_ptr,
                 layer_cell_record[layer_index - 2u],
                 layer_cell_record[layer_index - 1u],
                 layer_cell_record[layer_index],
                 layer_cell_record[layer_index + 1u],
                 layer_index - 1u, layer_index, &failed);

            bottom_start = layer_cell_record[layer_index - 1u];
        }
        else
        {
            CellIndex_t bottom_end =
                layer_cell_record[layer_index - 1u];
            CellIndex_t top_start = bottom_end;
            CellIndex_t top_end = layer_cell_record[layer_index];

            build_connections_between_ranges
                (vectors, cache, position_info_ptr,
                 bottom_start, bottom_end, top_start, top_end,
                 layer_index - 1u, layer_index, &failed);
            bottom_start = top_start;
        }

        if (failed != 0)
            break;
    }

    Error_t result = failed == 0
        ? connection_vectors_commit
            (dimensions, vectors, number_of_vectors)
        : TDICE_FAILURE;
    connection_vectors_destroy (vectors, number_of_vectors);

    fprintf (stdout,
        "  (1.3) build connections between layers took %.5f sec\n",
        omp_get_wtime() - start_time);
    return result;
}

/******************************************************************************/
Error_t get_connections_between_layer
(
    CellIndex_t* layer_cell_record,
    CellIndex_t* layer_type_record,
    ChipDimension_t (*position_info_ptr)[4],
    Dimensions_t* dimensions
)
{
    NonuniformSpatialCache_t cache;
    nonuniform_spatial_cache_init (&cache, position_info_ptr);
    Error_t result = get_connections_between_layer_indexed
        (layer_cell_record, layer_type_record, position_info_ptr, dimensions,
         &cache);
    nonuniform_spatial_cache_destroy (&cache);
    return result;
}

/******************************************************************************/

Error_t build_nonuniform_connections
(
    CellIndex_t *layer_ends,
    CellIndex_t *layer_types,
    ChipDimension_t (*positions)[4],
    Dimensions_t *dimensions
)
{
    Dimensions_t staged = {0};
    staged.Grid = dimensions->Grid;
    NonuniformSpatialCache_t cache;
    nonuniform_spatial_cache_init (&cache, positions);
    Error_t result = get_connections_in_layer_indexed
        (layer_ends, layer_types, positions, &staged, &cache);
    if (result == TDICE_SUCCESS)
        result = get_connections_between_layer_indexed
            (layer_ends, layer_types, positions, &staged, &cache);
    nonuniform_spatial_cache_destroy (&cache);

    uint64_t nnz = 2u * (uint64_t) staged.NNonUniformConnections
                 + dimensions->Grid.NCells;
    if (nnz > UINT32_MAX)
        result = TDICE_FAILURE;
    if (result == TDICE_FAILURE)
    {
        free (staged.Connections);
        return TDICE_FAILURE;
    }
    free (dimensions->Connections);
    dimensions->Connections = staged.Connections;
    dimensions->NNonUniformConnections = staged.NNonUniformConnections;
    dimensions->Grid.NConnections = (CellIndex_t) nnz;
    return TDICE_SUCCESS;
}

/******************************************************************************/

Error_t thermal_data_prepare
(
    ThermalData_t      *tdata,
    StackElementList_t *stack_elements_list,
    Dimensions_t       *dimensions,
    Analysis_t         *analysis
)
{
    Error_t result ;

    set_openblas_threads () ;

    tdata->Size = get_number_of_cells (dimensions) ;

    /* Alloc and set temperatures */

    tdata->Temperatures =

        (Temperature_t*) malloc (sizeof(Temperature_t) * tdata->Size) ;

    if (tdata->Temperatures == NULL)
    {
        fprintf (stderr, "Cannot malloc temperature array\n") ;

        return TDICE_FAILURE ;
    }

    /* Set Temperatures to the initial thermal state and builds SLU vector B */

    init_data (tdata->Temperatures, tdata->Size, analysis->InitialTemperature) ;

    dCreate_Dense_Matrix  /* Vector B */

        (&tdata->SLUMatrix_B, tdata->Size, 1,
         tdata->Temperatures, tdata->Size,
         SLU_DN, SLU_D, SLU_GE) ;

    //test for time
    //clock_t Time1 = clock() ;

    /* Alloc and fill the thermal grid */
    
    result = thermal_grid_build (&tdata->ThermalGrid, dimensions) ;

    if (result == TDICE_FAILURE)
    {
        fprintf (stderr, "Cannot malloc thermal grid\n") ;

        Destroy_SuperMatrix_Store (&tdata->SLUMatrix_B) ;

        free (tdata->Temperatures) ;

        return TDICE_FAILURE ;
    }

    result = thermal_grid_fill (&tdata->ThermalGrid, stack_elements_list) ;
    
    if (result == TDICE_FAILURE)
    {
        Destroy_SuperMatrix_Store (&tdata->SLUMatrix_B) ;

        free (tdata->Temperatures) ;

        return TDICE_FAILURE ;
    }

    /* Alloc and fill the power grid */

    result = power_grid_build (&tdata->PowerGrid, dimensions) ;

    if (result == TDICE_FAILURE)
    {
        fprintf (stderr, "Cannot malloc power grid\n") ;

        Destroy_SuperMatrix_Store (&tdata->SLUMatrix_B) ;

        free (tdata->Temperatures) ;

        thermal_grid_destroy (&tdata->ThermalGrid) ;

        return TDICE_FAILURE ;
    }

    power_grid_fill

        (&tdata->PowerGrid, &tdata->ThermalGrid, stack_elements_list, dimensions) ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

static Error_t assemble_matrix
(
    ThermalData_t *tdata,
    Dimensions_t  *dimensions,
    Analysis_t    *analysis
)
{
    /* Alloc and fill the system matrix and builds the SLU wrapper */
    Error_t result = system_matrix_build

        (&tdata->SM_A, tdata->Size, get_number_of_connections (dimensions), analysis->NumOfCores) ;

    if (result == TDICE_FAILURE)
    {
        fprintf (stderr, "Cannot malloc syatem matrix\n") ;

        Destroy_SuperMatrix_Store (&tdata->SLUMatrix_B) ;

        free (tdata->Temperatures) ;

        thermal_grid_destroy (&tdata->ThermalGrid) ;
        power_grid_destroy   (&tdata->PowerGrid) ;

        return TDICE_FAILURE ;
    }

    fill_system_matrix

        (&tdata->SM_A, &tdata->ThermalGrid, analysis, dimensions) ;

    fill_system_matrix_coordinates (&tdata->SM_A, &tdata->ThermalGrid, dimensions) ;

    // The length of a transient is not known in advance, assume some slots

    if (analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT)

        tdata->SM_A.ExpectedSolutions = 200 ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

Error_t thermal_data_factorize
(
    ThermalData_t *tdata,
    Dimensions_t  *dimensions,
    Analysis_t    *analysis
)
{
    if (   tdata->SM_A.ColumnPointers == NULL
        && assemble_matrix (tdata, dimensions, analysis) == TDICE_FAILURE)

        return TDICE_FAILURE ;

    return do_factorization (&tdata->SM_A) ;
}

/******************************************************************************/

Error_t thermal_data_assemble
(
    ThermalData_t      *tdata,
    StackElementList_t *stack_elements_list,
    Dimensions_t       *dimensions,
    Analysis_t         *analysis,
    MaterialList_t     *materials
)
{
    Error_t result ;

    set_openblas_threads () ;
    set_parallel_cores(analysis->NumOfCores);

    // re-evaluate the number of thermal grids
    // update number of connections in non-uniform grid scenario
    if (dimensions->NonUniform == 1)
    {

        update_number_of_cells (dimensions, stack_elements_list);
        
        ChipDimension_t (*position_info_ptr)[4] = malloc(dimensions->Grid.NCells * sizeof(ChipDimension_t[4]));
        CellIndex_t layer_cell_record[dimensions->Grid.NLayers+1]; // record the end index of each layer in the position_info
        dimensions->Cell_pointer = ( Non_uniform_cellListNode_t **)malloc(dimensions->Grid.NCells * sizeof ( Non_uniform_cellListNode_t *));

        if (position_info_ptr == NULL || dimensions->Cell_pointer == NULL)
        {
            free (position_info_ptr);
            free (dimensions->Cell_pointer) ;
            dimensions->Cell_pointer = NULL;
            return TDICE_FAILURE ;
        }

        memset(layer_cell_record, 0, sizeof layer_cell_record);
        // 0: caculate surroding
        // 1: TDICE_LAYER_BOTTOM_WALL, TDICE_LAYER_TOP_WALL, : they don't have connections in x and y directions
        // 2: TDICE_LAYER_VWALL_CHANNEL (2RM), TDICE_LAYER_CHANNEL_2RM: they don't have connections in the x direction
        // 3: TDICE_LAYER_VWALL_CHANNEL (pin) : it doesn't have connections in x and y directions
        // 4: spreader
        CellIndex_t layer_type_record[dimensions->Grid.NLayers+1];
        memset(layer_type_record, 0, sizeof layer_type_record);
        // get cell position for each cell and sace info to arrays position_info and layer_cell_record

        get_cell_position(position_info_ptr, layer_cell_record, layer_type_record, stack_elements_list, dimensions, materials);
        
        // /// Present time consumption for test
        // fprintf (stdout, "\n  (1.1) generate non-uniform cell took %.5f sec\n",
        // ( (double)clock() - Time ) / CLOCKS_PER_SEC ) ;

        result = build_nonuniform_connections
            (layer_cell_record, layer_type_record, position_info_ptr, dimensions);
        free(position_info_ptr);
        if (result == TDICE_FAILURE)
        {
            fprintf (stderr, "Cannot build non-uniform cell connections\n");
            return TDICE_FAILURE;
        }
    }

    result = thermal_data_prepare (tdata, stack_elements_list, dimensions, analysis) ;

    if (result == TDICE_FAILURE)

        return TDICE_FAILURE ;

    power_grid_fill_capacities (&tdata->PowerGrid, &tdata->ThermalGrid, dimensions) ;

    /// Present time consumption for test
    //fprintf (stdout, "  (1.4) thermal_grid_fill + power_grid_fill took %.5f sec\n",
    //    ( (double)clock() - Time1 ) / CLOCKS_PER_SEC ) ;
    //test for time
    // clock_t Time2 = clock() ;

    return assemble_matrix (tdata, dimensions, analysis) ;
}

/******************************************************************************/

Error_t thermal_data_build
(
    ThermalData_t      *tdata,
    StackElementList_t *stack_elements_list,
    Dimensions_t       *dimensions,
    Analysis_t         *analysis,
    MaterialList_t     *materials
)
{
    /// Present time consumption
    struct timespec start, node1, end;
    clock_gettime(CLOCK_MONOTONIC, &start);

    Error_t result = thermal_data_assemble

        (tdata, stack_elements_list, dimensions, analysis, materials) ;

    if (result == TDICE_FAILURE)

        return TDICE_FAILURE ;

    //String_t temp = "Matrix_A.txt" ;
    //system_matrix_print (tdata->SM_A, temp) ;

    // /// Present time consumption for test
    // fprintf (stdout, "fill system_matrix (in total) took %.5f sec\n",
    //     ( (double)clock() - Time2 ) / CLOCKS_PER_SEC ) ;

    clock_gettime(CLOCK_MONOTONIC, &node1);
    fprintf (stdout, "\nPreparing thermal data took %.5f sec\n\n",
        (node1.tv_sec - start.tv_sec) + (node1.tv_nsec - start.tv_nsec) / 1e9 ) ;
    
    //numofthreads = 50;
    //omp_set_num_threads(numofthreads);

    result = do_factorization (&tdata->SM_A) ;

    if (result == TDICE_FAILURE)
    {
        thermal_data_destroy (tdata) ;

        return TDICE_FAILURE ;
    }

    /// Present time consumption for test
    clock_gettime(CLOCK_MONOTONIC, &end);
    fprintf (stdout, "Factorization took %.5f sec\n",
        (end.tv_sec - start.tv_sec) + (end.tv_nsec - start.tv_nsec) / 1e9 ) ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

Error_t set_parallel_cores (Quantity_t num)
{
    // get the configured OpenMP threads
    Quantity_t max_threads = omp_get_max_threads();
    if (num > max_threads) {
        fprintf(stdout, "\nWarning: Requested number of thread (%d) exceeds the maximum available (%d), set to %d\n", num, max_threads, max_threads);
        omp_set_num_threads (max_threads) ;
        return TDICE_SUCCESS ;
    }

    omp_set_num_threads(num);
    fprintf(stdout, "\nUsed threads (%d) / maximum available for OpenMP (%d)", num, max_threads);
    return TDICE_SUCCESS ;
}

/******************************************************************************/

void thermal_data_destroy (ThermalData_t *tdata)
{
    free (tdata->Temperatures) ;
    free (tdata->CapacityRates) ;

    thermal_grid_destroy (&tdata->ThermalGrid) ;
    power_grid_destroy   (&tdata->PowerGrid) ;

    // The matrix is not built if only the outputs are simulated

    if (tdata->SM_A.ColumnPointers != NULL)

        system_matrix_destroy (&tdata->SM_A) ;

    Destroy_SuperMatrix_Store (&tdata->SLUMatrix_B) ;

    thermal_data_init (tdata) ;
}

/******************************************************************************/

void reset_thermal_state (ThermalData_t *tdata, Analysis_t *analysis)
{
    init_data (tdata->Temperatures, tdata->Size, analysis->InitialTemperature) ;
}

/******************************************************************************/

/* Computes capacity / step time. The division is done only once since the step
 * time does not change. */

static Error_t update_capacity_rates (ThermalData_t *tdata, Time_t step_time)
{
    if (tdata->CapacityRates != NULL && tdata->RatesStepTime == step_time)

        return TDICE_SUCCESS ;

    if (tdata->CapacityRates == NULL)

        tdata->CapacityRates = (double *) malloc (sizeof (double) * tdata->Size) ;

    if (tdata->CapacityRates == NULL)    return TDICE_FAILURE ;

    for (CellIndex_t i = 0u ; i < tdata->Size ; i++)

        tdata->CapacityRates [i] = tdata->PowerGrid.CellsCapacities [i] / step_time ;

    tdata->RatesStepTime = step_time ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

/* Fills the right hand side: sources + capacity / step time * temperatures */

static Error_t fill_system_vector (ThermalData_t *tdata, Time_t step_time)
{
    if (update_capacity_rates (tdata, step_time) == TDICE_FAILURE)    return TDICE_FAILURE ;

    CellIndex_t     size         = tdata->Size ;
    const double   *rates        = tdata->CapacityRates ;
    const Source_t *sources      = tdata->PowerGrid.Sources ;
    Temperature_t  *temperatures = tdata->Temperatures ;

    #pragma omp simd
    for (CellIndex_t i = 0u ; i < size ; i++)

        temperatures [i] = sources [i] + rates [i] * temperatures [i] ;

#ifdef PRINT_SYSTEM_VECTOR
    for (CellIndex_t i = 0u ; i < size ; i++)

        fprintf (stderr, " [%7d] | %e [b] = %e [s] + %e [c/dt] * [t]\n",
                 i, temperatures [i], sources [i], rates [i]) ;
#endif

    return TDICE_SUCCESS ;
}

/******************************************************************************/

static void fill_system_vector_steady
(
    Dimensions_t *dimensions,
    double       *vector,
    Source_t     *sources
)
{
    CellIndex_t layer ;
    CellIndex_t row ;
    CellIndex_t column ;

    if (dimensions->NonUniform == 1)
    {
        for (CellIndex_t i = 0; i<dimensions->Cell_list.Size; i++)
            *vector++ =   *sources++ ;
    }
    else
    {
        for (layer = first_layer (dimensions) ; layer <= last_layer (dimensions) ; layer++)
        {
            for (row = first_row (dimensions) ; row <= last_row (dimensions) ; row++)
            {
                for (column = first_column (dimensions) ; column <= last_column (dimensions) ; column++)
                {
                    *vector++ =   *sources++ ;

                    #ifdef PRINT_SYSTEM_VECTOR
                                    fprintf (stderr,
                                        " l %2d r %4d c %4d [%7d] | %e [b] = %e [s]\n",
                                        layer, row, column,
                                        get_cell_offset_in_stack (dimensions, layer, row, column),
                                        *(vector-1), *(sources-1)) ;
                    #endif

                } // FOR_EVERY_COLUMN
            } // FOR_EVERY_ROW
        } // FOR_EVERY_LAYER
    }
}

Error_t pluggable_heatsink(ThermalData_t *tdata, Dimensions_t *dimensions)
{
    // We have something to do only if we're using the pluggable heatsink model
    HeatSink_t *sink = tdata->ThermalGrid.TopHeatSink;
    if(sink == NULL || sink->SinkModel != TDICE_HEATSINK_TOP_PLUGGABLE)
            return TDICE_SUCCESS;
    
    //Get a pointer to the spreader temperatures
    double *SpreaderTemperatures = tdata->Temperatures;
    SpreaderTemperatures += get_spreader_cell_offset(dimensions,sink,0,0);
    
    Source_t *sources = tdata->PowerGrid.Sources;
    sources += get_spreader_cell_offset(dimensions,sink,0,0);
    
    // Call the pluggable heat sink function to compute the heat flows to
    // the heatsink
    if(sink->PluggableHeatsink(SpreaderTemperatures,sources))
    {
        fprintf(stderr, "Error: pluggable heatsink callback failed\n");
        return TDICE_FAILURE;
    }
    
    // Both 3D-ICE and plugin use passive sign convention
    unsigned int size = sink->NColumns * sink->NRows;
    unsigned int i;
    for(i = 0; i < size; i++)
        sources[i] = - sources[i];

    return TDICE_SUCCESS;
}

/******************************************************************************/

/* Simulates a step with the current sources */

SimResult_t advance_step
(
    ThermalData_t  *tdata,
    Dimensions_t   *dimensions,
    Analysis_t     *analysis
)
{
    if(pluggable_heatsink(tdata, dimensions) == TDICE_FAILURE)
        return TDICE_SOLVER_ERROR ;

    if (fill_system_vector (tdata, analysis->StepTime) == TDICE_FAILURE)

        return TDICE_SOLVER_ERROR ;

    Error_t res = solve_sparse_linear_system (&tdata->SM_A, &tdata->SLUMatrix_B) ;

    if (res != TDICE_SUCCESS)

        return TDICE_SOLVER_ERROR ;

    increase_by_step_time (analysis) ;

    if (slot_completed (analysis) == false)

        return TDICE_STEP_DONE ;

    else

        return TDICE_SLOT_DONE ;
}

/******************************************************************************/

SimResult_t emulate_step
(
    ThermalData_t  *tdata,
    Dimensions_t   *dimensions,
    Analysis_t     *analysis
)
{
    if (analysis->AnalysisType != TDICE_ANALYSIS_TYPE_TRANSIENT)

        return TDICE_WRONG_CONFIG ;

    if (slot_completed (analysis) == true)
    {
        Error_t result = update_source_vector (&tdata->PowerGrid, dimensions) ;
        #ifdef PRINT_DEBUG_INFO
            printf("sources info:\n");
            for(CellIndex_t i = 0; i < dimensions->Grid.NCells; i++)
                printf("%d:\t%f\n", i, *(tdata->PowerGrid.Sources+i));
        #endif

        if (result == TDICE_FAILURE)

            return TDICE_END_OF_SIMULATION ;
    }
    
    return advance_step (tdata, dimensions, analysis) ;
}

/******************************************************************************/

SimResult_t emulate_slot
(
    ThermalData_t  *tdata,
    Dimensions_t   *dimensions,
    Analysis_t     *analysis
)
{
    SimResult_t result ;

    // The sources are constant during a slot: if possible do all the steps at once

    if (   analysis->AnalysisType == TDICE_ANALYSIS_TYPE_TRANSIENT
        && slot_completed (analysis) == true
        && tdata->SM_A.Spectral != NULL
        && update_capacity_rates (tdata, analysis->StepTime) == TDICE_SUCCESS)
    {
        if (update_source_vector (&tdata->PowerGrid, dimensions) == TDICE_FAILURE)

            return TDICE_END_OF_SIMULATION ;

        if (advance_slot

                (&tdata->SM_A, tdata->PowerGrid.Sources, tdata->CapacityRates,
                 tdata->Temperatures, analysis->SlotLength) == TDICE_SUCCESS)
        {
            analysis->CurrentTime += analysis->SlotLength ;

            return TDICE_SLOT_DONE ;
        }

        // The sources have already been updated

        result = advance_step (tdata, dimensions, analysis) ;

        if (result != TDICE_STEP_DONE)    return result ;
    }

    do
    {

        result = emulate_step (tdata, dimensions, analysis) ;

    }   while (result == TDICE_STEP_DONE) ;

    return result ;
}

/******************************************************************************/

SimResult_t solve_steady_state (ThermalData_t *tdata, Dimensions_t *dimensions)
{
    fill_system_vector_steady (dimensions, tdata->Temperatures, tdata->PowerGrid.Sources) ;

    // String_t temp = "Vector_b.txt" ;
    // Vector_b_print (tdata->Temperatures, dimensions->Grid.NCells, temp) ;

    Error_t res;
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);

    res = solve_sparse_linear_system (&tdata->SM_A, &tdata->SLUMatrix_B) ;

    // Time consumption for solving the equation
    clock_gettime(CLOCK_MONOTONIC, &end);
    fprintf (stdout, "Solve took %.5f sec\n",
        (end.tv_sec - start.tv_sec) + (end.tv_nsec - start.tv_nsec) / 1e9 ) ;

    if (res != TDICE_SUCCESS)

        return TDICE_SOLVER_ERROR ;

    return TDICE_END_OF_SIMULATION ;
}

/******************************************************************************/

SimResult_t emulate_steady
(
    ThermalData_t  *tdata,
    Dimensions_t   *dimensions,
    Analysis_t     *analysis
)
{
    if (analysis->AnalysisType != TDICE_ANALYSIS_TYPE_STEADY)

        return TDICE_WRONG_CONFIG ;

    if(tdata->ThermalGrid.TopHeatSink &&
       tdata->ThermalGrid.TopHeatSink->SinkModel == TDICE_HEATSINK_TOP_PLUGGABLE)

        return TDICE_SOLVER_ERROR ; //TODO: support steady state pluggable sink

    Error_t result = update_source_vector (&tdata->PowerGrid, dimensions) ;
    #ifdef PRINT_DEBUG_INFO
        printf("sources info:\n");
        for(CellIndex_t i = 0; i < dimensions->Grid.NCells; i++)
            printf("%d:\t%f\n", i, *(tdata->PowerGrid.Sources+i));
    #endif
    if (result == TDICE_FAILURE)
    {
        fprintf (stderr,

            "Warning: no power trace given for steady state simulation\n") ;

        return TDICE_END_OF_SIMULATION ;
    }

    return solve_steady_state (tdata, dimensions) ;
}

/******************************************************************************/

Error_t update_coolant_flow_rate
(
    ThermalData_t  *tdata,
    Dimensions_t   *dimensions,
    Analysis_t     *analysis,
    CoolantFR_t     new_flow_rate
)
{
    tdata->ThermalGrid.Channel->Coolant.FlowRate =

        FLOW_RATE_FROM_MLMIN_TO_UM3SEC(new_flow_rate) ;

    // TODO replace with "update"

    fill_system_matrix (&tdata->SM_A, &tdata->ThermalGrid, analysis, dimensions) ;

    if (do_factorization (&tdata->SM_A) == TDICE_FAILURE)

        return TDICE_FAILURE ;

    update_channel_sources (&tdata->PowerGrid, dimensions) ;

    return TDICE_SUCCESS ;
}

/******************************************************************************/

Temperature_t get_cell_temperature
(
    ThermalData_t *tdata,
    Dimensions_t  *dimensions,
    CellIndex_t    layer_index,
    CellIndex_t    row_index,
    CellIndex_t    column_index
)
{
    CellIndex_t id = get_cell_offset_in_stack

                     (dimensions, layer_index, row_index, column_index) ;

    if (id >= get_number_of_cells (dimensions))

        return 0.0 ;

    else

        return *(tdata->Temperatures + id) ;
}

/******************************************************************************/

Error_t print_thermal_map
(
    ThermalData_t      *tdata,
    StackElementList_t *list,
    Dimensions_t       *dimensions,
    String_t            stack_element_id,
    String_t            file_name
)
{
    StackElement_t stkel ;

    stack_element_init (&stkel) ;

    string_copy (&stkel.Id, &stack_element_id) ;

    StackElement_t *tmp = stack_element_list_find (list, &stkel) ;

    if (tmp == NULL)
    {
        stack_element_destroy (&stkel) ;

        return TDICE_FAILURE ;
    }

    stack_element_destroy (&stkel) ;

    FILE *output_file = fopen (file_name, "w") ;

    if (output_file == NULL)
    {
        fprintf (stderr, "Unable to open output file %s\n", file_name) ;

        return TDICE_FAILURE ;
    }

    stack_element_print_thermal_map

        (tmp, dimensions, tdata->Temperatures, output_file) ;

    fclose (output_file) ;

    return TDICE_SUCCESS ;
}

void print_die_cell_material_non_uniform
(
    CellIndex_t *layer_cell_record,
    StackElementList_t *stack_elements_list, 
    Dimensions_t* dimensions
)
{
    if (dimensions->NonUniform == 1)
    {
        FILE *output_file = fopen ("cell_material_non_uniform.txt", "w") ;

        if (output_file == NULL)
        {
            fprintf (stderr, "Unable to open output file 'cell_material_non_uniform.txt'\n") ;
        }

        StackElementListNode_t *stkeln ;
        for (stkeln  = stack_elements_list->Last ;
             stkeln != NULL ;
             stkeln  = stkeln->Prev)
        { 
            StackElement_t *stkel = &stkeln->Data ;

            switch (stkel->SEType)
            {
                case TDICE_STACK_ELEMENT_DIE:
                {
                    CellIndex_t index = stkel->Offset ;
                    CellIndex_t cell_index = 0u ;
                    CellIndex_t i = 0u;
                    Non_uniform_cellListNode_t* cell_i = dimensions->Cell_list.First;

                    CellIndex_t layer_index = 0u ;
                    LayerListNode_t *lnd ;
                    

                    fprintf (output_file, "%s\n", stkel->Id) ;

                    for (lnd  = layer_list_end (&stkel->Pointer.Die->Layers) ;
                        lnd != NULL ;
                        lnd  = layer_list_prev (lnd))
                    {
                        fprintf (output_file, "Die_Layer: %d\n", layer_index) ;

                        if (index == 0u && layer_index == 0u)
                        {
                            for (; i < layer_cell_record[index + layer_index]; i ++)
                            {
                                fprintf (output_file, "%-3d  Material: %-10s Heat Capacity: %.2e   Layer: %d\n", 
                                         cell_index, cell_i->Data.Material.Id, cell_i->Data.Material.VolumetricHeatCapacity, cell_i->Data.layer_info) ;
                                cell_i = cell_i->Next;
                                cell_index ++;
                            }
                            cell_index = 0u;
                        }
                        else
                        {
                            for (; i < layer_cell_record[index + layer_index - 1]; i ++)
                                cell_i = cell_i->Next;

                            for (; i < layer_cell_record[index + layer_index]; i ++)
                            {
                                 fprintf (output_file, "%-3d  Material: %-10s Heat Capacity: %.2e   Layer: %d\n", 
                                         cell_index, cell_i->Data.Material.Id, cell_i->Data.Material.VolumetricHeatCapacity, cell_i->Data.layer_info) ;
                                cell_i = cell_i->Next;
                                cell_index ++;
                            }
                            cell_index = 0u;
                        }

                        layer_index ++;
                    }
                    break ;

                }

                case TDICE_STACK_ELEMENT_LAYER :
                {
                    fprintf (output_file, "Stack_Layer:   %s\n", stkel->Id) ;
                    break ;
                }

                case TDICE_STACK_ELEMENT_CHANNEL :
                {
                    fprintf (output_file, "Channel:   %s\n", stkel->Id) ;
                    break ;
                }
            
                case TDICE_STACK_ELEMENT_NONE :
                {
                    fprintf (stderr, "Unsupported stack element type\n") ;
                    break ;
                }
                default :
                {
                    fprintf (stderr, "Unsupported stack element type\n") ;
                    break ;
                }
            }
        }
        fclose (output_file) ;     
    }
}

void print_conductance_map_non_uniform
(
    CellIndex_t *layer_cell_record,
    StackElementList_t *stack_elements_list, 
    Dimensions_t* dimensions
)
{

    if (dimensions->NonUniform == 1)
    {

        //1 Store and output the conductance for each non-uniform cell
        CellDimension_t *conductance_list ;
        conductance_list = (CellDimension_t *) malloc (sizeof(CellDimension_t) * dimensions->Grid.NCells) ;
        // CellIndex_t counter = 0;
        // CellIndex_t num_elements = dimensions->Grid.NCells;

        // FILE *filevtk = fopen ("conductance_non_uniform.vtk", "w") ;
        // if (filevtk == NULL)
        // {
        //     fprintf (stderr, "Unable to open vtk file 'conductance_non_uniform.vtk'\n") ;
        // }
       
        // //output head information for vtk
        // fprintf (filevtk, "# vtk DataFile Version 3.0\n");
        // fprintf (filevtk, "3D Conductance Map\n");
        // fprintf (filevtk, "ASCII\n");
        // fprintf (filevtk, "DATASET UNSTRUCTURED_GRID\n");

        // // Number of points (8 points per hexahedron)
        // fprintf (filevtk, "POINTS %d float\n", dimensions->Grid.NCells * 8);

        // for (Non_uniform_cellListNode_t* cell_i = dimensions->Cell_list.First; cell_i != NULL; cell_i = cell_i->Next)
        // {
        //     // 8 corners of the hexahedron
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x, cell_i->Data.left_y, cell_i->Data.left_z);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x + cell_i->Data.length, cell_i->Data.left_y, cell_i->Data.left_z);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x + cell_i->Data.length, cell_i->Data.left_y + cell_i->Data.width, cell_i->Data.left_z);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x, cell_i->Data.left_y + cell_i->Data.width, cell_i->Data.left_z);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x, cell_i->Data.left_y, cell_i->Data.left_z + cell_i->Data.height);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x + cell_i->Data.length, cell_i->Data.left_y, cell_i->Data.left_z + cell_i->Data.height);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x + cell_i->Data.length, cell_i->Data.left_y + cell_i->Data.width, cell_i->Data.left_z + cell_i->Data.height);
        //     fprintf(filevtk, "%f %f %f\n", cell_i->Data.left_x, cell_i->Data.left_y + cell_i->Data.width, cell_i->Data.left_z + cell_i->Data.height);
        //     // only calculate the z-direction conductance here
        //     *(conductance_list+counter) = cell_i->Data.Material.ThermalConductivity[2] * cell_i->Data.length * cell_i->Data.width / cell_i->Data.height;
        //     counter++;  
        // }

        // // Write the hexahedron elements (8 points per hexahedron)
        // fprintf(filevtk, "CELLS %d %d\n", num_elements, num_elements * 9);
        // for (CellIndex_t i = 0; i < num_elements; i++) 
        // {
        //     fprintf(filevtk, "8 %d %d %d %d %d %d %d %d\n", 
        //         i * 8, i * 8 + 1, i * 8 + 2, i * 8 + 3,
        //         i * 8 + 4, i * 8 + 5, i * 8 + 6, i * 8 + 7);
        // }

        // // Cell types (12 corresponds to VTK_HEXAHEDRON)
        // fprintf(filevtk, "CELL_TYPES %d\n", num_elements);
        // for (CellIndex_t i = 0; i < num_elements; i++) 
        // {
        //     fprintf(filevtk, "12\n");
        // }

        // // Temperature data (assigning values to each hexahedron)
        // fprintf(filevtk, "CELL_DATA %d\n", num_elements);
        // fprintf(filevtk, "SCALARS Conductance float 1\n");
        // fprintf(filevtk, "LOOKUP_TABLE default\n");
        // counter = 0 ;
        // for (CellIndex_t i = 0; i < num_elements; i++) 
        // {
        //     fprintf(filevtk, "%f\n", *(conductance_list+counter));
        //     counter++;
        // }
        
        // fprintf (filevtk, "\n") ;
        // fclose (filevtk) ;
        // --------------------------------------------------------------------------------------------------------------
        // output the total conductance for each layer
        FILE *output_file = fopen ("conductance_layer.txt", "w") ;

        if (output_file == NULL)
        {
            fprintf (stderr, "Unable to open output file 'conductance_layer.txt'\n") ;
        }

        StackElementListNode_t *stkeln ;
        for (stkeln  = stack_elements_list->Last ;
             stkeln != NULL ;
             stkeln  = stkeln->Prev)
        { 
            StackElement_t *stkel = &stkeln->Data ;

            switch (stkel->SEType)
            {
                case TDICE_STACK_ELEMENT_DIE:
                {
                    CellIndex_t index = stkel->Offset ;
                    CellIndex_t cell_index = 0u ;   // index within one layer
                    CellIndex_t i = 0u;
                    Non_uniform_cellListNode_t* cell_i = dimensions->Cell_list.First;
                    Conductance_t layer_conductance  = 0;  // total z-direction conductance
                    Conductance_t layer_area  = 0;         // total area for grids
                    Conductance_t layer_height  = 0;       // height for that layer

                    CellIndex_t layer_index = 0u ;         // number of grids for that layer
                    LayerListNode_t *lnd ;
                    

                    fprintf (output_file, "%s\n", stkel->Id) ;

                    for (lnd  = layer_list_end (&stkel->Pointer.Die->Layers) ;
                        lnd != NULL ;
                        lnd  = layer_list_prev (lnd))
                    {

                        if (index == 0u && layer_index == 0u)
                        {
                            layer_height = cell_i->Data.height ;
                            for (; i < layer_cell_record[index + layer_index]; i ++)
                            {  
                                // add conductance for each cell
                                layer_conductance += cell_i->Data.Material.ThermalConductivity[2] * cell_i->Data.length * cell_i->Data.width / cell_i->Data.height;
                                layer_area += cell_i->Data.length * cell_i->Data.width ;
                                cell_i = cell_i->Next;
                                cell_index ++;
                            }
                    
                        }
                        else
                        {
                            /*for (; i < layer_cell_record[index + layer_index - 1]; i ++)
                                cell_i = cell_i->Next;*/
                            cell_i = dimensions->Cell_pointer[layer_cell_record[index + layer_index - 1]] ;

                            layer_height = cell_i->Data.height ;
                            for (i = layer_cell_record[index + layer_index - 1]; i < layer_cell_record[index + layer_index]; i ++)
                            {
                                layer_conductance += cell_i->Data.Material.ThermalConductivity[2] * cell_i->Data.length * cell_i->Data.width / cell_i->Data.height;
                                layer_area += cell_i->Data.length * cell_i->Data.width ;
                                cell_i = cell_i->Next;
                                cell_index ++;
                            }
                            
                        }
                        fprintf (output_file, "Cells: %d     Area: %f     Ave_Length: %f     Height: %f     Conductance: %f     \n", 
                                    cell_index, layer_area, sqrt(layer_area / cell_index), layer_height, layer_conductance) ;
                                         
                        layer_conductance = 0 ;
                        layer_area = 0 ;
                        cell_index = 0u ;
                        layer_index ++ ;    
                    }
                    fprintf (output_file, "\n") ;
                    break ;

                }

                case TDICE_STACK_ELEMENT_LAYER :
                {
                    fprintf (output_file, "(!not profiled) Layer:   %s\n\n", stkel->Id) ;
                    break ;
                }

                case TDICE_STACK_ELEMENT_CHANNEL :
                {
                    fprintf (output_file, "(!not profiled) Channel:   %s\n\n", stkel->Id) ;
                    break ;
                }
            
                case TDICE_STACK_ELEMENT_NONE :
                {
                    fprintf (stderr, "Unsupported stack element type\n") ;
                    break ;
                }
                default :
                {
                    fprintf (stderr, "Unsupported stack element type\n") ;
                    break ;
                }
            }
        }
        fclose (output_file) ;  

        free(conductance_list);
    }   

}

void print_connections_non_uniform
(
    Dimensions_t* dimensions
)
{
    if (dimensions->NonUniform == 1)
    {
        FILE *output_file = fopen ("cell_connection.txt", "w") ;

        if (output_file == NULL)
        {
            fprintf (stderr, "Unable to open output file 'cell_connection.txt'\n") ;
        }

        for (Quantity_t index = 0; index < dimensions->NNonUniformConnections; index++)
        {
            const Connection_t *connection = &dimensions->Connections[index];
            fprintf (output_file, "%d %d\n", connection->node1 + 1, connection->node2 + 1) ;
        }
         fclose (output_file) ;
    }
}
