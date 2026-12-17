
#include "./breezy/bz_animation.h"

#include <stdlib.h>
#include <time.h>
#include <math.h>

#include "./breezy/bz_logger.h"


// =================================================================================================
//  Main API
// -------------------------------------------------------------------------------------------------

/** When 0, the start time is desynchronized. See "synchronize start" */
static uint64_t start_time_ms = 0;

bool bz_animation_id_differs(void *animation, void *id)
{
	struct bz_animation *anim = animation;
	int32_t *anim_id = id;
	return anim->id != *anim_id;
}

bool bz_is_animation_still_active(void *animation, void *)
{
	struct bz_animation *anim = animation;
	return anim->last_progress < 1.0f;
}

struct bz_animation *bz_create_animation(
	struct bz_animation_values values,
	float (*tween_fn)(float),
	uint64_t duration_ms
) {
	uint64_t start = start_time_ms;
	if (start == 0) {
		uint64_t current_time = bz_get_current_time_ms();
		if (current_time == 0) { return nullptr; }
		start = current_time;
	}

	struct bz_animation *retval = calloc(1, sizeof(*retval));
	if (retval == nullptr) {
		bz_error(BZ_LOG_ANIMATION, "Failed to allocate space for animation.");
		return nullptr;
	}
	retval->start_time = start;
	retval->duration_ms = duration_ms;
	retval->values = values;
	retval->tween_fn = tween_fn;
	return retval;
}

struct bz_animation_result bz_get_animation_frame(
	struct bz_animation *animation,
	/* Provide a value of 0 to use the current time. */
	uint64_t timestamp_ms
) {
	// Get the current time.
	if (timestamp_ms == 0) {
		timestamp_ms = bz_get_current_time_ms();
		if (timestamp_ms == 0) {
			return (struct bz_animation_result){ .type = BZ_NOOP };
		}
	}

	// If we haven't passed the delay yet, make this a no-op.
	uint64_t real_start = animation->start_time + animation->delay_ms;
	if (timestamp_ms < real_start) {
		return (struct bz_animation_result){ .type = BZ_NOOP };
	}

	// Determine our progress (0.0 -> 1.0)
	float progress = (timestamp_ms - real_start) * 1.0f / animation->duration_ms;
	progress = bz_clamp_f(progress, 0.0f, 1.0f);
	float multiplier = animation->tween_fn(progress);
	if (progress >= 1.0f && animation->on_complete != nullptr) {
		animation->on_complete(animation->user_data);
	}

	// If this animation comes after another one, drop the first frame so they don't stack.
	if (animation->delay_ms > 0 && animation->last_progress == 0.0f) {
		animation->last_progress = progress;
		return (struct bz_animation_result){ .type = BZ_NOOP };
	}
	animation->last_progress = progress;

	// Figure out what values to return
	switch (animation->values.type) {
	case BZ_BOUNDS:
		struct bz_rect *start_b = &animation->values.start_val.bounds;
		struct bz_rect *end_b = &animation->values.end_val.bounds;
		return (struct bz_animation_result){
			.type = BZ_BOUNDS,
			// This is the distance from the END point.
			.delta_bounds = (struct bz_rect){
				.x = (end_b->x - start_b->x) - multiplier*(end_b->x - start_b->x),
				.y = (end_b->y - start_b->y) - multiplier*(end_b->y - start_b->y),
				.w = (end_b->w - start_b->w) - multiplier*(end_b->w - start_b->w),
				.h = (end_b->h - start_b->h) - multiplier*(end_b->h - start_b->h),
			},
		};
	case BZ_SCALE:
		struct bz_animation_scale_value start_s = animation->values.start_val.scale;
		struct bz_animation_scale_value end_s = animation->values.end_val.scale;
		return (struct bz_animation_result){
			.type = BZ_SCALE,
			.scale = {
				.multiplier = bz_max_f(0.0f, start_s.multiplier + (end_s.multiplier - start_s.multiplier) * multiplier),
				.relative_to = {
					.x = start_s.relative_to.x + (end_s.relative_to.x - start_s.relative_to.x) * multiplier,
					.y = start_s.relative_to.y + (end_s.relative_to.y - start_s.relative_to.y) * multiplier,
				}
			},
		};
	case BZ_OPACITY:
		float start_o = animation->values.start_val.opacity;
		float end_o = animation->values.end_val.opacity;
		return (struct bz_animation_result){
			.type = BZ_OPACITY,
			.opacity = bz_clamp_f(start_o + (end_o - start_o) * multiplier, 0.0f, 1.0f),
		};
	default:
		bz_error(BZ_LOG_ANIMATION, "Unrecognized animation type: %d.", animation->values.type);
		return (struct bz_animation_result){ .type = BZ_NOOP };
	}
}

