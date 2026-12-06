#pragma once

#include "tiktok-api.hpp"

#include <string>
#include <vector>

namespace ms::tiktok {

// Import the user's existing TikTok session from a real browser they are logged
// into. This is legitimate: TikTok's own JS performed the login (and all its
// anti-bot signing) in the browser; we only reuse the resulting session. Works
// identically on Wayland and X11.
//
// Firefox stores cookie values in plaintext (easy, reliable). Chromium-family
// browsers encrypt them; the "basic" (v10) store is decryptable, the keyring
// (v11) store is not reachable from inside the OBS Flatpak sandbox.
//
// On success returns the TikTok cookies and sets browser_out to the browser it
// read from. On failure returns empty and sets err.
std::vector<Cookie> import_browser_session(std::string &browser_out,
					   std::string &err);

// Open the TikTok login page in the user's default browser so they can sign in,
// after which import_browser_session() can pick up the session.
void open_tiktok_login();

} // namespace ms::tiktok
