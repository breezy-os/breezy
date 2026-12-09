
#include "breezy/bz_window_management.h"

#include <limits.h>
#include <stdlib.h>

#include <wayland-server.h>
#include <xdg-shell-server-protocol.h>
#include <xkbcommon/xkbcommon.h>

#include "breezy/bz_animation.h"
#include "breezy/bz_wayland.h"
#include "breezy/bz_list.h"
#include "breezy/bz_logger.h"
#include "breezy/bz_wl_devices.h"
#include "breezy/bz_xdg_shell.h"
#include "breezy/bz_breezy.h"
#include "breezy/bz_graphics.h"


// =================================================================================================
//  File Variables / Declarations
// -------------------------------------------------------------------------------------------------

// -- Initialization / Teardown --

// -- Workspaces --
static struct bz_workspace *bz_ws_create_workspace(struct bz_active_output *output);
static void bz_ws_free_workspace(void *space);
static int bz_ws_normalize_workspaces(struct bz_active_output *output);
static struct bz_workspace *bz_ws_get_neighboring_workspace(struct bz_active_output *output, enum bz_in_out direction, bool loop);
static void bz_ws_reorder_workspace_animation(struct bz_workspace *out_space, struct bz_workspace *in_space, enum bz_in_out direction, int32_t anim_id);

// -- Tiling --
static struct bz_position bz_tile_get_coords_relative_to_active_section(struct bz_window_mgmt *mgmt, enum bz_direction direction);
static struct bz_section *bz_tile_get_nearest_window_section(struct bz_section *section, struct bz_position coords);
static struct bz_section *bz_tile_get_prior_section_in_split(struct bz_split *split, struct bz_position coords);
// Section Manipulation
static struct bz_section *bz_tile_create_new_window_section(struct bz_rect bounds, struct bz_surface *surface);
static void bz_tile_delete_section(struct bz_window_mgmt *mgmt, struct bz_section *section);
static void bz_tile_link_to_parent_split(struct bz_split *parent_split, struct bz_section *child_section, struct bz_section *after_section);
static void bz_tile_unlink_from_parent_split(struct bz_section *child_section);
static void bz_tile_add_section_to_section(struct bz_user_config *config, struct bz_section *target_section, struct bz_section *new_section, struct bz_section *after_section);
static struct bz_section *bz_tile_create_window_after_section(struct bz_user_config *config, struct bz_section *target_section, struct bz_surface *surface, struct bz_section *after_section);
static void bz_tile_remove_section_from_split(struct bz_user_config *config, struct bz_section *to_remove);
static void bz_tile_move_section(struct bz_user_config *config, struct bz_section *destination_parent, struct bz_section *section, struct bz_section *after_section);
static void bz_tile_move_section_across_workspaces(struct bz_user_config *config, struct bz_workspace *source_ws, struct bz_section *source_section, struct bz_workspace *target_ws, struct bz_section *after_section);
static bool does_not_belong_to_surface(void *current, void *match_data);
static int bz_tile_convert_root_into_child_of_new_split(struct bz_active_output *output);
static void bz_tile_convert_window_to_split(struct bz_user_config *config, struct bz_section *section);
static void bz_tile_redistribute_section(struct bz_user_config *config, struct bz_section *section, struct bz_rect bounds, bool skip_animation);
static void bz_tile_collapse_split(struct bz_user_config *config, struct bz_split *split);
static void bz_tile_flatten_similar_nested_splits(struct bz_split *parent);

// -- Windows --
static void bz_window_track_activable_surface(struct bz_window_mgmt *mgmt, struct bz_surface *surface);
static struct bz_surface *bz_window_check_surface_for_overlap(struct bz_active_output *output, struct bz_surface *surface, struct bz_position position);
static struct bz_surface *bz_window_get_parent_activable_surface(struct bz_surface *surface);

// -- Focus --
static void bz_focus_auto_focus(struct bz_window_mgmt *mgmt);

// -- Animation --
static void bz_anim_add_animation(struct bz_surface *surface, struct bz_animation *animation);
static void bz_anim_remove_animation_by_id(struct bz_surface *surface, int32_t id);
static void bz_anim_zoom_surface(struct bz_surface *surface, int32_t animation_id, float start_scale, float end_scale, struct bz_position relative_to, uint64_t duration_ms, uint64_t delay_ms, float (*tween_fn)(float));
static void bz_anim_fade_surface(struct bz_surface *surface, int32_t animation_id, float start_opacity, float end_opacity, uint64_t duration_ms, uint64_t delay_ms, float (*tween_fn)(float));
static void bz_anim_reposition_surface(struct bz_surface *surface, int32_t animation_id, struct bz_rect start_bounds, struct bz_rect end_bounds, uint64_t duration_ms, uint64_t delay_ms, float (*tween_fn)(float));
static void bz_anim_zoom_workspace(struct bz_workspace *workspace, int32_t animation_id, float start_scale, float end_scale, uint64_t duration_ms, uint64_t delay_ms, float (*tween_fn)(float));
static void bz_anim_fade_workspace(struct bz_workspace *workspace, int32_t animation_id, float start_opacity, float end_opacity, uint64_t duration_ms, uint64_t delay_ms, float (*tween_fn)(float));


// =================================================================================================
//  Initialization / Teardown
// -------------------------------------------------------------------------------------------------

int bz_mgmt_initialize(struct bz_breezy *breezy)
{
	struct bz_window_mgmt *mgmt = &breezy->window_mgmt;
	mgmt->config = &breezy->user_config;

	mgmt->active_outputs = bz_list_create();
	if (mgmt->active_outputs == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate memory for active outputs.");
		return 2;
	}

	// TODO: Add support for multiple active outputs. Will need to pass them in somehow..?
	//   Or better yet, make it a separate function..? "bz_mgmt_add_output()"
	struct bz_active_output *active_output = calloc(1, sizeof(*active_output));
	if (active_output == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate memory for active outputs.");
		return 3;
	}
	active_output->output = breezy->drm.current_output;
	bz_list_append(mgmt->active_outputs, active_output);

	struct bz_active_output *out; bz_list_foreach(out, mgmt->active_outputs) {
		out->workspaces = bz_list_create();
		if (out->workspaces == nullptr) {
			bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate memory for workspaces.");
			return 4;
		}

		int status = bz_ws_normalize_workspaces(out);
		if (status < 0) {
			bz_error(BZ_LOG_WINDOW_MGMT, "Failed to initialize workspaces on startup: %d", status);
			return 5;
		}
		out->current_space = out->workspaces->head->data;
	}

	return 0;
}

void bz_mgmt_cleanup(struct bz_window_mgmt *mgmt)
{
	if (mgmt->active_outputs != nullptr) {
		struct bz_active_output *out; bz_list_foreach(out, mgmt->active_outputs) {
			if (out->workspaces != nullptr) {
				bz_list_free(out->workspaces, bz_ws_free_workspace);
				out->current_space = nullptr;
			}
		}
		bz_list_free(mgmt->active_outputs, free);
	}

	// Note: The bz_output resources are cleaned up elsewhere
}


// =================================================================================================
//  Workspaces
// -------------------------------------------------------------------------------------------------

static struct bz_workspace *bz_ws_create_workspace(struct bz_active_output *output)
{
	// Allocations
	struct bz_workspace *space = calloc(1, sizeof(*space));
	if (space == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate space for new workspace.");
		return nullptr;
	}
	struct bz_section *root = calloc(1, sizeof(*root));
	if (root == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate space for root tile.");
		return nullptr;
	}
	struct bz_list *activable_surfaces = bz_list_create();
	if (activable_surfaces == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate space for activable surfaces.");
		return nullptr;
	}
	struct bz_list *active_animations = bz_list_create();
	if (active_animations == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate space for active animations.");
		return nullptr;
	}

	// Data Assignment
	root->bounds = output->output->compositor_bounds;
	root->type = BZ_SECTION_UNINITIALIZED;
	space->root = root;
	space->output = output;
	space->activable_surfaces = activable_surfaces;
	space->active_animations = active_animations;

	return space;
}

static void bz_ws_free_workspace(void *workspace)
{
	struct bz_workspace *space = workspace;
	if (space->root != nullptr) {
		bz_tile_free_section(space->root, true);
	}
	if (space->activable_surfaces != nullptr) {
		bz_list_free(space->activable_surfaces, nullptr);
	}
	if (space->active_animations != nullptr) {
		bz_list_free(space->active_animations, nullptr);
	}
	free(space);
}

