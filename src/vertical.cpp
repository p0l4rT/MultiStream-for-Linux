#include "vertical.hpp"

#include <obs-frontend-api.h>
#include <cstring>

namespace ms {

// Names Aitum's vertical canvas may use across versions.
static bool looks_vertical(const char *name)
{
	if (!name)
		return false;
	// Primary name used by Aitum Vertical 1.6.x.
	if (strcmp(name, "Aitum Vertical") == 0)
		return true;
	// Be lenient: anything the user named with "vertical" in it.
	for (const char *p = name; *p; ++p) {
		if ((p[0] == 'v' || p[0] == 'V') &&
		    (strncasecmp(p, "vertical", 8) == 0))
			return true;
	}
	return false;
}

// Return a referenced canvas (caller releases) that best matches "vertical",
// preferring a portrait aspect ratio when multiple canvases exist.
static obs_canvas_t *find_vertical_canvas()
{
	struct obs_frontend_canvas_list list = {};
	obs_frontend_get_canvases(&list);

	obs_canvas_t *best = nullptr;
	for (size_t i = 0; i < list.canvases.num; i++) {
		obs_canvas_t *c = list.canvases.array[i];
		const char *n = obs_canvas_get_name(c);
		struct obs_video_info ovi = {};
		bool portrait = obs_canvas_get_video_info(c, &ovi) &&
				ovi.base_height > ovi.base_width;
		if (looks_vertical(n) || portrait) {
			best = obs_canvas_get_ref(c);
			if (looks_vertical(n))
				break; // name match wins
		}
	}
	obs_frontend_canvas_list_free(&list);
	return best;
}

bool VerticalCanvas::available()
{
	obs_canvas_t *c = find_vertical_canvas();
	if (c) {
		obs_canvas_release(c);
		return true;
	}
	return false;
}

std::string VerticalCanvas::name()
{
	obs_canvas_t *c = find_vertical_canvas();
	std::string n = c ? obs_canvas_get_name(c) : "";
	if (c)
		obs_canvas_release(c);
	return n;
}

video_t *VerticalCanvas::video(obs_canvas_t **out_canvas)
{
	obs_canvas_t *c = find_vertical_canvas();
	if (!c) {
		if (out_canvas)
			*out_canvas = nullptr;
		return nullptr;
	}
	video_t *v = obs_canvas_get_video(c);
	if (out_canvas)
		*out_canvas = c; // transfer the ref to the caller
	else
		obs_canvas_release(c);
	return v;
}

bool VerticalCanvas::dimensions(uint32_t &cx, uint32_t &cy)
{
	obs_canvas_t *c = find_vertical_canvas();
	if (!c)
		return false;
	struct obs_video_info ovi = {};
	bool ok = obs_canvas_get_video_info(c, &ovi);
	if (ok) {
		cx = ovi.base_width;
		cy = ovi.base_height;
	}
	obs_canvas_release(c);
	return ok;
}

} // namespace ms
