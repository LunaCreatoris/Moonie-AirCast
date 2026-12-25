/*
 * Moonie AirCast: a minimal dns_sd.h for UxPlay's lib/dnssd.c.
 *
 * UxPlay's lib/ publishes its services through the DNS-SD API (Apple's dns_sd.h, also offered by Avahi's compat
 * layer). Android has neither, so this header declares exactly the seven calls lib/dnssd.c makes, with the same
 * signatures and the same error values as Apple's header, and dns_sd_shim.c implements them over the platform's
 * ac_mdns_port (see aircast/dns_sd_shim.h for how the port is bound).
 *
 * Only lib/ and the shim include this header. Nothing else in AirCast should use the DNS-SD API.
 */
#ifndef AIRCAST_DNS_SD_H
#define AIRCAST_DNS_SD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The calling convention marker used by Apple's header; empty on every platform AirCast builds for. */
#ifndef DNSSD_STDCALL
#define DNSSD_STDCALL
#endif

typedef uint32_t DNSServiceFlags;
typedef int32_t DNSServiceErrorType;

/* A registered service. Opaque; released with DNSServiceRefDeallocate. */
typedef struct _DNSServiceRef_t *DNSServiceRef;

/*
 * A TXT record being built. Same size and alignment as Apple's: 16 bytes, pointer aligned. The shim keeps its
 * buffer pointer, length and capacity inside.
 */
typedef union _TXTRecordRef_t {
    char PrivateData[16];
    char *ForceNaturalAlignment;
} TXTRecordRef;

/* Error values, as in Apple's dns_sd.h. Only those the shim returns are listed. */
enum {
    kDNSServiceErr_NoError = 0,
    kDNSServiceErr_Unknown = -65537,
    kDNSServiceErr_NoMemory = -65539,
    kDNSServiceErr_BadParam = -65540,
    kDNSServiceErr_Unsupported = -65544,
    kDNSServiceErr_NotInitialized = -65545,
    kDNSServiceErr_Invalid = -65549,
    kDNSServiceErr_ServiceNotRunning = -65563
};

/*
 * Called with the outcome of a registration. The shim never calls it: the platform reports the outcome to the
 * engine through ac_mdns_result instead. Declared because DNSServiceRegister takes one.
 */
typedef void(DNSSD_STDCALL *DNSServiceRegisterReply)(DNSServiceRef sdRef, DNSServiceFlags flags,
                                                     DNSServiceErrorType errorCode, const char *name,
                                                     const char *regtype, const char *domain, void *context);

/*
 * Publishes a service through the bound ac_mdns_port. port is in network byte order, as in Apple's API; the
 * shim hands it to the platform in host order. flags, interfaceIndex and domain must be 0 / NULL (the platform
 * publishes on its own interface in the default domain); host must be NULL. callBack and context are ignored.
 * Returns kDNSServiceErr_ServiceNotRunning when no port is bound.
 */
DNSServiceErrorType DNSSD_STDCALL DNSServiceRegister(DNSServiceRef *sdRef, DNSServiceFlags flags,
                                                     uint32_t interfaceIndex, const char *name,
                                                     const char *regtype, const char *domain, const char *host,
                                                     uint16_t port, uint16_t txtLen, const void *txtRecord,
                                                     DNSServiceRegisterReply callBack, void *context);

/* Withdraws the service (ac_mdns_port.unregister) and frees sdRef. NULL is accepted. */
void DNSSD_STDCALL DNSServiceRefDeallocate(DNSServiceRef sdRef);

/*
 * Starts an empty TXT record. With buffer NULL the shim allocates and grows its own buffer; otherwise the record
 * is written into buffer, bufferLen bytes at most.
 */
void DNSSD_STDCALL TXTRecordCreate(TXTRecordRef *txtRecord, uint16_t bufferLen, void *buffer);

/* Frees the shim's own buffer, if any. */
void DNSSD_STDCALL TXTRecordDeallocate(TXTRecordRef *txtRecord);

/*
 * Sets key to value (valueSize bytes; value NULL means a key with no '='). A key already present is removed
 * first and the new entry goes at the end, as Apple's implementation does. The key is 1 or more printable ASCII
 * characters without '='; key, '=' and value together are at most 255 bytes.
 */
DNSServiceErrorType DNSSD_STDCALL TXTRecordSetValue(TXTRecordRef *txtRecord, const char *key, uint8_t valueSize,
                                                    const void *value);

/* Length in bytes of the record in DNS wire format. */
uint16_t DNSSD_STDCALL TXTRecordGetLength(const TXTRecordRef *txtRecord);

/* The record in DNS wire format (length-prefixed entries). Valid until the record changes or is freed. */
const void *DNSSD_STDCALL TXTRecordGetBytesPtr(const TXTRecordRef *txtRecord);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_DNS_SD_H */
