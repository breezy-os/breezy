#ifndef BZ_WINDOW_MANAGEMENT_H
#define BZ_WINDOW_MANAGEMENT_H
// #################################################################################################

#include <xkbcommon/xkbcommon.h>

#include "breezy/bz_animation.h"
#include "breezy/bz_wl_display.h"
#include "breezy/bz_breezy.h"


// -- Initialization / Teardown --

int bz_mgmt_initialize(struct bz_breezy *breezy);
void bz_mgmt_cleanup(struct bz_window_mgmt *mgmt);


// -- Workspaces --

struct bz_workspace {
	struct bz_active_output *output;
	struct bz_section *root;
	struct bz_list *active_animations;
	/**
	 * These are keyboard-focusable surfaces, and include xdg_toplevel, xdg_popup, and sometimes
	 * wlr_layer_surfaces. The final item in the list has "keyboard focus". Mostly intended for
	 * returning focus to the previously-focused window on request or when the current one closes.
	 */
	struct bz_list *activable_surfaces; // Each item is of type "struct bz_surface *"
};

void bz_ws_switch_workspace(struct bz_breezy *breezy, enum bz_in_out direction);
void bz_ws_reorder_workspace(struct bz_breezy *breezy, enum bz_in_out direction);
void bz_ws_move_window_to_workspace(struct bz_breezy *breezy, enum bz_in_out direction);


// -- Tiling --

enum bz_section_type {
	BZ_SECTION_UNINITIALIZED,
	BZ_SECTION_WINDOW,
	BZ_SECTION_SPLIT,
	BZ_SECTION_DIVIDER,
};

enum bz_split_direction {
	BZ_SPLIT_DIR_COLUMN, // Vertical stack of items
	BZ_SPLIT_DIR_ROW,    // Horizontal line of items
};

enum bz_divider_direction {
	BZ_DIVIDER_HORIZONTAL, // For columnar splits
	BZ_DIVIDER_VERTICAL,   // For row-wise splits
};

struct bz_section {
	struct bz_split *parent; // Null for root section
	struct bz_rect bounds;
	enum bz_section_type type;
	union {
		struct bz_split *split;
		struct bz_surface *window;
		struct bz_divider *divider;
	};
};

struct bz_split {
	struct bz_section *section;
	enum bz_split_direction direction;
	struct bz_list *sections; // List of "struct bz_section *". Should be at least 2 items.
};

struct bz_divider {
	struct bz_section *section;
	enum bz_divider_direction direction;

	struct bz_section *section_before; // Nullable for screen edges
	struct bz_section *section_after;  // Nullable for screen edges
};

void bz_tile_free_section(struct bz_section *section, bool free_recursively);
struct bz_section *bz_tile_get_active_section(struct bz_window_mgmt *mgmt);
struct bz_section *bz_tile_get_leaf_at_coordinates(struct bz_section *root, struct bz_position coords);
void bz_tile_move_active_section(struct bz_breezy *breezy, enum bz_direction direction);
void bz_tile_focus_relative_section(struct bz_breezy *breezy, enum bz_direction direction);
void bz_tile_drag_divider(struct bz_user_config *config, struct bz_divider *divider, double distance);
void bz_tile_center_cursor_on_active_section(struct bz_breezy *breezy);


// -- Windows --

void bz_window_place_window(struct bz_window_mgmt *mgmt, struct bz_surface *surface);
void bz_window_display_window(struct bz_breezy *breezy, struct bz_surface *surface);
int bz_window_close(struct bz_surface *surface);
void bz_window_untrack_surface_on_destroy(struct bz_surface *surface_data);
struct bz_surface *bz_window_get_surface_at_position(struct bz_window_mgmt *mgmt, struct bz_position position);


// -- Focus --

void bz_focus_clear_pointer_focus(struct bz_window_mgmt *mgmt);
void bz_focus_clear_keyboard_focus(struct bz_window_mgmt *mgmt);
void bz_focus_set_pointer_focus(struct bz_window_mgmt *mgmt, struct bz_surface *surface);
void bz_focus_set_keyboard_focus(struct bz_window_mgmt *mgmt, struct bz_surface *surface);


// -- Animation --

void bz_anim_remove_completed_animations(struct bz_surface *surface);

// Animation IDs
constexpr int32_t BZ_ANIM_SWITCH_WS = 1;
constexpr int32_t BZ_ANIM_REORDER_WS = 2;
constexpr int32_t BZ_ANIM_MOVE_WINDOW_WS = 3;


// =================================================================================================
// - OLD THINGS ------------------------------------------------------------------------------------
// =================================================================================================
// TODO-dl14: Delete

// -- Structure / Layout --

// // Core Operations
//// struct bz_position bz_mgmt_get_coords_relative_to_active_window(struct bz_breezy *breezy, enum bz_direction direction);
//// struct bz_section *bz_mgmt_get_leaf_at_coordinates(struct bz_section *root, struct bz_position coords);
//// struct bz_section *bz_mgmt_get_nearest_window(struct bz_section *section, struct bz_position coords);
//// struct bz_section *bz_mgmt_get_prior_section_in_split(struct bz_split *split, struct bz_position coords);
//// struct bz_section *bz_mgmt_create_new_window_section(struct bz_rect bounds, struct bz_surface *surface);
//// int bz_mgmt_convert_root_into_child_of_new_split(struct bz_window_mgmt *mgmt);
//// void bz_mgmt_convert_window_to_split(struct bz_user_config *config, struct bz_section *section);
//// void bz_mgmt_free_section(struct bz_section *section, bool free_recursively);
// void bz_mgmt_drag_divider(struct bz_user_config *config, struct bz_divider *divider, double distance);
//// void bz_mgmt_redistribute_section(struct bz_user_config *config, struct bz_section *section, struct bz_rect bounds);
//// void bz_mgmt_link_to_parent_split(struct bz_split *parent_split, struct bz_section *child_section, struct bz_section *after_section);
//// void bz_mgmt_unlink_from_parent_split(struct bz_section *child_section);
//// void bz_mgmt_collapse_split(struct bz_user_config *config, struct bz_split *split);
//// void bz_mgmt_flatten_similar_nested_splits(struct bz_split *parent);
//
// // Compound Operations
//// struct bz_section *bz_mgmt_create_window_after_section(struct bz_user_config *config, struct bz_section *target_section, struct bz_surface *surface, struct bz_section *after_section);
//// void bz_mgmt_add_section_to_section(struct bz_user_config *config, struct bz_section *target_section, struct bz_section *new_section, struct bz_section *after_section);
//// void bz_mgmt_remove_section_from_split(struct bz_user_config *config, struct bz_section *to_remove);
//// void bz_mgmt_move_section(struct bz_user_config *config, struct bz_section *destination_parent, struct bz_section *section, struct bz_section *after_section);
//// void bz_mgmt_delete_section(struct bz_breezy *breezy, struct bz_section *section);
//// void bz_mgmt_move_section_across_workspaces(struct bz_user_config *config, struct bz_workspace *source_ws, struct bz_section *source_section, struct bz_workspace *target_ws, struct bz_section *after_section);

// #################################################################################################
#endif