static int bz_ws_normalize_workspaces(struct bz_active_output *output)
{
	struct bz_list *workspaces = output->workspaces;

	// If our workspaces are uninitialized, add one and exit.
	if (workspaces->length == 0) {
		goto append_new_workspace;
	}

	// If there's just a single, uninitialized workspace, we're good to exit early.
	if (workspaces->length == 1 && ((struct bz_workspace *)workspaces->head->data)->root->type == BZ_SECTION_UNINITIALIZED) {
		return 0;
	}

	// Make sure we have at least one initialized workspace.
	bool has_one_initialized = false;
	struct bz_workspace *ws; bz_list_foreach(ws, workspaces) {
		if (ws->root->type != BZ_SECTION_UNINITIALIZED) {
			has_one_initialized = true;
			break;
		}
	}
	if (!has_one_initialized) {
		// We want to reduce the list of uninitialized workspaces down to just one; it doesn't matter which.
		struct bz_workspace *sole_ws = bz_list_shift(workspaces);
		bz_list_clear(workspaces, bz_ws_free_workspace);
		bz_list_append(workspaces, sole_ws);
		output->current_space = sole_ws;
		output->transitioning_space = nullptr;
		return 0;
	}

	// Shift all empty workspaces from the front of the list to the end.
	struct bz_workspace *curr = workspaces->head->data;
	while (curr->root->type == BZ_SECTION_UNINITIALIZED) {
		bz_list_shift(workspaces); // Ignoring retval because it's already stored in "curr".
		bz_list_append(workspaces, curr);
		curr = workspaces->head->data;
	}

	// If the final workspace isn't empty, add a new one.
	if (((struct bz_workspace *)workspaces->tail->data)->root->type != BZ_SECTION_UNINITIALIZED) {
		goto append_new_workspace;
	}

	// Collapse multiple empty workspaces at the end into one.
	struct bz_workspace *final = bz_list_pop(workspaces);
	bool focus_last = false;
	while (((struct bz_workspace *)workspaces->tail->data)->root->type == BZ_SECTION_UNINITIALIZED) {
		// If we're about to delete the currently-focused space, we'll need to update our currently
		//   focused space after the while-loop.
		if (output->current_space == final)       { focus_last = true; }
		if (output->transitioning_space == final) { output->transitioning_space = nullptr; }
		bz_ws_free_workspace(final);
		final = bz_list_pop(workspaces);
	}
	bz_list_append(workspaces, final);
	if (focus_last) {
		output->current_space = final;
	}

	return 0;

	append_new_workspace:
		struct bz_workspace *new_ws = bz_ws_create_workspace(output);
		if (new_ws == nullptr) {
			bz_error(BZ_LOG_WINDOW_MGMT, "Failed to create new workspace during normalization.");
			return -1;
		}
		bz_list_append(workspaces, new_ws);
		return 0;
}

static struct bz_workspace *bz_ws_get_neighboring_workspace(struct bz_active_output *output, enum bz_in_out direction, bool loop)
{
	struct bz_workspace *target = nullptr;
	if (direction == BZ_IN) {
		if (output->workspaces->head->data != output->current_space) {
			target = bz_list_get_item_before(output->workspaces, output->current_space);
		} else if (loop) {
			target = output->workspaces->tail->data;
		} else {
			target = bz_ws_create_workspace(output);
			bz_list_insert(output->workspaces, target, nullptr);
		}

	} else if (direction == BZ_OUT) {
		if (output->workspaces->tail->data != output->current_space) {
			target = bz_list_get_item_after(output->workspaces, output->current_space);
		} else if (loop) {
			target = output->workspaces->head->data;
		} else {
			target = bz_ws_create_workspace(output);
			bz_list_append(output->workspaces, target);
		}
	}

	if (target == nullptr) {
		// This should never come up.
		bz_error(BZ_LOG_INPUT, "Failed to find workspace before/after the current one.");
		return nullptr;
	}

	return target;
}

static void bz_ws_reorder_workspace_animation(
	struct bz_workspace *out_space,
	struct bz_workspace *in_space,
	enum bz_in_out direction,
	int32_t anim_id
) {
	// -- Time Sync Start --------------------------------------------------------------------------
	bz_animation_synchronize_start(0);

	// Transition out
	if (out_space != nullptr) {
		bz_anim_fade_workspace(out_space, anim_id, 0.0f, 0.5f, 150,   0, bz_linear_tween);
		bz_anim_fade_workspace(out_space, anim_id, 0.5f, 0.0f, 150, 150, bz_linear_tween);
		if (direction == BZ_IN) {
			bz_anim_zoom_workspace(out_space, anim_id, 0.9f, 1.2f, 300, 0, bz_linear_tween);
		} else {
			bz_anim_zoom_workspace(out_space, anim_id, 1.1f, 0.8f, 300, 0, bz_linear_tween);
		}
	}

	// Transition in
	if (direction == BZ_IN) {
		bz_anim_zoom_workspace(in_space, anim_id, 1.0f, 0.9f, 100,   0, bz_ease_in_sine_tween);
		bz_anim_zoom_workspace(in_space, anim_id, 0.9f, 1.0f, 200, 100, bz_ease_inout_back_tween);
	} else {
		bz_anim_zoom_workspace(in_space, anim_id, 1.0f, 1.1f, 100,   0, bz_ease_in_sine_tween);
		bz_anim_zoom_workspace(in_space, anim_id, 1.1f, 1.0f, 200, 100, bz_ease_inout_back_tween);
	}

	bz_animation_synchronize_end();
	// -- Time Sync End ----------------------------------------------------------------------------
}

void bz_ws_switch_workspace(struct bz_breezy *breezy, enum bz_in_out direction)
{
	// TODO: Support multiple outputs
	struct bz_active_output *output = breezy->window_mgmt.active_outputs->head->data;

	struct bz_workspace *target = bz_ws_get_neighboring_workspace(output, direction, true);
	if (target == nullptr) {
		return; // This should never come up.
	}

	// Update the current workspace to the new one.
	output->transitioning_space = output->current_space;
	output->transition_on_top = direction == BZ_IN;
	output->current_space = target;
	bz_focus_auto_focus(&breezy->window_mgmt);
	bz_graphics_schedule_render(breezy);

	// Animation out
	struct bz_workspace *out_space = output->transitioning_space;
	struct bz_workspace *in_space = output->current_space;
	if (direction == BZ_IN) {
		bz_anim_zoom_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 1.4f, 200, 0, bz_ease_out_cubic_tween);
		bz_anim_fade_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 0.0f, 200, 0, bz_linear_tween);
		bz_anim_zoom_workspace(in_space,  BZ_ANIM_SWITCH_WS, 0.6f, 1.0f, 200, 0, bz_ease_out_cubic_tween);
		bz_anim_fade_workspace(in_space,  BZ_ANIM_SWITCH_WS, 0.0f, 1.0f, 200, 0, bz_linear_tween);
	} else {
		bz_anim_zoom_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 0.6f, 200, 0, bz_ease_out_cubic_tween);
		bz_anim_fade_workspace(out_space, BZ_ANIM_SWITCH_WS, 1.0f, 0.0f, 200, 0, bz_linear_tween);
		bz_anim_zoom_workspace(in_space,  BZ_ANIM_SWITCH_WS, 1.4f, 1.0f, 200, 0, bz_ease_out_cubic_tween);
		bz_anim_fade_workspace(in_space,  BZ_ANIM_SWITCH_WS, 0.0f, 1.0f, 200, 0, bz_linear_tween);
	}
}

void bz_ws_reorder_workspace(struct bz_breezy *breezy, enum bz_in_out direction)
{
	// TODO: Support multiple outputs
	struct bz_active_output *output = breezy->window_mgmt.active_outputs->head->data;

	struct bz_workspace *target = bz_ws_get_neighboring_workspace(output, direction, false);
	if (target == nullptr) {
		return; // This should never come up.
	}

	// Swap the order of these two items
	output->transitioning_space = target;
	output->transition_on_top = true;
	int status = bz_list_swap_items(output->workspaces, output->current_space, target);
	if (status != 0) {
		bz_error(BZ_LOG_INPUT, "Failed to swap workspaces.");
		return;
	}

	bz_ws_normalize_workspaces(output);
	bz_graphics_schedule_render(breezy);

	// Transition the workspaces
	struct bz_workspace *out_space = output->transitioning_space;
	struct bz_workspace *in_space = output->current_space;
	bz_ws_reorder_workspace_animation(out_space, in_space, direction, BZ_ANIM_REORDER_WS);
}

void bz_ws_move_window_to_workspace(struct bz_breezy *breezy, enum bz_in_out direction)
{
	// TODO: Support multiple outputs
	struct bz_active_output *output = breezy->window_mgmt.active_outputs->head->data;

	// Look up our source workspace/window/section.
	struct bz_workspace *source = output->current_space;
	struct bz_section *source_section = bz_tile_get_active_section(&breezy->window_mgmt);
	if (source_section == nullptr) {
		bz_error(BZ_LOG_INPUT, "Failed to move window between workspaces: No source section.");
		return;
	}
	struct bz_surface *source_surface = source_section->window;
	struct bz_position centerpoint = {
		.x = source_section->bounds.x + source_section->bounds.w/2,
		.y = source_section->bounds.y + source_section->bounds.h/2
	};

	// Look up our target workspace/section
	struct bz_workspace *target = bz_ws_get_neighboring_workspace(output, direction, false);
	if (target == nullptr) { return; } // This should never come up.
	struct bz_section *target_section = bz_tile_get_leaf_at_coordinates(target->root, centerpoint);
	target_section = bz_tile_get_nearest_window_section(target_section, centerpoint);
	if (target_section == nullptr) {
		target_section = target->root; // Safety fallback
	}

	// Move the window
	bz_tile_move_section_across_workspaces(&breezy->user_config, source, source_section, target, target_section);

	// Update our workspaces
	output->transitioning_space = output->current_space;
	output->transition_on_top = direction == BZ_IN;
	output->current_space = target;
	bz_ws_normalize_workspaces(output);
	bz_graphics_schedule_render(breezy);

	// Transition the workspaces
	struct bz_workspace *out_space = output->transitioning_space;
	struct bz_workspace *in_space = output->current_space;
	bz_ws_reorder_workspace_animation(out_space, in_space, direction, BZ_ANIM_MOVE_WINDOW_WS);

	// Remove the transition from the active/source window, including its subsurfaces and popups.
	struct bz_surface *inner; bz_list_foreach(inner, source_surface->active_state->surface_stack) {
		bz_anim_remove_animation_by_id(inner, BZ_ANIM_MOVE_WINDOW_WS);
	}
	struct bz_xdg_popup *popup; bz_list_foreach(popup, source_surface->popups) {
		struct bz_surface *pu_inner; bz_list_foreach(pu_inner, popup->wlsurface->active_state->surface_stack) {
			bz_anim_remove_animation_by_id(pu_inner, BZ_ANIM_MOVE_WINDOW_WS);
		}
	}
}


