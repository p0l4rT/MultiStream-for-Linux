#include <obs-module.h>
#include <obs-frontend-api.h>
#include <curl/curl.h>

#include "ui/multistream-dock.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-multistream", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "MultiStream for Linux: transmite a varias plataformas (incluido "
	       "TikTok) con un solo encode, canvas horizontal/vertical (Aitum).";
}

MODULE_EXPORT const char *obs_module_name(void)
{
	return "MultiStream for Linux";
}

static void on_frontend_event(enum obs_frontend_event event, void *)
{
	if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
		// Register the dock once the main window and other plugins
		// (Aitum Vertical) have finished loading.
		ms::MultiStreamDock::register_dock();
	} else if (event == OBS_FRONTEND_EVENT_EXIT) {
		ms::MultiStreamDock::unregister_dock();
	}
}

bool obs_module_load(void)
{
	curl_global_init(CURL_GLOBAL_DEFAULT);
	obs_frontend_add_event_callback(on_frontend_event, nullptr);
	blog(LOG_INFO, "[multistream] loaded v%s", "0.1.0");
	return true;
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(on_frontend_event, nullptr);
	curl_global_cleanup();
}
