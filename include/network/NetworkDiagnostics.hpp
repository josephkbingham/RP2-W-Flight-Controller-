#ifndef GASB_NETWORK_NETWORK_DIAGNOSTICS_HPP
#define GASB_NETWORK_NETWORK_DIAGNOSTICS_HPP

namespace gasb::network {

/* Read-only bench evidence for the AP ingress path: chip-level association
 * list, AP netif state, and per-layer lwIP counters. Safe from the CLI task;
 * requires the Wi-Fi stack to be active. */
void PrintDiagnostics(bool wifi_active) noexcept;

}  // namespace gasb::network

#endif