void bz_animation_set_id(struct bz_animation *animation, int32_t id)
{
	if (animation == nullptr) {
		bz_error(BZ_LOG_ANIMATION, "Failed to set id on animation: Provided animation was null.");
		return;
	}
	animation->id = id;
}

void bz_animation_on_complete(
	struct bz_animation *animation,
	void (*on_complete)(void *user_data),
	void *user_data
) {
	if (animation == nullptr) {
		bz_error(BZ_LOG_ANIMATION, "Failed to register 'onComplete' handler: Provided animation was null.");
		return;
	}
	animation->on_complete = on_complete;
	animation->user_data = user_data;
}

void bz_animation_set_delay(struct bz_animation *animation, uint64_t delay_ms)
{
	if (animation == nullptr) {
		bz_error(BZ_LOG_ANIMATION, "Failed to set delay to animation: Provided animation was null.");
		return;
	}
	if (animation->last_progress > 0.0f) {
		bz_warn(BZ_LOG_ANIMATION, "Delay added to animation after it has begun.");
	}
	animation->delay_ms = delay_ms;
}

void bz_animation_synchronize_start(uint64_t time_ms)
{
	if (time_ms != 0) {
		start_time_ms = time_ms;
		return;
	}

	uint64_t current_time = bz_get_current_time_ms();
	if (current_time == 0) { return; }
	start_time_ms = current_time;
}

void bz_animation_synchronize_end(void)
{
	start_time_ms = 0;
}

uint64_t bz_get_current_time_ms(void)
{
	struct timespec ts;
	if (timespec_get(&ts, TIME_UTC) == 0) {
		bz_error(BZ_LOG_ANIMATION, "Failed to get the current time.");
		return 0;
	}
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}


// =================================================================================================
//  Tween Functions -- Adapted from definitions found on: https://easings.net
// -------------------------------------------------------------------------------------------------

float bz_linear_tween(const float progress)
{
	return progress;
}

// -- Sine --
float bz_ease_in_sine_tween(float progress)
{
	return 1 - cos(progress * BZ_PI_2);
}
float bz_ease_out_sine_tween(float progress)
{
	return sin(progress * BZ_PI_2);
}
float bz_ease_inout_sine_tween(float progress)
{
	return -(cos(BZ_PI * progress) - 1) / 2;
}

// -- Quad --
float bz_ease_in_quad_tween(float progress)
{
	return progress * progress;
}
float bz_ease_out_quad_tween(float progress)
{
	return 1 - (1 - progress) * (1 - progress);
}
float bz_ease_inout_quad_tween(float progress)
{
	return (progress < 0.5f)
		? 2 * progress * progress
		: 1 - pow(-2 * progress + 2, 2) / 2;
}

// -- Cubic --
float bz_ease_in_cubic_tween(float progress)
{
	return progress * progress * progress;
}
float bz_ease_out_cubic_tween(float progress)
{
	return 1 - pow(1 - progress, 3);
}
float bz_ease_inout_cubic_tween(float progress)
{
	return (progress < 0.5f)
		? 4 * progress * progress * progress
		: 1 - pow(-2 * progress + 2, 3) / 2;
}

// -- Quart --
float bz_ease_in_quart_tween(float progress)
{
	return progress * progress * progress * progress;
}
float bz_ease_out_quart_tween(float progress)
{
	return 1 - pow(1 - progress, 4);
}
float bz_ease_inout_quart_tween(float progress)
{
	return (progress < 0.5f)
		? 8 * progress * progress * progress * progress
		: 1 - pow(-2 * progress + 2, 4) / 2;
}

// -- Quint --
float bz_ease_in_quint_tween(float progress)
{
	return progress * progress * progress * progress * progress;
}
float bz_ease_out_quint_tween(float progress)
{
	return 1 - pow(1 - progress, 5);
}
float bz_ease_inout_quint_tween(float progress)
{
	return (progress < 0.5f)
		? 16 * progress * progress * progress * progress * progress
		: 1 - pow(-2 * progress + 2, 5) / 2;
}

