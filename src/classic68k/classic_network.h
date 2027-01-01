#ifndef CLASSIC68K_CLASSIC_NETWORK_H
#define CLASSIC68K_CLASSIC_NETWORK_H

#include <stdint.h>

/* classic_network.h - Network traps for classic Mac 68k runtime.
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
 * Error codes (Inside Macintosh: Networking):
 *   kNoErr          = 0
 *   kParamErr       = -50
 *   kMemFullErr     = -108
 *   kNoProvidersErr = -3153   (Open Transport: no provider available)
 *   kBadReferenceErr= -3153
 *   kNetworkBusyErr = -3100
 *   kWouldBlock     = -3101
 */

#define kNoErr           0
#define kParamErr        -50
#define kMemFullErr     -108
#define kNoProvidersErr -3153
#define kBadReferenceErr -3153
#define kNetworkBusyErr -3100
#define kWouldBlock     -3101

/* Open Transport trap words. */
#define TRAP_OTInitialise        0xAB00u
#define TRAP_OTOpenProvider      0xAB01u
#define TRAP_OTCreateConfiguration 0xAB02u
#define TRAP_OTCreateEndpoint    0xAB03u
#define TRAP_OTBind              0xAB04u
#define TRAP_OTListen            0xAB05u
#define TRAP_OTAccept            0xAB06u
#define TRAP_OTConnect           0xAB07u
#define TRAP_OTSnd               0xAB08u
#define TRAP_OTRcv               0xAB09u
#define TRAP_OTCloseProvider     0xAB0Au
#define TRAP_OTGetEndpointAddress 0xAB0Bu

/* MacTCP trap words. */
#define TRAP_MacTCPInit      0xAB10u
#define TRAP_TCPCreate       0xAB11u
#define TRAP_TCPOpen         0xAB12u
#define TRAP_TCPSend         0xAB13u
#define TRAP_TCPReceive      0xAB14u
#define TRAP_TCPClose        0xAB15u
#define TRAP_TCPStatus       0xAB16u
#define TRAP_UDPCreate       0xAB17u
#define TRAP_UDPSend         0xAB18u
#define TRAP_UDPReceive      0xAB18u   /* NOTE: same as UDPSend in classic MacTCP */
#define TRAP_UDPClose        0xAB19u

/* DNS resolver trap words. */
#define TRAP_StrToAddr       0xAB20u
#define TRAP_AddrToStr       0xAB21u

/* AppleTalk NBP trap words. */
#define TRAP_NBPLookup       0xAB22u
#define TRAP_NBPConfirm      0xAB23u
#define TRAP_NBPRegister     0xAB24u
#define TRAP_NBPRemove       0xAB25u

/* AppleTalk PAP trap words. */
#define TRAP_PAPOpen         0xAB30u
#define TRAP_PAPClose        0xAB31u
#define TRAP_PAPRead         0xAB32u
#define TRAP_PAPWrite        0xAB33u

/* PPP trap words. */
#define TRAP_PPOpen          0xAB40u
#define TRAP_PPClose         0xAB41u
#define TRAP_PPRead          0xAB42u
#define TRAP_PPWrite         0xAB43u

/* Initialize the network subsystem. */
void classic_network_init(void);

/* Shut down the network subsystem. */
void classic_network_shutdown(void);

/* Open Transport traps. */
int classic_network_ot_initialise(void);
int classic_network_ot_open_provider(void);
int classic_network_ot_create_configuration(void);
int classic_network_ot_create_endpoint(void);
int classic_network_ot_bind(void);
int classic_network_ot_listen(void);
int classic_network_ot_accept(void);
int classic_network_ot_connect(void);
int classic_network_ot_snd(void);
int classic_network_ot_rcv(void);
int classic_network_ot_close_provider(void);
int classic_network_ot_get_endpoint_address(void);

/* MacTCP traps. */
int classic_network_mactcp_init(void);
int classic_network_tcp_create(void);
int classic_network_tcp_open(void);
int classic_network_tcp_send(void);
int classic_network_tcp_receive(void);
int classic_network_tcp_close(void);
int classic_network_tcp_status(void);
int classic_network_udp_create(void);
int classic_network_udp_send(void);
int classic_network_udp_receive(void);
int classic_network_udp_close(void);

/* DNS resolver traps. */
int classic_network_str_to_addr(void);
int classic_network_addr_to_str(void);

/* AppleTalk NBP traps. */
int classic_network_nbp_lookup(void);
int classic_network_nbp_confirm(void);
int classic_network_nbp_register(void);
int classic_network_nbp_remove(void);

/* AppleTalk PAP traps. */
int classic_network_pap_open(void);
int classic_network_pap_close(void);
int classic_network_pap_read(void);
int classic_network_pap_write(void);

/* PPP traps. */
int classic_network_pp_open(void);
int classic_network_pp_close(void);
int classic_network_pp_read(void);
int classic_network_pp_write(void);

#endif /* CLASSIC68K_CLASSIC_NETWORK_H */