// =================================================================================================
//  Tiling
// -------------------------------------------------------------------------------------------------

static struct bz_position bz_tile_get_coords_relative_to_active_section(struct bz_window_mgmt *mgmt, enum bz_direction direction)
{
	struct bz_section *section = bz_tile_get_active_section(mgmt);
	if (section == nullptr) { goto return_0_0; }

	uint32_t gap = mgmt->config->tile_gap;

	switch (direction) {
	case BZ_UP:
		return (struct bz_position){
			.x = section->bounds.x + section->bounds.w/2,
			.y = section->bounds.y - gap - 2
		};
	case BZ_DOWN:
		return (struct bz_position){
			.x = section->bounds.x + section->bounds.w/2,
			.y = section->bounds.y + section->bounds.h + gap + 2
		};
	case BZ_LEFT:
		return (struct bz_position){
			.x = section->bounds.x - gap - 2,
			.y = section->bounds.y + section->bounds.h/2
		};
	case BZ_RIGHT:
		return (struct bz_position){
			.x = section->bounds.x + section->bounds.w + gap + 2,
			.y = section->bounds.y + section->bounds.h/2
		};
	default:
		bz_error(BZ_LOG_WINDOW_MGMT, "Unrecognized direction when getting coordinates. Returning 0,0.");
	}

	return_0_0:
		return (struct bz_position){ .x = 0, .y = 0 };
}

/**
 * Returns the nearest window section to the given coordinates limiting the search to things within
 * the given "section". If the given section is a divider, the divider memory will be automatically
 * freed once it's been used.
 */
static struct bz_section *bz_tile_get_nearest_window_section(
	struct bz_section *section,
	struct bz_position coords
) {
	if (section == nullptr) {
		return nullptr;
	}
	switch (section->type) {
	case BZ_SECTION_WINDOW:
		return section;
	case BZ_SECTION_DIVIDER:
		struct bz_section *to_return = section->divider->section_before;
		bz_tile_free_section(section, false);
		return bz_tile_get_nearest_window_section(to_return, coords);
	case BZ_SECTION_SPLIT:
		int min_dist = INT_MAX;
		struct bz_section *closest = nullptr;
		struct bz_section *inner; bz_list_foreach(inner, section->split->sections) {
			int distance = section->split->direction == BZ_SPLIT_DIR_ROW
				? abs(inner->bounds.x + inner->bounds.w/2 - coords.x)
				: abs(inner->bounds.y + inner->bounds.h/2 - coords.y);
			if (distance < min_dist || closest == nullptr) {
				closest = inner;
				min_dist = distance;
			} else {
				return bz_tile_get_nearest_window_section(closest, coords);
			}
		}
		// In case the final item in the loop is the closest.
		return bz_tile_get_nearest_window_section(closest, coords);
	case BZ_SECTION_UNINITIALIZED:
	default:
		return nullptr;
	}
}

static struct bz_section *bz_tile_get_prior_section_in_split(
	struct bz_split *split,
	struct bz_position coords
) {
	struct bz_section *prev = nullptr;
	struct bz_section *inner; bz_list_foreach(inner, split->sections) {
		int delta = split->direction == BZ_SPLIT_DIR_ROW
			? inner->bounds.x + inner->bounds.w/2 - coords.x
			: inner->bounds.y + inner->bounds.h/2 - coords.y;
		if (delta > 0) { break; }
		prev = inner;
	}
	return prev;
}

/** Creates and returns the section, but doesn't add it anywhere. */
static struct bz_section *bz_tile_create_new_window_section(
	struct bz_rect bounds,
	struct bz_surface *surface
) {
	struct bz_section *section = calloc(1, sizeof(*section));
	if (section == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to allocate memory for a new section.");
		return nullptr;
	}
	section->parent = nullptr;
	section->bounds = bounds;
	section->type = BZ_SECTION_WINDOW;
	section->window = surface;
	surface->section = section;
	return section;
}

/** No-op when section is not a window. */
static void bz_tile_delete_section(
	struct bz_window_mgmt *mgmt,
	struct bz_section *section
) {
	if (section->type != BZ_SECTION_WINDOW) {
		return;
	}

	// TODO: Support multiple outputs. Here, I think we want to pull the output from the section somehow...
	struct bz_active_output *output = mgmt->active_outputs->head->data;

	// Clear the surface's backreference to this section
	if (section->window != nullptr) {
		section->window->section = nullptr;
	}

	if (section->parent == nullptr) {
		section->type = BZ_SECTION_UNINITIALIZED;
		section->window = nullptr;
		bz_ws_normalize_workspaces(output);
	} else {
		bz_tile_remove_section_from_split(mgmt->config, section);
		bz_tile_free_section(section, false);
	}
}

/**
 * Doesn't resize anything. Just updates the parent's section list and the backreferences for the
 * newly added child_section.
 */
static void bz_tile_link_to_parent_split(
	struct bz_split *parent_split,
	struct bz_section *child_section,
	struct bz_section *after_section
) {
	if (child_section->parent != nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Attempted to link a child to a parent, but child already has a parent.");
		return;
	}
	int status = bz_list_insert(parent_split->sections, child_section, after_section);
	if (status < 0) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Failed to insert section into parent split: %d", status);
		return;
	}
	child_section->parent = parent_split;
}

/**
 * Doesn't resize anything. Just updates the parent's section list and the backreferences for the
 * removed child_section.
 */
static void bz_tile_unlink_from_parent_split(struct bz_section *child_section)
{
	if (child_section->parent == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Attempted to unlink a child from a parent, but the child had no parent.");
		return;
	}
	int status = bz_list_remove(child_section->parent->sections, child_section, nullptr);
	if (status == 1) {
		child_section->parent = nullptr;
	} else if (status == 0) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Child not found on parent when attempting to unlink the two.");
	} else {
		bz_error(BZ_LOG_WINDOW_MGMT, "Unexpected error when attempting to unlink child from parent.");
	}
}

/**
 * Creates a new window section for the given surface, adds it to the target section after the
 * "after_section", and returns the new window section. When "after_section" is a nullptr, the new
 * section is inserted as the first item in the target section.
 *
 * If the target section is a window (not a split), then it's turned into a split before the
 * insert occurs.
 */
static struct bz_section *bz_tile_create_window_after_section(
	struct bz_user_config *config,
	struct bz_section *target_section,
	struct bz_surface *surface,
	struct bz_section *after_section
) {
	// Determine the new bounds of the surface. The "0" values will get populated during the "redistribute" step.
	uint32_t num_items = (target_section->type == BZ_SECTION_SPLIT) ? target_section->split->sections->length : 1;
	struct bz_rect bounds = {
		.x = -1, .y = -1, // Indicates it's not yet set. Gets fixed on next redistribute.
		// It doesn't matter which direction the split is in. The incorrect bound will be hard reset when redistributed.
		.w = target_section->bounds.w / num_items,
		.h = target_section->bounds.h / num_items
	};

	// Create the new surface. Bounds are temporary - only the dimensions should be proportionally accurate.
	struct bz_section *new_section = bz_tile_create_new_window_section(bounds, surface);

	// Add it to its parent
	bz_tile_add_section_to_section(config, target_section, new_section, after_section);

	return new_section;
}

/**
 * Adds the new section to target_section, linking the section with its new parent, and resizing the
 * new section and its neighbor as appropriate. If the target section is not already a split, it will
 * be turned into one.
 */
static void bz_tile_add_section_to_section(
	struct bz_user_config *config,
	struct bz_section *target_section,
	struct bz_section *new_section,
	struct bz_section *after_section
) {
	bz_tile_convert_window_to_split(config, target_section); // no-op if target is already a split.
	// If we just created a split from a window, then we need to make sure to update the original
	//   after_section pointer to be the new, inner window section.
	if (after_section == target_section) {
		after_section = target_section->split->sections->head->data;
	}
	bz_tile_link_to_parent_split(target_section->split, new_section, after_section);
	bz_tile_redistribute_section(config, target_section, target_section->bounds, false);
}

/**
 * Removes and unlinks the given section from its parent split, but DOES NOT FREE the section. This
 * allows for moving the section to a new location, or manual freeing afterwords if desired. The
 * parent split/section is resized to fill the gap, and will be collapsed if necessary.
 *
 * If the given section doesn't have a parent split, this is a no-op.
 */
static void bz_tile_remove_section_from_split(
	struct bz_user_config *config,
	struct bz_section *to_remove
) {
	if (to_remove->parent == nullptr) {
		return;
	}
	struct bz_split *parent_split = to_remove->parent;
	bz_tile_unlink_from_parent_split(to_remove);
	bz_tile_redistribute_section(config, parent_split->section, parent_split->section->bounds, false);
	bz_tile_collapse_split(config, parent_split); // no-op if not needed
}

/**
 * Moves a section from its parent to a different section, properly collapsing everything and
 * redistributing it as needed. It's a similar process to calling "remove_section_from_split"
 * followed by "add_section_to_section", but the redistribute / collapse step is saved until
 * the end.
 *
 * If the given section doesn't have a parent split, this is a no-op.
 */