// -- Expo --
float bz_ease_in_expo_tween(float progress)
{
	return (progress == 0.0f) ? 0.0f : pow(2, 10 * progress - 10);
}
float bz_ease_out_expo_tween(float progress)
{
	return (progress == 1.0f) ? 1.0f : 1.0f - pow(2, -10 * progress);
}
float bz_ease_inout_expo_tween(float progress)
{
	return progress == 0.0f ? 0.0f
		: progress == 1.0f ? 1.0f
		: progress < 0.5f ? pow(2, 20 * progress - 10) / 2
		: (2 - pow(2, -20 * progress + 10)) / 2;
}

// -- Circle --
float bz_ease_in_circle_tween(float progress)
{
	return 1 - sqrt(1 - pow(progress, 2));
}
float bz_ease_out_circle_tween(float progress)
{
	return sqrt(1 - pow(progress - 1, 2));
}
float bz_ease_inout_circle_tween(float progress)
{
	return progress < 0.5f
		? (1 - sqrt(1 - pow(2 * progress, 2))) / 2
		: (sqrt(1 - pow(-2 * progress + 2, 2)) + 1) / 2;
}

// -- Back --
static constexpr float c1 = 1.70158f;
static constexpr float c2 = c1 * 1.525f;
static constexpr float c3 = 2.70158f;
float bz_ease_in_back_tween(float progress)
{
	return c3 * progress * progress * progress - c1 * progress * progress;
}
float bz_ease_out_back_tween(float progress)
{
	return 1 + c3 * pow(progress - 1, 3) + c1 * pow(progress - 1, 2);
}
float bz_ease_inout_back_tween(float progress)
{
	return progress < 0.5f
		? (pow(2 * progress, 2) * ((c2 + 1) * 2 * progress - c2)) / 2
		: (pow(2 * progress - 2, 2) * ((c2 + 1) * (progress * 2 - 2) + c2) + 2) / 2;
}

// -- Elastic --
static constexpr double c4 = 2.0 * BZ_PI / 3.0;
static constexpr double c5 = 2.0 * BZ_PI / 4.5;
float bz_ease_in_elastic_tween(float progress)
{
	if (progress == 0.0f) { return 0.0f; }
	if (progress == 1.0f) { return 1.0f; }
	return -pow(2, 10 * progress - 10) * sin((progress * 10 - 10.75) * c4);
}
float bz_ease_out_elastic_tween(float progress)
{
	if (progress == 0.0f) { return 0.0f; }
	if (progress == 1.0f) { return 1.0f; }
	return pow(2, -10 * progress) * sin((progress * 10 - 0.75f) * c4) + 1;
}
float bz_ease_inout_elastic_tween(float progress)
{
	if (progress == 0.0f) { return 0.0f; }
	if (progress == 1.0f) { return 1.0f; }
	if (progress < 0.5f) {
		return -(pow(2, 20 * progress - 10) * sin((20 * progress - 11.125) * c5)) / 2;
	}
	return (pow(2, -20 * progress + 10) * sin((20 * progress - 11.125) * c5)) / 2 + 1;
}

// -- Bounce --
static constexpr float c6 = 7.5625f;
static constexpr float c7 = 2.75f;
float bz_ease_in_bounce_tween(float progress)
{
	return 1 - bz_ease_out_bounce_tween(1 - progress);
}
float bz_ease_out_bounce_tween(float progress)
{
	if (progress < 1.0f / c7) {
		return c6 * progress * progress;
	}
	if (progress < 2.0f / c7) {
		progress -= 1.5f / c7;
		return c6 * progress * progress + 0.75f;
	}
	if (progress < 2.5f / c7) {
		progress -= 2.25f / c7;
		return c6 * progress * progress + 0.9375f;
	}
	progress -= 2.625f / c7;
	return c6 * progress * progress + 0.984375f;
}
float bz_ease_inout_bounce_tween(float progress)
{
	return progress < 0.5f
		? (1 - bz_ease_out_bounce_tween(1 - 2 * progress)) / 2
		: (1 + bz_ease_out_bounce_tween(2 * progress - 1)) / 2;
}
