#pragma once

#include <obs.h>
#include <string>

namespace ms {

// Aitum Vertical registers a native OBS canvas named "Aitum Vertical".
// This helper finds it (if the plugin is installed) and exposes its video_t.
struct VerticalCanvas {
	// True when Aitum Vertical (or any secondary vertical canvas) is present.
	static bool available();

	// Human name of the detected vertical canvas, or "" if none.
	static std::string name();

	// video_t* of the vertical canvas, or nullptr. Caller does NOT own it;
	// it is tied to the canvas lifetime managed by the Vertical plugin.
	// Returns a *referenced* canvas via out_canvas that the caller must
	// release with obs_canvas_release when done querying.
	static video_t *video(obs_canvas_t **out_canvas);

	// Convenience: base (canvas) dimensions of the vertical canvas.
	static bool dimensions(uint32_t &cx, uint32_t &cy);
};

} // namespace ms