static void bz_tile_move_section(
	struct bz_user_config *config,
	struct bz_section *destination_parent,
	struct bz_section *section,
	struct bz_section *after_section
) {
	if (section->parent == nullptr) {
		return;
	}

	// Prepare the destination
	bz_tile_convert_window_to_split(config, destination_parent); // no-op if target is already a split.
	// If we just created a split from a window, then we need to make sure to update the original
	//   after_section pointer to be the new, inner window section.
	if (after_section == destination_parent) {
		after_section = destination_parent->split->sections->head->data;
	}

	// Move from source to destination
	struct bz_section *source_parent = section->parent->section;
	bz_tile_unlink_from_parent_split(section);
	bz_tile_link_to_parent_split(destination_parent->split, section, after_section);

	// Clean up
	bz_tile_redistribute_section(config, destination_parent, destination_parent->bounds, false);
	bz_tile_redistribute_section(config, source_parent, source_parent->bounds, false);
	bz_tile_collapse_split(config, source_parent->split); // no-op if not needed
}

static void bz_tile_move_section_across_workspaces(
	struct bz_user_config *config,
	struct bz_workspace *source_ws,
	struct bz_section *source_section,
	struct bz_workspace *target_ws,
	struct bz_section *after_section
) {
	// Param validation. Source must be a window. Target must be a window or root section.
	if (source_section->type != BZ_SECTION_WINDOW) {
		return;
	}
	if (after_section->type != BZ_SECTION_WINDOW && after_section->type != BZ_SECTION_UNINITIALIZED) {
		return;
	}

	struct bz_rect original_bounds = source_section->bounds;
	struct bz_rect new_bounds = after_section->bounds;

	// Remove it from the source workspace
	struct bz_surface *source_surface = source_section->window;
	if (source_section->parent == nullptr) {
		source_section->type = BZ_SECTION_UNINITIALIZED;
		source_section->window = nullptr;
		source_surface->section = nullptr; // Gets reassigned below.
	} else {
		bz_tile_remove_section_from_split(config, source_section);
		bz_tile_free_section(source_section, false);
	}

	// Add it to the target workspace
	if (after_section->type == BZ_SECTION_UNINITIALIZED) {
		after_section->type = BZ_SECTION_WINDOW;
		after_section->window = source_surface;
		after_section->bounds = original_bounds;
		source_surface->section = after_section;
		bz_tile_redistribute_section(config, after_section, new_bounds, false);
	} else {
		// TODO: There's a cascading shrinkage "bug" here when moving between workspaces, but the
		//   only way to fix it is by storing section sizes as relative values, not absolute, which
		//   is going to impact quite a lot...
		struct bz_section *new_section = bz_tile_create_new_window_section(original_bounds, source_surface);
		struct bz_section *parent_section = after_section->parent == nullptr ? after_section : after_section->parent->section;
		bz_tile_add_section_to_section(config, parent_section, new_section, after_section);
	}

	// As of writing, the surface *must* be a toplevel, but programming this defensively.
	if (source_surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
		struct bz_animation *anim; bz_list_foreach(anim, source_surface->transformations) {
			bz_list_remove(source_surface->xdgtoplevel->workspace->active_animations, anim, nullptr);
			bz_list_append(target_ws->active_animations, anim);
		}

		// TODO-dl14: Also move animations on this toplevel's subsurfaces/popups?
		//   In order to do this, we'll need to first ADD those animations to the workspace's list.
		//
		// struct bz_animation *anim;
		// struct bz_surface *inner; bz_list_foreach(inner, source_surface->active_state->surface_stack) {
		// 	bz_list_foreach(anim, inner->transformations) {
		// 		bz_list_remove(source_surface->xdgtoplevel->workspace->active_animations, anim, nullptr);
		// 		bz_list_append(target_ws->active_animations, anim);
		// 	}
		// }
		// struct bz_xdg_popup *popup; bz_list_foreach(popup, source_surface->popups) {
		// 	struct bz_surface *pu_inner; bz_list_foreach(pu_inner, popup->wlsurface->active_state->surface_stack) {
		// 		bz_mgmt_remove_animation_by_id(pu_inner, BZ_ANIM_MOVE_WINDOW_WS);
		// 	}
		// }
		source_surface->xdgtoplevel->workspace = target_ws;
	} else {
		bz_warn(BZ_LOG_WINDOW_MGMT, "Expected a toplevel, but surface was a %d.", source_surface->role);
	}

	// Move the source surface and its "activable surfaces" to the new workspace's activable list.
	// Need to maintain the moved surfaces relative order to each other.
	struct bz_list *moved_surfaces = bz_list_create();
	struct bz_surface *surf; bz_list_foreach(surf, source_ws->activable_surfaces) {
		if (!does_not_belong_to_surface(surf, source_surface)) {
			bz_list_append(moved_surfaces, surf);
		}
	}
	bz_list_filter(source_ws->activable_surfaces, source_surface, does_not_belong_to_surface, nullptr);
	bz_list_move_to_end(moved_surfaces, target_ws->activable_surfaces);
	bz_list_free(moved_surfaces, nullptr);
}

// TODO: Delete this when reworking bz_list_filter method..?
static bool does_not_belong_to_surface(void *current, void *match_data)
{
	struct bz_surface *parent_surf = match_data;

	struct bz_surface *current_surf = current;
	struct bz_surface *root_surf = bz_get_root_surface(current_surf);

	return root_surf == nullptr || root_surf != parent_surf;
}

/**
 * The current root tile becomes a child to a new root tile. The new root tile is then returned. The
 * current root must be a split or else this method returns a nullptr and is considered an error.
 * The new split will be created in the opposite direction, and have only a single section in it.
 */
static int bz_tile_convert_root_into_child_of_new_split(
	struct bz_active_output *output
) {
	struct bz_section *initial_root = output->current_space->root;
	if (initial_root->type != BZ_SECTION_SPLIT || initial_root->split == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Attempted to convert a non-split root into a child of a new split.");
		return -1;
	}

	struct bz_section *new_root = calloc(1, sizeof(*new_root));
	struct bz_split *new_split = calloc(1, sizeof(*new_split));
	new_root->bounds = initial_root->bounds;
	new_root->type = BZ_SECTION_SPLIT;
	new_root->split = new_split;
	new_split->section = new_root;
	new_split->direction = initial_root->split->direction == BZ_SPLIT_DIR_COLUMN ? BZ_SPLIT_DIR_ROW : BZ_SPLIT_DIR_COLUMN;
	new_split->sections = bz_list_create();
	bz_tile_link_to_parent_split(new_split, initial_root, nullptr);

	output->current_space->root = new_root;
	return 0;
}

/**
 * Converts the given section from a window into a split. If it's not a window, this is a no-op.
 */
static void bz_tile_convert_window_to_split(struct bz_user_config *config, struct bz_section *section)
{
	// No-op if it's not a window.
	if (section->type != BZ_SECTION_WINDOW) {
		return;
	}

	// Create a new window section to house the original window.
	struct bz_section *new_window = bz_tile_create_new_window_section(section->bounds, section->window);

	// Convert the existing section into a split
	section->type = BZ_SECTION_SPLIT;
	section->split = calloc(1, sizeof(*section->split));
	if (section->parent != nullptr) {
		// If this is a non-root split, we split in the opposite direction of the parent split.
		section->split->direction = section->parent->direction == BZ_SPLIT_DIR_ROW ? BZ_SPLIT_DIR_COLUMN : BZ_SPLIT_DIR_ROW;
	} else {
		// If this is the root split, we split based on dimensions, and also shrink the bounds and x/y by the gap size.
		section->split->direction = section->bounds.w > section->bounds.h ? BZ_SPLIT_DIR_ROW : BZ_SPLIT_DIR_COLUMN;
		section->bounds.x += config->tile_gap;
		section->bounds.y += config->tile_gap;
		section->bounds.w -= (config->tile_gap + config->tile_gap);
		section->bounds.h -= (config->tile_gap + config->tile_gap);
	}
	section->split->sections = bz_list_create();
	section->split->section = section;

	// Link the new window to the original (now-split) section.
	bz_tile_link_to_parent_split(section->split, new_window, nullptr);
}

/**
 * Grows or shrinks the given section to fit into the new bounds. Works recursively for split
 * sections, and reconfigures any toplevels as appropriate.
 */
static void bz_tile_redistribute_section(
	struct bz_user_config *config,
	struct bz_section *section,
	struct bz_rect bounds,
	bool skip_animation
) {
	if (section->type == BZ_SECTION_WINDOW) {
		// Run an animation if the size has changed
		bool is_section_placed = !(section->bounds.x == -1 && section->bounds.y == -1);
		if (!skip_animation && is_section_placed && !bz_rects_are_equal(&section->bounds, &bounds)) {
			bz_anim_reposition_surface(section->window, 0, section->bounds, bounds, 200, 0, bz_ease_out_cubic_tween);
		}
		section->bounds = bounds;
		bz_xdg_surface_configure_toplevel(section->window);
		return;
	}

	struct bz_section *inner; // Used for below loops.

	// Step 1: Figure out the total dimension of the inner sections in the direction of the split.
	uint32_t total_size = 0;
	bz_list_foreach(inner, section->split->sections) {
		total_size += section->split->direction == BZ_SPLIT_DIR_COLUMN
			? inner->bounds.h
			: inner->bounds.w;
	}
	total_size += (config->tile_gap * (section->split->sections->length-1));

	// Step 2: Adjust the bounds of each section to be their percentage of the total, making sure we
	//   don't go over. Also update the position and the "other dimension" as we go.
	uint32_t bounds_size = (section->split->direction == BZ_SPLIT_DIR_COLUMN ? bounds.h : bounds.w);
	uint32_t remaining_size = bounds_size;
	struct bz_position pos = { .x = bounds.x, .y = bounds.y };
	bz_list_foreach(inner, section->split->sections) {
		// Determine the new "rescaled" dimension
		uint32_t new_size = remaining_size;
		if (section->split->sections->tail->data != inner) {
			// If this isn't the last item, then compute new size based on percentages
			uint64_t old_size = (section->split->direction == BZ_SPLIT_DIR_COLUMN) ? inner->bounds.h : inner->bounds.w;
			new_size = (uint32_t)(old_size * bounds_size / total_size);
		}
		// Determine the new bounds for this section
		struct bz_rect new_bounds = {
			.x = pos.x,
			.y = pos.y,
			.w = (section->split->direction == BZ_SPLIT_DIR_COLUMN) ? bounds.w : new_size,
			.h = (section->split->direction == BZ_SPLIT_DIR_COLUMN) ? new_size : bounds.h,
		};
		bz_tile_redistribute_section(config, inner, new_bounds, skip_animation);
		if (section->split->direction == BZ_SPLIT_DIR_COLUMN) {
			pos.y += new_size + config->tile_gap;
		} else {
			pos.x += new_size + config->tile_gap;
		}
		remaining_size -= (new_size + config->tile_gap);
	}

	// Step 3: Update the official bounds of the section.
	section->bounds = bounds;
}

