#pragma once

#include <cstdint>

namespace oos {

// Transitions are composited by the plugin when the slide changes; the
// document itself is never touched.
enum class TransitionType { Cut, Fade, FadeToBlack };

TransitionType transition_from_string(const char *s);
const char *transition_to_string(TransitionType t);

struct TransitionSpec {
	TransitionType type = TransitionType::Fade;
	uint32_t duration_ms = 500;
};

struct TransitionFrame {
	bool active = false;         // false: draw only the current page
	bool black_backdrop = false; // fill the canvas black first
	float prev_opacity = 0.0f;   // 0 = don't draw the previous page
	float cur_opacity = 1.0f;
};

class TransitionState {
public:
	void start(const TransitionSpec &spec);
	void stop() { active_ = false; }
	void tick(float seconds);
	bool active() const { return active_; }
	TransitionFrame frame() const;

private:
	TransitionSpec spec_;
	float elapsed_ = 0.0f;
	bool active_ = false;
};

} // namespace oos
