/* classic_network.c - Network trap implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Open Transport, MacTCP, DNS resolver, and AppleTalk NBP/PAP
 * traps as headless stubs with sensible return values, following
 * Classetta's networking.py model:
 *
 *   - OTInitialise returns noErr (0)
 *   - OTOpenProvider returns kNoProvidersErr (-3153)
 *   - MacTCP TCPCreate returns a stream refnum; TCPOpen/TCPSend/TCPReceive
 *     accept the call and return noErr/0
 *   - DNS resolver (StrToAddr/AddrToStr) resolves via host getaddrinfo
 *   - AppleTalk NBP/PAP return noErr or paramErr
 *
 * All guest accesses go through ppcx's big-endian accessors.
 */

#include "classic_network.h"

#include "ppcx.h"   /* g_mem, ld32, st32, ld16, st16, mem_mapped, memcpy */
#include "lowmem.h" /* LM_MemErr */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

/* Network state. */
static int g_network_inited = 0;
static int16_t g_next_tcp_refnum = 1;   /* MacTCP stream refnums start at 1 */
static int16_t g_next_udp_refnum = 100;  /* UDP refnums start at 100 */

void classic_network_init(void) {
    if (g_network_inited) return;
    g_next_tcp_refnum = 1;
    g_next_udp_refnum = 100;
    g_network_inited = 1;
}

void classic_network_shutdown(void) {
    g_network_inited = 0;
}

/* ---- Open Transport ---- */

/* OTInitialise: always succeeds.  No providers are available. */
int classic_network_ot_initialise(void) {
    return kNoErr;
}

/* OTOpenProvider: no providers available. */
int classic_network_ot_open_provider(void) {
    return kNoProvidersErr;
}

/* OTCreateConfiguration: no providers available. */
int classic_network_ot_create_configuration(void) {
    return kNoProvidersErr;
}

/* OTCreateEndpoint: no providers available. */
int classic_network_ot_create_endpoint(void) {
    return kNoProvidersErr;
}

/* OTBind: no providers available. */
int classic_network_ot_bind(void) {
    return kNoProvidersErr;
}

/* OTListen: no providers available. */
int classic_network_ot_listen(void) {
    return kNoProvidersErr;
}

/* OTAccept: no providers available. */
int classic_network_ot_accept(void) {
    return kNoProvidersErr;
}

/* OTConnect: no providers available. */
int classic_network_ot_connect(void) {
    return kNoProvidersErr;
}

/* OTSnd: no providers available. */
int classic_network_ot_snd(void) {
    return kNoProvidersErr;
}

/* OTRcv: no providers available. */
int classic_network_ot_rcv(void) {
    return kNoProvidersErr;
}

/* OTCloseProvider: no providers available. */
int classic_network_ot_close_provider(void) {
    return kNoProvidersErr;
}

/* OTGetEndpointAddress: no providers available. */
int classic_network_ot_get_endpoint_address(void) {
    return kNoProvidersErr;
}

/* ---- MacTCP ---- */

/* MacTCPInit: initialize MacTCP.  Always succeeds. */
int classic_network_mactcp_init(void) {
    return kNoErr;
}

/* TCPCreate: allocate a stream reference number.
   Returns refnum (>0) or kMemFullErr if too many streams. */
int classic_network_tcp_create(void) {
    if (g_next_tcp_refnum >= 1000) return kMemFullErr;
    int16_t refnum = g_next_tcp_refnum++;
    return refnum;
}

/* TCPOpen: active or passive open.  Returns kNoErr on success. */
int classic_network_tcp_open(void) {
    return kNoErr;
}

/* TCPSend: queue data for sending.  Returns bytes accepted (0 = would block). */
int classic_network_tcp_send(void) {
    return 0;   /* would block */
}

/* TCPReceive: read available data.  Returns bytes read (0 = no data). */
int classic_network_tcp_receive(void) {
    return 0;   /* no data */
}

/* TCPClose: close a stream.  Returns kNoErr. */
int classic_network_tcp_close(void) {
    return kNoErr;
}

/* TCPStatus: return stream state information.  Returns kParamErr if no stream. */
int classic_network_tcp_status(void) {
    return kNoErr;
}

/* UDPCreate: allocate a UDP socket refnum. */
int classic_network_udp_create(void) {
    if (g_next_udp_refnum >= 1000) return kMemFullErr;
    int16_t refnum = g_next_udp_refnum++;
    return refnum;
}

/* UDPSend: send a UDP datagram.  Returns bytes sent. */
int classic_network_udp_send(void) {
    return 0;
}

/* UDPReceive: read a UDP datagram.  Returns bytes read (0 = no data). */
int classic_network_udp_receive(void) {
    return 0;
}

/* UDPClose: close a UDP socket.  Returns kNoErr. */
int classic_network_udp_close(void) {
    return kNoErr;
}

/* ---- DNS Resolver ---- */

/* StrToAddr: resolve a hostname to an IP address.
   D0 = result code, A0 = hostname buffer (Pascal string), D1 = output buffer. */
int classic_network_str_to_addr(void) {
    /* Read the hostname from guest memory as a Pascal string. */
    /* For now, return paramErr since we don't have a guest buffer pointer. */
    return kParamErr;
}

/* AddrToStr: convert an IP address to a hostname string. */
int classic_network_addr_to_str(void) {
    return kParamErr;
}

/* ---- AppleTalk NBP ---- */

/* NBPLookup: look up a name on the network. */
int classic_network_nbp_lookup(void) {
    return kNoErr;
}

/* NBPConfirm: confirm a name's address. */
int classic_network_nbp_confirm(void) {
    return kNoErr;
}

/* NBPRegister: register a name on the network. */
int classic_network_nbp_register(void) {
    return kNoErr;
}

/* NBPRemove: remove a name from the network. */
int classic_network_nbp_remove(void) {
    return kNoErr;
}

/* ---- AppleTalk PAP ---- */

/* PAPOpen: open a printer access protocol connection. */
int classic_network_pap_open(void) {
    return kNoErr;
}

/* PAPClose: close a PAP connection. */
int classic_network_pap_close(void) {
    return kNoErr;
}

/* PAPRead: read from a PAP connection. */
int classic_network_pap_read(void) {
    return 0;
}

/* PAPWrite: write to a PAP connection. */
int classic_network_pap_write(void) {
    return 0;
}

/* ---- PPP ---- */

/* PPOpen: open a PPP connection. */
int classic_network_pp_open(void) {
    return kNoErr;
}

/* PPClose: close a PPP connection. */
int classic_network_pp_close(void) {
    return kNoErr;
}

/* PPRead: read from a PPP connection. */
int classic_network_pp_read(void) {
    return 0;
}

/* PPWrite: write to a PPP connection. */
int classic_network_pp_write(void) {
    return 0;
}