/**
 * If split just has one section, this combines it into the parent. If it's the root split, then it
 * is turned into the remaining child section. If the split has many sections, this is a no-op.
 */
static void bz_tile_collapse_split(
	struct bz_user_config *config,
	struct bz_split *split
) {
	if (split == nullptr || split->sections->length > 1) {
		return;
	}

	struct bz_section *remaining_sect = split->sections->head->data;

	// Root split is turned into the remaining child section.
	if (split->section->parent == nullptr) {
		struct bz_section *root_sect = split->section;
		// Don't need the split anymore.
		bz_list_free(split->sections, nullptr);
		free(split);

		// Promote the remaining section into the new root
		root_sect->type = remaining_sect->type;
		if (remaining_sect->type == BZ_SECTION_WINDOW) {
			root_sect->window = remaining_sect->window;
			remaining_sect->window->section = root_sect;
		} else if (remaining_sect->type == BZ_SECTION_SPLIT) {
			root_sect->split = remaining_sect->split;
			remaining_sect->split->section = root_sect;
		}
		free(remaining_sect);

		// Remove the outer margin (if there's just one window left)
		if (root_sect->type == BZ_SECTION_WINDOW) {
			root_sect->bounds.x -= config->tile_gap;
			root_sect->bounds.y -= config->tile_gap;
			root_sect->bounds.w += config->tile_gap + config->tile_gap;
			root_sect->bounds.h += config->tile_gap + config->tile_gap;
			bz_tile_redistribute_section(config, root_sect, root_sect->bounds, false);
		}

		return;
	}

	// Not the root; combine into its parent.
	struct bz_split *parent = split->section->parent;
	bz_list_replace(parent->sections, split->section, remaining_sect, nullptr);
	remaining_sect->parent = parent;
	bz_tile_free_section(split->section, false);
	if (remaining_sect->type == BZ_SECTION_SPLIT && remaining_sect->split->direction == parent->direction) {
		bz_tile_flatten_similar_nested_splits(parent);
	}
}

static void bz_tile_flatten_similar_nested_splits(
	struct bz_split *parent
) {
	const struct bz_node *curr = parent->sections->head;
	while (curr != nullptr) {
		struct bz_section *inner = curr->data;
		if (inner->type == BZ_SECTION_SPLIT && inner->split->direction == parent->direction) {
			// Set up for our next iteration
			curr = inner->split->sections->head;
			// Update the children of inner to point to their new parent
			struct bz_section *new_child; bz_list_foreach(new_child, inner->split->sections) {
				new_child->parent = parent;
			}
			// Update the parent's list of sections
			bz_list_insert_list(parent->sections, inner->split->sections, inner);
			bz_list_remove(parent->sections, inner, nullptr);
			// Clean up
			bz_tile_free_section(inner, false);
		} else {
			curr = curr->next;
		}
	}
}

/**
 * Frees the section's memory allocation(s), including its immediate split/divider struct when
 * applicable. If "free_recursively" is set, will traverse into the split's subsections and free
 * those as well, if present.
 */
void bz_tile_free_section(
	struct bz_section *section,
	bool free_recursively
) {
	if (section->type == BZ_SECTION_SPLIT && section->split != nullptr) {
		if (free_recursively) {
			struct bz_section *inner; bz_list_foreach(inner, section->split->sections) {
				bz_tile_free_section(inner, free_recursively);
			}
		}
		bz_list_free(section->split->sections, nullptr);
		free(section->split);
	} else if (section->type == BZ_SECTION_DIVIDER && section->divider != nullptr) {
		free(section->divider);
	}
	free(section);
}

struct bz_section *bz_tile_get_active_section(struct bz_window_mgmt *mgmt)
{
	struct bz_surface *active_surf = bz_get_root_surface(mgmt->keyboard_focus);
	return (active_surf && active_surf->section) ? active_surf->section : nullptr;
}

/**
 * Returns the leaf node, which is any non-split section, at the given coordinates. If the provided
 * root does not contain the coordinates, nullptr is returned.
 */
struct bz_section *bz_tile_get_leaf_at_coordinates(
	struct bz_section *root,
	struct bz_position coords
) {
	if (!bz_contains_point(&root->bounds, &coords)) {
		return nullptr;
	}

	// Start at the root
	struct bz_section *leafmost_section = root;

	if (leafmost_section->type == BZ_SECTION_SPLIT) {
		// Iterate over the child sections checking for overlap. Each time we find a match,
		// drill deeper, updating our leafmost section as we go.
		struct bz_section *inner; bz_list_foreach(inner, root->split->sections) {
			if (bz_contains_point(&inner->bounds, &coords)) {
				leafmost_section = bz_tile_get_leaf_at_coordinates(inner, coords);
			}
		}
	}

	// If our leafmost section is a leaf, return it as-is.
	if (leafmost_section->type != BZ_SECTION_SPLIT) {
		return leafmost_section;
	}

	// Otherwise, no window contains the coordinates; we're in a gap. Create a new divider struct to
	// return, using the leafmost split to identify the neighboring windows.
	enum bz_split_direction split_dir = leafmost_section->split->direction;
	struct bz_divider *divider = calloc(1, sizeof(*divider));
	divider->direction = split_dir == BZ_SPLIT_DIR_COLUMN ? BZ_DIVIDER_HORIZONTAL : BZ_DIVIDER_VERTICAL;
	struct bz_section *divider_sect = calloc(1, sizeof(*divider_sect));
	divider_sect->parent = leafmost_section->split;
	divider_sect->type = BZ_SECTION_DIVIDER;
	divider_sect->divider = divider;
	divider->section = divider_sect;

	// Figure out the sections that surround the divider
	struct bz_section *subsect; bz_list_foreach(subsect, leafmost_section->split->sections) {
		if (
			(split_dir == BZ_SPLIT_DIR_COLUMN && subsect->bounds.y < coords.y) ||
			(split_dir == BZ_SPLIT_DIR_ROW && subsect->bounds.x < coords.x)
		) {
			divider->section_before = subsect;
		} else {
			divider->section_after = subsect;
			break;
		}
	}

	// Compute the bounds of the divider
	if (split_dir == BZ_SPLIT_DIR_COLUMN) {
		divider_sect->bounds = (struct bz_rect){
			.x = divider->section_before->bounds.x,
			.y = divider->section_before->bounds.y + divider->section_before->bounds.h,
			.w = divider->section_before->bounds.w,
			.h = divider->section_after->bounds.y - (divider->section_before->bounds.y + divider->section_before->bounds.h)
		};
	} else {
		divider_sect->bounds = (struct bz_rect){
			.x = divider->section_before->bounds.x + divider->section_before->bounds.w,
			.y = divider->section_before->bounds.y,
			.w = divider->section_after->bounds.x - (divider->section_before->bounds.x + divider->section_before->bounds.w),
			.h = divider->section_before->bounds.h
		};
	}

	return divider_sect;
}

