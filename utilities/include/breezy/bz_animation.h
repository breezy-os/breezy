#ifndef BZ_ANIMATION_H
#define BZ_ANIMATION_H
// #################################################################################################

#include <stdint.h>

#include "bz_math.h"

#define BZ_ANIM_SPEED 1.0f
// #define BZ_ANIM_SPEED 0.2f
// #define BZ_ANIM_SPEED 0.1f

enum bz_animation_type { BZ_BOUNDS, BZ_SCALE, BZ_OPACITY, BZ_NOOP };

struct bz_animation_scale_value {
	float multiplier;
	struct bz_position relative_to;
};

struct bz_animation_values {
	enum bz_animation_type type;
	union {
		struct bz_rect bounds;
		struct bz_animation_scale_value scale;
		float opacity;
	} start_val;
	union {
		struct bz_rect bounds;
		struct bz_animation_scale_value scale;
		float opacity;
	} end_val;
};

struct bz_animation_result {
	enum bz_animation_type type;
	union {
		struct bz_rect delta_bounds; // distance from the ENDING values
		struct bz_animation_scale_value scale;
		float opacity;
	};
};

struct bz_animation {
	int32_t id; // Defaulted to 0
	uint64_t start_time;
	uint64_t duration_ms; // Duration does NOT include the delay
	uint64_t delay_ms;
	struct bz_animation_values values;
	float (*tween_fn)(float);
	float last_progress;

	void *user_data;
	void (*on_complete)(void *user_data);
};

bool bz_animation_id_differs(void *animation, void *id);
bool bz_is_animation_still_active(void *animation, void *);
struct bz_animation *bz_create_animation(struct bz_animation_values values, float (*tween_fn)(float), uint64_t duration_ms);
struct bz_animation_result bz_get_animation_frame(struct bz_animation *animation, uint64_t timestamp_ms);
void bz_animation_set_id(struct bz_animation *animation, int32_t id);
void bz_animation_on_complete(struct bz_animation *animation, void (*on_complete)(void *user_data), void *user_data);
void bz_animation_set_delay(struct bz_animation *animation, uint64_t delay_ms);

void bz_animation_synchronize_start(uint64_t time_ms);
void bz_animation_synchronize_end(void);

uint64_t bz_get_current_time_ms(void);

// -- Tween Functions --
// Adapted from definitions found on: https://easings.net
float bz_linear_tween(float progress);
// Sine
float bz_ease_in_sine_tween(float progress);
float bz_ease_out_sine_tween(float progress);
float bz_ease_inout_sine_tween(float progress);
// Quad
float bz_ease_in_quad_tween(float progress);
float bz_ease_out_quad_tween(float progress);
float bz_ease_inout_quad_tween(float progress);
// Cubic
float bz_ease_in_cubic_tween(float progress);
float bz_ease_out_cubic_tween(float progress);
float bz_ease_inout_cubic_tween(float progress);
// Quart
float bz_ease_in_quart_tween(float progress);
float bz_ease_out_quart_tween(float progress);
float bz_ease_inout_quart_tween(float progress);
// Quint
float bz_ease_in_quint_tween(float progress);
float bz_ease_out_quint_tween(float progress);
float bz_ease_inout_quint_tween(float progress);
// Expo
float bz_ease_in_expo_tween(float progress);
float bz_ease_out_expo_tween(float progress);
float bz_ease_inout_expo_tween(float progress);
// Circle
float bz_ease_in_circle_tween(float progress);
float bz_ease_out_circle_tween(float progress);
float bz_ease_inout_circle_tween(float progress);
// Back
float bz_ease_in_back_tween(float progress);
float bz_ease_out_back_tween(float progress);
float bz_ease_inout_back_tween(float progress);
// Elastic
float bz_ease_in_elastic_tween(float progress);
float bz_ease_out_elastic_tween(float progress);
float bz_ease_inout_elastic_tween(float progress);
// Bounce
float bz_ease_in_bounce_tween(float progress);
float bz_ease_out_bounce_tween(float progress);
float bz_ease_inout_bounce_tween(float progress);

// #################################################################################################
#endif
