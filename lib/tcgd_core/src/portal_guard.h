// Which requests the setup portal's web server answers. WiFiManager always
// registers firmware upload, erase and restart pages without a password, and
// with Wi-Fi connected the server could be reached from the home network too.
// So: only from the setup hotspot, and only the pages the setup form needs.
#pragma once
#include <stdint.h>

#include <string>

namespace tcgd {

enum class PortalAccess {
  Allow,     // WiFiManager's own page
  Redirect,  // anything else from the hotspot: to the setup page (this is also what opens the captive portal)
  Refuse,    // not from the hotspot
};

// IPv4 addresses, all in the same byte order; 0 = unknown, or not IPv4.
struct PortalPeer {
  uint32_t local = 0;    // our end of the connection
  uint32_t remote = 0;   // the client
  uint32_t hotspot = 0;  // our address on the hotspot
  uint32_t netmask = 0;  // the hotspot's
};

// `path` as the server matches it: no query string, not percent-decoded.
PortalAccess portalAccess(const PortalPeer& peer, const std::string& path);

}  // namespace tcgd