void bz_tile_move_active_section(struct bz_breezy *breezy, enum bz_direction direction)
{
	// TODO: Support multiple outputs
	struct bz_active_output *output = breezy->window_mgmt.active_outputs->head->data;

	// If there's just one (or zero) windows open, nothing to move.
	if (output->current_space->root->type != BZ_SECTION_SPLIT) {
		return;
	}

	// Figure out some relevant sections
	struct bz_section *active_section = bz_tile_get_active_section(&breezy->window_mgmt);
	struct bz_split *parent_split = active_section->parent;
	bool is_parallel =
		((direction == BZ_UP   || direction == BZ_DOWN)  && active_section->parent->direction == BZ_SPLIT_DIR_COLUMN) ||
		((direction == BZ_LEFT || direction == BZ_RIGHT) && active_section->parent->direction == BZ_SPLIT_DIR_ROW);
	struct bz_section *sibling_moving_into = nullptr;
	if (is_parallel) {
		sibling_moving_into = (direction == BZ_UP || direction == BZ_LEFT)
			? bz_list_get_item_before(parent_split->sections, active_section)
			: bz_list_get_item_after(parent_split->sections, active_section);
	}

	// If moving into a SIBLING WINDOW, and there are only two windows, swap the two.
	if (parent_split->sections->length == 2 && sibling_moving_into != nullptr && sibling_moving_into->type == BZ_SECTION_WINDOW) {
		struct bz_section *first_item = bz_list_shift(active_section->parent->sections);
		bz_list_append(active_section->parent->sections, first_item);
		bz_tile_redistribute_section(&breezy->user_config, active_section->parent->section, active_section->parent->section->bounds, false);
		return;
	}

	// If moving into a SIBLING WINDOW, and there are many windows, convert the target into a split and join that split.
	if (parent_split->sections->length > 2 && sibling_moving_into != nullptr && sibling_moving_into->type == BZ_SECTION_WINDOW) {
		bz_tile_move_section(&breezy->user_config, sibling_moving_into, active_section, sibling_moving_into);
		return;
	}

	// If moving into a SIBLING SPLIT, join the split, leaving the parent.
	if (sibling_moving_into != nullptr && sibling_moving_into->type == BZ_SECTION_SPLIT) {
		struct bz_position ping_coord = bz_tile_get_coords_relative_to_active_section(&breezy->window_mgmt, direction);
		struct bz_section *insert_after = bz_tile_get_prior_section_in_split(sibling_moving_into->split, ping_coord);
		bz_tile_move_section(&breezy->user_config, sibling_moving_into, active_section, insert_after);
		return;
	}

	// If moving perpendicular to the current split, join the grandparent split either before (when up/left)
	//   or after (when down/right) the current parent.
	if (!is_parallel) {
		// Prep the grandparent. If the grandparent is null, then we must be at the root.
		if (parent_split->section->parent == nullptr) {
			if (bz_tile_convert_root_into_child_of_new_split(output) != 0) {
				bz_error(BZ_LOG_INPUT, "Failed to convert root into child when moving window.");
				return;
			}
		}
		struct bz_section *grandparent = parent_split->section->parent->section;
		struct bz_section *insert_after = parent_split->section;
		if (direction == BZ_UP || direction == BZ_LEFT) {
			insert_after = bz_list_get_item_before(grandparent->split->sections, parent_split->section);
		}
		bz_tile_move_section(&breezy->user_config, grandparent, active_section, insert_after);
		return;
	}

	// If moving parallel and OUT OF to the current split, join the great-grandparent split either
	//   before (when up/left) or after (when down/right) the current grandparent.
	if (is_parallel && sibling_moving_into == nullptr) {
		// If the grandparent doesn't exist, we don't move.
		if (parent_split->section->parent == nullptr) {
			return;
		}
		struct bz_section *grandparent = parent_split->section->parent->section;
		// If the GREAT-grandparent doesn't exist, we create it.
		if (grandparent->parent == nullptr) {
			if (bz_tile_convert_root_into_child_of_new_split(output) != 0) {
				bz_error(BZ_LOG_INPUT, "Failed to convert root into child when moving window.");
				return;
			}
		}
		struct bz_section *great_grandparent = grandparent->parent->section;
		struct bz_section *insert_after = grandparent;
		if (direction == BZ_UP || direction == BZ_LEFT) {
			insert_after = bz_list_get_item_before(great_grandparent->split->sections, grandparent);
		}
		bz_tile_move_section(&breezy->user_config, great_grandparent, active_section, insert_after);
		return;
	}
}

void bz_tile_focus_relative_section(struct bz_breezy *breezy, enum bz_direction direction)
{
	// TODO: Support multiple outputs
	struct bz_active_output *output = breezy->window_mgmt.active_outputs->head->data;

	struct bz_position ping_coord = bz_tile_get_coords_relative_to_active_section(
		&breezy->window_mgmt,
		direction
	);

	struct bz_section *pinged_section = bz_tile_get_leaf_at_coordinates(
		output->current_space->root,
		ping_coord
	);
	if (pinged_section != nullptr && pinged_section->type != BZ_SECTION_UNINITIALIZED) {
		pinged_section = bz_tile_get_nearest_window_section(pinged_section, ping_coord);
		if (pinged_section == nullptr) { // Should be impossible.
			bz_warn(BZ_LOG_WINDOW_MGMT, "Failed to find nearest window to given coordinates.");
			return;
		}
		bz_focus_clear_pointer_focus(&breezy->window_mgmt);
		bz_focus_clear_keyboard_focus(&breezy->window_mgmt);
		bz_focus_set_pointer_focus(&breezy->window_mgmt, pinged_section->window);
		bz_focus_set_keyboard_focus(&breezy->window_mgmt, pinged_section->window);
	}
}

void bz_tile_drag_divider(
	struct bz_user_config *config,
	struct bz_divider *divider,
	double distance
) {
	struct bz_section *before = divider->section_before;
	struct bz_section *after = divider->section_after;
	if (divider->direction == BZ_DIVIDER_HORIZONTAL) {
		if (before->bounds.h + distance < 200 || after->bounds.h - distance < 200) {
			return; // Enforces a minimum size.
		}
		before->bounds.h += distance;
		after->bounds.y += distance;
		after->bounds.h -= distance;
	} else {
		if (before->bounds.w + distance < 200 || after->bounds.w - distance < 200) {
			return; // Enforces a minimum size.
		}
		before->bounds.w += distance;
		after->bounds.x += distance;
		after->bounds.w -= distance;
	}
	bz_tile_redistribute_section(config, before, before->bounds, true);
	bz_tile_redistribute_section(config, after, after->bounds, true);
}

void bz_tile_center_cursor_on_active_section(
	struct bz_breezy *breezy
) {
	struct bz_section *section = bz_tile_get_active_section(&breezy->window_mgmt);
	if (section == nullptr) { return; }

	// Move the cursor
	struct bz_position new_cursor_location = {
		.x = section->bounds.x + section->bounds.w/2,
		.y = section->bounds.y + section->bounds.h/2,
	};
	breezy->gl.cursor.compositor_bounds.x = new_cursor_location.x;
	breezy->gl.cursor.compositor_bounds.y = new_cursor_location.y;
	breezy->window_mgmt.last_cursor_loc = new_cursor_location;
}


// =================================================================================================
//  Windows / Focus
// -------------------------------------------------------------------------------------------------

void bz_window_place_window(
	struct bz_window_mgmt *mgmt,
	struct bz_surface *surface
) {
	if (surface->role != BZ_SURF_ROLE_XDG_TOPLEVEL) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Attempted to place a non-toplevel window.");
		return;
	}

	// TODO: Support multiple outputs. Maybe use the one containing the pointer for this fn..?
	struct bz_active_output *output = mgmt->active_outputs->head->data;

	// TODO: Take into consideration min/max size
	// if (bzsurf->active_state->min_size) {
	// 	if (bzsurf->active_state->min_size->w > 0) {
	// 		rec_size.w = bz_max(rec_size.w, bzsurf->active_state->min_size->w);
	// 	}
	// 	if (bzsurf->active_state->min_size->h > 0) {
	// 		rec_size.h = bz_max(rec_size.h, bzsurf->active_state->min_size->h);
	// 	}
	// }
	// if (bzsurf->active_state->max_size) {
	// 	if (bzsurf->active_state->max_size->w > 0) {
	// 		rec_size.w = bz_min(rec_size.w, bzsurf->active_state->max_size->w);
	// 	}
	// 	if (bzsurf->active_state->max_size->h > 0) {
	// 		rec_size.h = bz_min(rec_size.h, bzsurf->active_state->max_size->h);
	// 	}
	// }

	struct bz_xdg_toplevel *toplevel = surface->xdgtoplevel;
	toplevel->workspace = output->current_space;

	// If it's the first tile, return the full bounds
	if (output->current_space->root->type == BZ_SECTION_UNINITIALIZED) {
		output->current_space->root->type = BZ_SECTION_WINDOW;
		output->current_space->root->window = surface;
		surface->section = output->current_space->root;
		bz_ws_normalize_workspaces(output);
		return;
	}

	// Otherwise, split the section containing the active window.
	struct bz_section *target_section = bz_tile_get_active_section(mgmt);
	if (target_section == nullptr) {
		target_section = output->current_space->root; // Safety fallback, not expected.
	}
	enum bz_split_direction should_split_in = target_section->bounds.w > target_section->bounds.h
		? BZ_SPLIT_DIR_ROW : BZ_SPLIT_DIR_COLUMN;
	if (target_section->parent != nullptr && target_section->parent->direction == should_split_in) {
		// Add to the existing split list of the parent
		bz_tile_create_window_after_section(mgmt->config, target_section->parent->section, surface, target_section);
	} else {
		// Create a new split list at the current node
		bz_tile_create_window_after_section(mgmt->config, target_section, surface, target_section);
	}
}

void bz_window_display_window(
	struct bz_breezy *breezy,
	struct bz_surface *surface
) {
	struct bz_window_mgmt *mgmt = &breezy->window_mgmt;

	// Make sure it isn't already being displayed.
	// TODO: This is called on basically every commit. Let's make it more efficient.
	struct bz_active_output *output; bz_list_foreach(output, mgmt->active_outputs) {
		struct bz_workspace *space; bz_list_foreach(space, output->workspaces) {
			if (bz_list_contains(space->activable_surfaces, surface)) {
				return;
			}
		}
	}

	// Make sure it's a supported surface role
	if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
		// Focus the new window
		bz_focus_clear_keyboard_focus(mgmt);
		bz_focus_set_keyboard_focus(mgmt, surface);
		bz_tile_center_cursor_on_active_section(breezy);

		// Add some transformations to bring the surface in.
		struct bz_position sect_center = {
			.x = surface->section->bounds.x + surface->section->bounds.w/2,
			.y = surface->section->bounds.y + surface->section->bounds.h/2,
		};
		bz_anim_zoom_surface(surface, 0, 0.8f, 1.0f, sect_center, 200, 0, bz_ease_out_back_tween);
		bz_anim_fade_surface(surface, 0, 0.0f, 1.0f, 100, 0, bz_linear_tween);

	} else if (surface->role == BZ_SURF_ROLE_XDG_POPUP) {
		// Popups only claim keyboard focus when a "grab" event is submitted. No need to do it here.
		//   Still need to track the popup though, just not change focus.
		bz_window_track_activable_surface(mgmt, surface);
		struct bz_surface *toplevel = bz_popup_get_associated_toplevel(surface);
		if (toplevel->appears_focused) {
			bz_focus_update_focus_for_children(surface, true);
		}

	} else {
		bz_warn(BZ_LOG_WINDOW_MGMT, "Non-toplevel surface provided in window manager: %d", surface->role);
		return;
	}
}

