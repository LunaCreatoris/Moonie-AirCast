/*
 * Moonie AirCast: binds the dns_sd shim to the platform's mDNS advertiser.
 *
 * UxPlay's lib/dnssd.c calls the global DNS-SD API (dns_sd.h), which carries no context pointer. The shim
 * therefore forwards every registration to one process-wide ac_mdns_port, bound here by the engine before it
 * asks lib/ to register its services. One engine per process publishes at a time.
 *
 * Each DNSServiceRegister call gets a fresh token (1, 2, 3, ... never 0, never reused while the process lives)
 * that is passed to register_service and later to unregister. The engine binds a port of its own that wraps the
 * platform's, so that it can map the token to the service when the platform calls ac_mdns_result.
 */
#ifndef AIRCAST_DNS_SD_SHIM_H
#define AIRCAST_DNS_SD_SHIM_H

#include "aircast/aircast.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Binds port as the advertiser for every later DNSServiceRegister call; NULL unbinds. The port must stay valid
 * until it is unbound and every service registered through it is deallocated: a service is always withdrawn
 * through the port it was registered with. Returns AC_ERR_INVALID when port is not NULL and lacks
 * register_service or unregister, or its size is too small. Thread safe.
 */
int ac_dns_sd_bind(const ac_mdns_port *port);

/* The token of the most recent successful DNSServiceRegister call, 0 before the first. For tests and logs. */
uint32_t ac_dns_sd_last_token(void);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_DNS_SD_SHIM_H */
