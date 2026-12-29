#include "portal_guard.h"

namespace tcgd {

PortalAccess portalAccess(const PortalPeer& p, const std::string& path) {
  // Both ends must be the hotspot's: a host on the home network can address a
  // packet to our hotspot address as well.
  if (p.hotspot == 0 || p.netmask == 0 || p.local != p.hotspot || p.remote == 0 ||
      (p.remote & p.netmask) != (p.hotspot & p.netmask))
    return PortalAccess::Refuse;
  for (const char* ok : {"/", "/wifi", "/wifisave", "/info", "/exit"})
    if (path == ok) return PortalAccess::Allow;
  return PortalAccess::Redirect;
}

}  // namespace tcgd