int bz_window_close(struct bz_surface *surface)
{
	if (surface == nullptr) {
		bz_warn(BZ_LOG_WINDOW_MGMT, "Attempted to close null surface.");
		return -1;
	}

	if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
		xdg_toplevel_send_close(surface->xdgtoplevel->resource);
	} else if (surface->role == BZ_SURF_ROLE_XDG_POPUP) {
		struct bz_surface *toplevel = bz_popup_get_associated_toplevel(surface);
		if (toplevel != nullptr) {
			xdg_toplevel_send_close(toplevel->xdgtoplevel->resource);
		}
	} else {
		bz_error(BZ_LOG_WINDOW_MGMT, "Unrecognized surface role when closing.");
		return -2;
	}

	return 0;
}

/** Handles surface destructors by removing the surface from our global tracking list. */
void bz_window_untrack_surface_on_destroy(struct bz_surface *surface_data)
{
	// Collect some useful references
	struct wl_client *client = wl_resource_get_client(surface_data->resource);
	struct bz_client *client_data = wl_client_get_user_data(client);
	struct bz_window_mgmt *mgmt = &client_data->breezy->window_mgmt;

	// We only care about toplevels and popups for our activable_surfaces list
	if (
		surface_data->role == BZ_SURF_ROLE_XDG_TOPLEVEL ||
		surface_data->role == BZ_SURF_ROLE_XDG_POPUP
	) {
		// There's no telling which workspace this surface belongs to. Gotta check 'em all!
		bool found = false;
		struct bz_active_output *output; bz_list_foreach(output, mgmt->active_outputs) {
			struct bz_workspace *space; bz_list_foreach(space, output->workspaces) {
				// Remove the bz_surface from our globally-tracked list of activable surfaces
				int status = bz_list_remove(space->activable_surfaces, surface_data, nullptr);
				if (status == 1) {
					found = true;

					// Remove the bz_section from our tile manager.
					if (surface_data->section != nullptr) {
						bz_tile_delete_section(mgmt, surface_data->section);
					}

					break; // No need to check the other outputs/spaces. Already found it.
				}
			}
			if (found) { break; }
		}
	}

	// No need to emit leave events since the targeted surface was destroyed.
	if (mgmt->pointer_focus == surface_data) {
		mgmt->pointer_focus = nullptr;
	}

	// If we removed the surface that had keyboard focus, then look for a new surface to focus.
	if (mgmt->keyboard_focus == surface_data) {
		mgmt->keyboard_focus = nullptr;
		bz_focus_update_focus_for_full_tree(surface_data, false);
		bz_focus_auto_focus(mgmt);
	}
}

struct bz_surface *bz_window_get_surface_at_position(
	struct bz_window_mgmt *mgmt,
	struct bz_position position
) {
	// TODO: Support multiple outputs by only checking the one containing the position.
	struct bz_active_output *output = mgmt->active_outputs->head->data;

	// Iterate over our list in reverse render order until we either overlap with a window or run out of items.
	struct bz_surface *surf; bz_list_foreach_rev(surf, output->current_space->activable_surfaces) {
		// We treat toplevels as "the root of all windows". Popups and subsurfaces are checked through them.
		if (surf->role != BZ_SURF_ROLE_XDG_TOPLEVEL) { continue; }

		// Check each surface belonging to this toplevel
		struct bz_surface *target = bz_window_check_surface_for_overlap(output, surf, position);
		if (target != nullptr) {
			return target;
		}
	}

	// Nothing found.
	return nullptr;
}


static void bz_window_track_activable_surface(struct bz_window_mgmt *mgmt, struct bz_surface *surface)
{
	// We only track popups and toplevels.
	if (surface->role != BZ_SURF_ROLE_XDG_POPUP && surface->role != BZ_SURF_ROLE_XDG_TOPLEVEL) {
		return;
	}

	// TODO: Support multiple outputs.
	struct bz_active_output *output = mgmt->active_outputs->head->data;

	// Move the new surface to the end of our active surface list
	const int move_result = bz_list_move_item_to_end(output->current_space->activable_surfaces, surface);
	if (move_result == -2) {
		// Surface wasn't in the list -- must've just been created. Append it to the list.
		const int append_status = bz_list_append(output->current_space->activable_surfaces, surface);
		if (append_status < 0) {
			bz_error(BZ_LOG_WINDOW_MGMT,
				"Failed appending the surface to our surface list. %d", append_status);
			return;
		}
	} else if (move_result < 0) {
		bz_error(BZ_LOG_WINDOW_MGMT,
			"Failed moving the surface to the end of our surface list. %d", move_result);
		return;
	}
}

static struct bz_surface *bz_window_check_surface_for_overlap(
	struct bz_active_output *output,
	struct bz_surface *surface,
	struct bz_position position
) {
	// First, check each popup.
	struct bz_xdg_popup *popup; bz_list_foreach_rev(popup, surface->popups) {
		// If the popup was *just* removed, we don't want to accidentally reconsider it here.
		if (!bz_list_contains(output->current_space->activable_surfaces, popup->wlsurface)) {
			continue;
		}

		struct bz_surface *overlap = bz_window_check_surface_for_overlap(output, popup->wlsurface, position);
		if (overlap != nullptr) {
			return overlap;
		}
	}

	// Then, check each item in the stack, which includes both the main surface and its subsurfaces
	struct bz_surface *stack_item; bz_list_foreach_rev(stack_item, surface->active_state->surface_stack) {
		if (stack_item == surface) {
			bool contains_cursor = bz_region_contain_point(
				&stack_item->renderable.render_bounds,
				stack_item->active_state->input_region,
				&position
			);
			if (contains_cursor) {
				return stack_item;
			}

		} else {
			struct bz_surface *overlap = bz_window_check_surface_for_overlap(output, stack_item, position);
			if (overlap != nullptr) {
				return overlap;
			}
		}
	}

	return nullptr;
}

static struct bz_surface *bz_window_get_parent_activable_surface(struct bz_surface *surface)
{
	if (surface == nullptr) return nullptr;
	if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL || surface->role == BZ_SURF_ROLE_XDG_POPUP) {
		return surface;
	}
	if (surface->role == BZ_SURF_ROLE_WL_SUBSURFACE) {
		return bz_window_get_parent_activable_surface(surface->subsurface->parent);
	}

	bz_warn(BZ_LOG_WINDOW_MGMT, "Unrecognized surface type when looking up parent activable surface.");
	return nullptr;
}


// =================================================================================================
//  Focus
// -------------------------------------------------------------------------------------------------

void bz_focus_clear_pointer_focus(struct bz_window_mgmt *mgmt)
{
	struct bz_surface *ptr_focus = mgmt->pointer_focus;
	if (ptr_focus != nullptr) {
		struct wl_client *orig_client = wl_resource_get_client(ptr_focus->resource);
		struct bz_client *orig_client_data = wl_client_get_user_data(orig_client);
		struct wl_display *display = orig_client_data->breezy->wayland.display;
		uint32_t serial = wl_display_next_serial(display);
		struct bz_wl_seat *seat; bz_list_foreach(seat, orig_client_data->seats) {
			struct wl_resource *pointer; bz_list_foreach(pointer, seat->pointers) {
				wl_pointer_send_leave(pointer, serial, ptr_focus->resource);
				if (wl_resource_get_version(pointer) >= WL_POINTER_FRAME_SINCE_VERSION) {
					wl_pointer_send_frame(pointer);
				}
			}
		}
		mgmt->pointer_focus = nullptr;
	}
}

void bz_focus_clear_keyboard_focus(struct bz_window_mgmt *mgmt)
{
	struct bz_surface *kb_focus = mgmt->keyboard_focus;
	if (kb_focus != nullptr) {
		struct wl_client *orig_client = wl_resource_get_client(kb_focus->resource);
		struct bz_client *orig_client_data = wl_client_get_user_data(orig_client);
		uint32_t serial = wl_display_next_serial(orig_client_data->breezy->wayland.display);
		struct bz_wl_seat *seat; bz_list_foreach(seat, orig_client_data->seats) {
			struct wl_resource *keyboard; bz_list_foreach(keyboard, seat->keyboards) {
				wl_keyboard_send_leave(keyboard, serial, kb_focus->resource);
			}
		}
		bz_focus_update_focus_for_full_tree(kb_focus, false);
		mgmt->keyboard_focus = nullptr;
	}
}

void bz_focus_set_pointer_focus(struct bz_window_mgmt *mgmt, struct bz_surface *surface)
{
	if (surface == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "New surface must be defined when setting pointer focus.");
		return;
	}
	if (mgmt->pointer_focus == surface) {
		return; // Nothing to do
	}

	// Iterate over each pointer resource of the new client, emitting "enter" events
	struct wl_client *new_client = wl_resource_get_client(surface->resource);
	struct bz_client *new_client_data = wl_client_get_user_data(new_client);
	wl_fixed_t x_pos = wl_fixed_from_int(mgmt->last_cursor_loc.x - surface->renderable.compositor_bounds.x);
	wl_fixed_t y_pos = wl_fixed_from_int(mgmt->last_cursor_loc.y - surface->renderable.compositor_bounds.y);
	uint32_t serial = wl_display_next_serial(new_client_data->breezy->wayland.display);
	new_client_data->last_enter_serial = serial;
	struct bz_wl_seat *seat; bz_list_foreach(seat, new_client_data->seats) {
		struct wl_resource *pointer; bz_list_foreach(pointer, seat->pointers) {
			wl_pointer_send_enter(pointer, serial, surface->resource, x_pos, y_pos);
			if (wl_resource_get_version(pointer) >= WL_POINTER_FRAME_SINCE_VERSION) {
				wl_pointer_send_frame(pointer);
			}
		}
	}

	mgmt->pointer_focus = surface;
}

