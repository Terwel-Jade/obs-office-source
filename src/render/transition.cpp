#include "render/transition.hpp"

#include <algorithm>
#include <cstring>

namespace oos {

TransitionType transition_from_string(const char *s)
{
	if (s && strcmp(s, "cut") == 0)
		return TransitionType::Cut;
	if (s && strcmp(s, "fade_to_black") == 0)
		return TransitionType::FadeToBlack;
	return TransitionType::Fade;
}

const char *transition_to_string(TransitionType t)
{
	switch (t) {
	case TransitionType::Cut:
		return "cut";
	case TransitionType::FadeToBlack:
		return "fade_to_black";
	default:
		return "fade";
	}
}

void TransitionState::start(const TransitionSpec &spec)
{
	spec_ = spec;
	elapsed_ = 0.0f;
	active_ = spec.type != TransitionType::Cut && spec.duration_ms > 0;
}

void TransitionState::tick(float seconds)
{
	if (!active_)
		return;
	elapsed_ += seconds;
	if (elapsed_ * 1000.0f >= (float)spec_.duration_ms)
		active_ = false;
}

TransitionFrame TransitionState::frame() const
{
	TransitionFrame f;
	if (!active_)
		return f;

	const float t = std::clamp(elapsed_ * 1000.0f / (float)spec_.duration_ms, 0.0f, 1.0f);
	f.active = true;

	if (spec_.type == TransitionType::Fade) {
		// Previous page opaque underneath, current fades in on top:
		// result = cur * t + prev * (1 - t).
		f.prev_opacity = 1.0f;
		f.cur_opacity = t;
	} else { // FadeToBlack: out to black over the first half, in over the second
		f.black_backdrop = true;
		if (t < 0.5f) {
			f.prev_opacity = 1.0f - t * 2.0f;
			f.cur_opacity = 0.0f;
		} else {
			f.prev_opacity = 0.0f;
			f.cur_opacity = (t - 0.5f) * 2.0f;
		}
	}
	return f;
}

} // namespace oos
