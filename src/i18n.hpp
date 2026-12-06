#pragma once

#include <obs-module.h>
#include <QString>

namespace ms {

// Translate a locale key to the current OBS language (en-US / es-ES / ...),
// as a QString. The raw const char* is available via obs_module_text(key).
inline QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

} // namespace ms