void bz_focus_set_keyboard_focus(struct bz_window_mgmt *mgmt, struct bz_surface *surface)
{
	if (surface == nullptr) {
		bz_error(BZ_LOG_WINDOW_MGMT, "New surface must be defined when setting keyboard focus.");
		return;
	}
	if (surface->role != BZ_SURF_ROLE_XDG_TOPLEVEL && surface->role != BZ_SURF_ROLE_XDG_POPUP) {
		bz_error(BZ_LOG_WINDOW_MGMT, "Attempted to assign keyboard focus to a non-focus-assignable role.");
		return;
	}

	bz_window_track_activable_surface(mgmt, surface);

	if (mgmt->keyboard_focus == surface) {
		return; // Nothing to do
	}

	// Iterate over each keyboard resource of the new client, emitting "enter" events
	struct wl_client *new_client = wl_resource_get_client(surface->resource);
	struct bz_client *new_client_data = wl_client_get_user_data(new_client);
	struct wl_display *display = new_client_data->breezy->wayland.display;
	struct xkb_state *xkbstate = new_client_data->breezy->input.xkb_state;
	uint32_t enter_serial = wl_display_next_serial(display);
	uint32_t modifiers_serial = wl_display_next_serial(display);
	struct bz_wl_seat *seat; bz_list_foreach(seat, new_client_data->seats) {
		struct wl_resource *keyboard; bz_list_foreach(keyboard, seat->keyboards) {
			bz_keyboard_notify_enter(enter_serial, modifiers_serial, xkbstate, keyboard, surface->resource);
		}
	}
	mgmt->keyboard_focus = surface;
	bz_focus_update_focus_for_full_tree(surface, true);
}

void bz_focus_update_focus_for_full_tree(struct bz_surface *surface, bool is_focused)
{
	struct bz_surface *root_surf = bz_get_root_surface(surface);
	if (root_surf != nullptr) { // Should never be null.
		bz_focus_update_focus_for_children(root_surf, is_focused);
	}
}

void bz_focus_update_focus_for_children(struct bz_surface *surface, bool is_focused)
{
	// First, set the focus for each item in the surface stack.
	struct bz_surface *stack_item; bz_list_foreach(stack_item, surface->active_state->surface_stack) {
		if (stack_item == surface) {
			stack_item->appears_focused = is_focused;
		} else {
			bz_focus_update_focus_for_children(stack_item, is_focused);
		}
	}

	// Next, set the focus for each popup.
	struct bz_xdg_popup *popup; bz_list_foreach(popup, surface->popups) {
		bz_focus_update_focus_for_children(popup->wlsurface, is_focused);
	}
}

/**
 * Something caused the currently-focused window to no longer be visible - maybe it's on a different workspace, or maybe
 * it was just recently closed. This function will focus a new window that makes sense.
 */
static void bz_focus_auto_focus(struct bz_window_mgmt *mgmt)
{
	// First, try the window where our mouse cursor is (if applicable)
	struct bz_surface *new_focus = bz_window_get_surface_at_position(mgmt, mgmt->last_cursor_loc);
	new_focus = bz_window_get_parent_activable_surface(new_focus); // Ensure a toplevel or popup.

	// Found a surface! Update both our foci.
	if (new_focus != nullptr) {
		if (mgmt->pointer_focus != new_focus) {
			bz_focus_clear_pointer_focus(mgmt);
			bz_focus_set_pointer_focus(mgmt, new_focus);
		}
		if (mgmt->keyboard_focus != new_focus) {
			bz_focus_clear_keyboard_focus(mgmt);
			bz_focus_set_keyboard_focus(mgmt, new_focus);
		}
		return;
	}

	// If that fails, then let's just grab the last window in our list.
	// TODO: Support multiple outputs. Maybe grab the one that currently contains the cursor..?
	struct bz_active_output *output = mgmt->active_outputs->head->data;
	if (output->current_space->activable_surfaces->length > 0) {
		new_focus = output->current_space->activable_surfaces->tail->data;
		if (mgmt->keyboard_focus != new_focus) {
			bz_focus_clear_keyboard_focus(mgmt);
			bz_focus_set_keyboard_focus(mgmt, new_focus);
		}
	}
}


// =================================================================================================
//  Animation
// -------------------------------------------------------------------------------------------------

static void bz_anim_add_animation(
	struct bz_surface *surface,
	struct bz_animation *animation
) {
	bz_list_append(surface->transformations, animation);
	if (surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL) {
		bz_list_append(surface->xdgtoplevel->workspace->active_animations, animation);
	}
}

static void bz_anim_remove_animation_by_id(struct bz_surface *surface, int32_t id)
{
	if (
		surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL &&
		surface->xdgtoplevel != nullptr &&
		surface->xdgtoplevel->workspace != nullptr
	) {
		struct bz_animation *anim; bz_list_foreach(anim, surface->transformations) {
			if (anim->id == id) {
				bz_list_remove(surface->xdgtoplevel->workspace->active_animations, anim, nullptr);
			}
		}
	}
	bz_list_filter(surface->transformations, &id, bz_animation_id_differs, free);
}

static void bz_anim_zoom_surface(
	struct bz_surface *surface,
	int32_t animation_id,
	float start_scale,
	float end_scale,
	struct bz_position relative_to,
	uint64_t duration_ms,
	uint64_t delay_ms,
	float (*tween_fn)(float)
) {
	struct bz_animation *zoom = bz_create_animation(
		(struct bz_animation_values){
			.type = BZ_SCALE,
			.start_val.scale = { .multiplier = start_scale, .relative_to = relative_to },
			.end_val.scale   = { .multiplier = end_scale,   .relative_to = relative_to },
		},
		tween_fn,
		duration_ms / BZ_ANIM_SPEED
	);
	bz_animation_set_id(zoom, animation_id);
	bz_animation_set_delay(zoom, delay_ms / BZ_ANIM_SPEED);
	bz_anim_add_animation(surface, zoom);
}

static void bz_anim_fade_surface(
	struct bz_surface *surface,
	int32_t animation_id,
	float start_opacity,
	float end_opacity,
	uint64_t duration_ms,
	uint64_t delay_ms,
	float (*tween_fn)(float)
) {
	struct bz_animation *fade = bz_create_animation(
		(struct bz_animation_values){
			.type = BZ_OPACITY,
			.start_val = { .opacity = start_opacity },
			.end_val   = { .opacity = end_opacity },
		},
		tween_fn,
		duration_ms / BZ_ANIM_SPEED
	);
	bz_animation_set_id(fade, animation_id);
	bz_animation_set_delay(fade, delay_ms / BZ_ANIM_SPEED);
	bz_anim_add_animation(surface, fade);
}

static void bz_anim_reposition_surface(
	struct bz_surface *surface,
	int32_t animation_id,
	struct bz_rect start_bounds,
	struct bz_rect end_bounds,
	uint64_t duration_ms,
	uint64_t delay_ms,
	float (*tween_fn)(float)
) {
	struct bz_animation *reposition = bz_create_animation(
		(struct bz_animation_values){
			.type = BZ_BOUNDS,
			.start_val = { .bounds = start_bounds },
			.end_val   = { .bounds = end_bounds },
		},
		tween_fn,
		duration_ms / BZ_ANIM_SPEED
	);
	bz_animation_set_id(reposition, animation_id);
	bz_animation_set_delay(reposition, delay_ms / BZ_ANIM_SPEED);
	bz_anim_add_animation(surface, reposition);
}

static void bz_anim_zoom_workspace(
	struct bz_workspace *workspace,
	int32_t animation_id,
	float start_scale,
	float end_scale,
	uint64_t duration_ms,
	uint64_t delay_ms,
	float (*tween_fn)(float)
) {
	struct bz_rect screen_bounds = workspace->root->bounds;
	struct bz_position relative_to = {
		.x = screen_bounds.x + screen_bounds.w/2,
		.y = screen_bounds.y + screen_bounds.h/2,
	};

	struct bz_surface *surface; bz_list_foreach(surface, workspace->activable_surfaces) {
		bz_anim_zoom_surface(surface, animation_id, start_scale, end_scale, relative_to, duration_ms, delay_ms, tween_fn);
	}
}

static void bz_anim_fade_workspace(
	struct bz_workspace *workspace,
	int32_t animation_id,
	float start_opacity,
	float end_opacity,
	uint64_t duration_ms,
	uint64_t delay_ms,
	float (*tween_fn)(float)
) {
	struct bz_surface *surface; bz_list_foreach(surface, workspace->activable_surfaces) {
		bz_anim_fade_surface(surface, animation_id, start_opacity, end_opacity, duration_ms, delay_ms, tween_fn);
	}
}

void bz_anim_remove_completed_animations(struct bz_surface *surface)
{
	if (
		surface->role == BZ_SURF_ROLE_XDG_TOPLEVEL &&
		surface->xdgtoplevel != nullptr &&
		surface->xdgtoplevel->workspace != nullptr
	) {
		struct bz_animation *anim; bz_list_foreach(anim, surface->transformations) {
			if (!bz_is_animation_still_active(anim, nullptr)) {
				bz_list_remove(surface->xdgtoplevel->workspace->active_animations, anim, nullptr);
			}
		}
	}
	bz_list_filter(surface->transformations, nullptr, bz_is_animation_still_active, free);
}
