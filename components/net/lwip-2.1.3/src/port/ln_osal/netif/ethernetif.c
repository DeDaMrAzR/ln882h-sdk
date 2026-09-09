#include "proj_config.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
#include "lwip/dhcp.h"
#include "lwip/netifapi.h"
#include "lwip/ip4.h"
#include "lwip/prot/ip.h"
#include "lwip/sys.h"
#include "netif/ethernetif.h"
#include "netif/etharp.h"
#include "dhcpd_api.h"
#include "wifi.h"
#include "utils/debug/log.h"
#include "ln_compiler.h"
#include "ln_utils.h"
#include "utils/system_parameter.h"

#define TCPIP_PKT_SIZE_MAX              (NETIF_MTU + PBUF_LINK_HLEN)//max in/output pocket size = MTU + LINK_HEAD_LEN

#define IF_NAME_STA "ST" // Only support two ascii characters
#define IF_NAME_AP  "AP" // Only support two ascii characters

typedef struct {
    struct netif              nif;
} netdev_t;

#define netdev2netif(ndev)   ((struct netif *)(ndev))
#define netif2netdev(nif)    ((netdev_t *)(nif))

typedef struct {
    netdev_t           netdev[NETIF_IDX_MAX];
    netif_idx_t        active;
} ethernetif_t;


static ethernetif_t  g_ethernetif = {0};
static netdev_get_ip_cb_t g_get_ip_cb  = NULL;

static ethernetif_t *ethernetif_get_handle(void) {
    return &g_ethernetif;
}

static netdev_t *ethernetif_get_netdev(netif_idx_t nif_idx) {
    ethernetif_t *eth_if = ethernetif_get_handle();
    netdev_t *netdev = NULL;

    if (nif_idx >= NETIF_IDX_MAX) {
        LOG(LOG_LVL_ERROR, "nif_idx(%d) invalid!\r\n", nif_idx);
        return NULL;
    }
    netdev = &(eth_if->netdev[nif_idx]);
    return netdev;
}

struct netif *netdev_get_netif(netif_idx_t nif_idx) {
    netdev_t *netdev = ethernetif_get_netdev(nif_idx);

    if (netdev) {
        return &(netdev->nif);
    }
    return (struct netif *)NULL;
}

static err_t low_level_output(struct netif *netif, struct pbuf *pkt)
{
    err_enum_t ret = ERR_OK;

    struct pbuf *q = NULL;
    uint8_t * frame_buf  = NULL;
    uint16_t payload_offset = 0;

    /* AP+STA debug probe: the last lwIP egress point before the FW.        */
    /* Bench 2026-09-01 (open SoftAP): after the AP start, "sta tx cnt" (FW */
    /* side) stops completely while "sta data rx cnt" keeps rising - the    */
    /* frames never reach the FW. If these lines stop as well, lwIP itself  */
    /* quit emitting on the STA netif (netif state / route / ARP table);    */
    /* if they keep printing, the drop is between here and the FW queue.    */
    {
        static uint32_t lwip_out_sta = 0;
        static uint32_t lwip_out_ap  = 0;
        if (netif == netdev_get_netif(NETIF_IDX_AP)) {
            ;//LOG(LOG_LVL_INFO, "APSTA: lwip out ap cnt=%d len=%d\r\n", ++lwip_out_ap, pkt->tot_len);
        } else {
            //LOG(LOG_LVL_INFO, "APSTA: lwip out sta cnt=%d len=%d\r\n", ++lwip_out_sta, pkt->tot_len);
        }
    }

    if(!netif_is_link_up(netif)) {
        LOG(LOG_LVL_INFO, "[%s, %d] netif is not link up.\r\n", __func__, __LINE__);
        ret = ERR_IF;
        return ret;
    }

    frame_buf = OS_Malloc(pkt->tot_len);
    if (frame_buf == NULL)
    {
        ret = ERR_MEM;
        return ret;
    }

    for(q = pkt; q != NULL; q = q->next) {
        memcpy(frame_buf + payload_offset, (u8_t*)q->payload, q->len );
        payload_offset += q->len;
    }
    /* AP+STA coexistence: tag TX frames with the originating netif's role  */
    /* (vhost header vif bit) so the FW sends them on the right BSS.        */
    wifi_send_ethernet_pkt_ex(frame_buf, pkt->tot_len, 20, 5,
                              (netif == netdev_get_netif(NETIF_IDX_AP)) ? 1 : 0);

    OS_Free(frame_buf);
    return ret;
}

__STATIC_INLINE__ void low_level_input(netif_idx_t nif_idx, uint8_t *data, uint16_t len)
{
    struct pbuf *pkt = NULL, *q = NULL;
    struct netif * nif = NULL;

    if(NULL == (pkt =pbuf_alloc(PBUF_RAW, len, PBUF_POOL))) {
        LOG(LOG_LVL_WARN, "[%s, %d] Can not malloc pbuff(request len=%d).\r\n", __func__, __LINE__, len);
        return;
    }

    for(q = pkt; q != NULL; q = q->next) {
        memcpy(q->payload, data, q->len);
        data += q->len;
    }

    nif = &g_ethernetif.netdev[nif_idx].nif;
    if(nif->input(pkt, nif) != ERR_OK) {
        pbuf_free(pkt);
    }
}

/* AP+STA coexistence: per-role RX callbacks - the FW tags upstream frames  */
/* with the vhost vif bit (DATAIN vs DATAIN_AP), which selects the netif.   */
static void netif_sta_low_level_input_callback(uint8_t *data, uint16_t len) {
    /* AP+STA debug probe: lwIP ingress gate. Compare with the FW-side      */
    /* "sta data rx cnt" - if that keeps ticking while this one stops, the  */
    /* frames die between msdu_indicate_sta and this callback; if both     */
    /* keep ticking while "lwip out sta" stops, lwIP itself went silent.   */
    /* Bench 14:35: total keeps rising past the SoftAP start while the ip  */
    /* split freezes - suspect the frames arrive as undecrypted cipher-   */
    /* text (random ethertype => silently dropped by etharp/ip4_input).   */
    /* The hex dump below settles it: readable DA/SA + sane ethertype =   */
    /* plaintext; garbage et/payload = CE decrypt broke at the AP start.  */
    {
        static uint32_t in_sta = 0, in_sta_ip = 0;
        uint16_t et = 0;
        if (len >= 14) {
            et = (uint16_t)((data[12] << 8) | data[13]);
            if (et == 0x0800) {
                in_sta_ip++;
            }
        }
        if ((++in_sta % 25) == 1) {
            LOG(LOG_LVL_INFO, "APSTA: lwip in sta cnt=%d ip=%d\r\n", in_sta, in_sta_ip);
            if ((et != 0x0800) && (et != 0x0806) && (len >= 22)) {
                LOG(LOG_LVL_INFO,
                    "APSTA: in sta odd et=0x%04x da=%02x:%02x:%02x:%02x:%02x:%02x "
                    "sa=%02x:%02x:%02x:%02x:%02x:%02x pl=%02x %02x %02x %02x %02x %02x %02x %02x\r\n",
                    et,
                    data[0], data[1], data[2], data[3], data[4], data[5],
                    data[6], data[7], data[8], data[9], data[10], data[11],
                    data[14], data[15], data[16], data[17],
                    data[18], data[19], data[20], data[21]);
            }
        }
    }
    low_level_input(NETIF_IDX_STA, data, len);
}

static void netif_softap_low_level_input_callback(uint8_t *data, uint16_t len) {
    low_level_input(NETIF_IDX_AP, data, len);
}

#if APSTA_NAT_FORWARD
/* ---------- AP+STA coexistence: minimal NAPT (bench) -------------------- */
/* Phone-on-SoftAP internet access. The LWIP_HOOK_IP4_INPUT macro declared  */
/* in lwipopts.h lands here. Contract with ip4_input(): return 1 = the pbuf */
/* is ours (caller returns ERR_OK without freeing - every consume path      */
/* below frees or forwards-then-frees it); return 0 = packet untouched on   */
/* the normal path. Runs in the tcpip thread under the core lock (same as   */
/* ip4_forward), so calling netif->output directly is safe.                 */
/* Mode gate: outside WIFI_MODE_AP_STATION the hook is fully transparent.   */

#define APSTA_NAT_ENTRIES      64
#define APSTA_NAT_PORT_BASE    40000U  /* ext port = base + table index    */
#define APSTA_NAT_IDLE_S       120U    /* lazy GC on sys_now(), no timer   */

typedef struct {
    uint32_t last_used_s;              /* seconds since boot                */
    uint32_t cli_ip;                   /* phone IP, wire byte order         */
    uint16_t int_port;                 /* phone src port / ICMP echo id     */
    uint8_t  proto;                    /* IP_PROTO_ICMP / UDP / TCP         */
    uint8_t  used;
} apsta_nat_ent_t;

static apsta_nat_ent_t s_apsta_nat[APSTA_NAT_ENTRIES];
static uint32_t s_apsta_nat_out, s_apsta_nat_in, s_apsta_nat_frag;

static uint16_t apsta_nat_rd16(const uint8_t *b)
{
    return (uint16_t)((b[0] << 8) | b[1]);
}

static uint32_t apsta_nat_rd32(const uint8_t *b)
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

/* RFC 1624 incremental checksum update HC' = ~(~HC + ~m + m'), done on    */
/* raw wire bytes so it is endian- and alignment-independent.              */
static void apsta_nat_adj_cksum(uint8_t *ck, const uint8_t *old, const uint8_t *nw)
{
    uint32_t sum = (uint32_t)(~(((uint32_t)old[0] << 8) | old[1]) & 0xFFFFU)
                 + (uint32_t)(~(((uint32_t)ck[0] << 8) | ck[1]) & 0xFFFFU)
                 + (uint32_t)(((uint32_t)nw[0] << 8) | nw[1]);
    while (sum >> 16) {
        sum = (sum >> 16) + (sum & 0xFFFFU);
    }
    sum = (~sum) & 0xFFFFU;
    ck[0] = (uint8_t)(sum >> 8);
    ck[1] = (uint8_t)(sum & 0xFFU);
}

/* Full IP header checksum recompute (covers rewritten addresses and TTL). */
static void apsta_nat_fix_ip_cksum(uint8_t *iph, uint16_t hlen)
{
    uint32_t sum = 0;
    uint16_t i;

    iph[10] = 0;
    iph[11] = 0;
    for (i = 0; (uint16_t)(i + 1) < hlen; i += 2) {
        sum += (uint32_t)(((uint32_t)iph[i] << 8) | iph[i + 1]);
    }
    while (sum >> 16) {
        sum = (sum >> 16) + (sum & 0xFFFFU);
    }
    sum = (~sum) & 0xFFFFU;
    iph[10] = (uint8_t)(sum >> 8);
    iph[11] = (uint8_t)(sum & 0xFFU);
}

/* Find or create the mapping for an outbound flow. The ext port is derived */
/* from the table index, so port and index can never collide.              */
static apsta_nat_ent_t *apsta_nat_entry_get(uint8_t proto, const uint8_t *cli_ip,
                                            const uint8_t *int_port, uint32_t now_s)
{
    apsta_nat_ent_t *pick = &s_apsta_nat[0];
    uint32_t oldest = 0;
    int i;

    for (i = 0; i < APSTA_NAT_ENTRIES; i++) {
        apsta_nat_ent_t *e = &s_apsta_nat[i];
        if (e->used && (e->proto == proto) && (e->int_port == apsta_nat_rd16(int_port))
            && (e->cli_ip == apsta_nat_rd32(cli_ip))) {
            e->last_used_s = now_s;
            return e;
        }
    }
    for (i = 0; i < APSTA_NAT_ENTRIES; i++) {          /* free slot first */
        if (!s_apsta_nat[i].used) {
            pick = &s_apsta_nat[i];
            goto take;
        }
    }
    for (i = 0; i < APSTA_NAT_ENTRIES; i++) {          /* then idle-expired */
        if ((now_s - s_apsta_nat[i].last_used_s) > APSTA_NAT_IDLE_S) {
            pick = &s_apsta_nat[i];
            goto take;
        }
    }
    for (i = 0; i < APSTA_NAT_ENTRIES; i++) {          /* else steal the LRU */
        uint32_t idle = now_s - s_apsta_nat[i].last_used_s;
        if (idle > oldest) {
            oldest = idle;
            pick = &s_apsta_nat[i];
        }
    }
take:
    if (!pick->used) {
        LOG(LOG_LVL_INFO, "APSTA: nat new %s %d.%d.%d.%d:%d -> :%d\r\n",
            (proto == IP_PROTO_TCP) ? "tcp" : ((proto == IP_PROTO_UDP) ? "udp" : "icmp"),
            cli_ip[0], cli_ip[1], cli_ip[2], cli_ip[3],
            (int)apsta_nat_rd16(int_port),
            (int)(APSTA_NAT_PORT_BASE + (uint32_t)(pick - s_apsta_nat)));
    }
    pick->used = 1;
    pick->proto = proto;
    pick->cli_ip = apsta_nat_rd32(cli_ip);
    pick->int_port = apsta_nat_rd16(int_port);
    pick->last_used_s = now_s;
    return pick;
}

int apsta_nat_ip4_input(struct pbuf *p, struct netif *inp)
{
    struct netif *sta_nif, *ap_nif;
    apsta_nat_ent_t *e;
    uint8_t *h, *th;
    uint8_t old_pb[2], new_pb[2], new_ip[4];
    uint16_t hlen, iplen, ext_port;
    ip4_addr_t d, new_d;
    uint32_t now_s;
    const ip4_addr_t *sip;

    /* Outside coexistence mode the hook is transparent (pure modes keep   */
    /* byte-identical stack behaviour).                                    */
    if (wifi_current_mode_get() != WIFI_MODE_AP_STATION) {
        return 0;
    }
    if ((p == NULL) || (inp == NULL) || (p->len < 20)) {
        return 0;
    }
    sta_nif = netdev_get_netif(NETIF_IDX_STA);
    ap_nif = netdev_get_netif(NETIF_IDX_AP);
    if ((sta_nif == NULL) || (ap_nif == NULL)) {
        return 0;
    }

    h = (uint8_t *)p->payload;
    hlen = (uint16_t)((h[0] & 0x0F) * 4);
    if ((hlen < 20) || (p->len < hlen)) {
        return 0;                       /* malformed: let ip4_input drop it */
    }
    iplen = apsta_nat_rd16(&h[2]);
    if ((iplen < hlen) || (iplen > p->tot_len)) {
        return 0;
    }
    if (iplen < p->tot_len) {
        pbuf_realloc(p, iplen);         /* trim ethernet padding */
    }

    IP4_ADDR(&d, h[16], h[17], h[18], h[19]);
    now_s = sys_now() / 1000;

    /* Never translate broadcasts / multicasts / odd destinations - those   */
    /* belong to dhcpd, mDNS and friends on the normal path.               */
    if ((p->flags & (PBUF_FLAG_LLBCAST | PBUF_FLAG_LLMCAST))
        || ip4_addr_isbroadcast(&d, inp) || ip4_addr_ismulticast(&d)
        || ip4_addr_isany(&d) || ip4_addr_isloopback(&d)) {
        return 0;
    }

    if (inp == ap_nif) {
        /* ---------------- phone -> internet (SNAT) ---------------- */
        /* Only translate what normal routing would send out the STA       */
        /* netif; local AP-subnet / hairpin traffic stays on normal path.  */
        if (ip4_addr_cmp(&d, netif_ip4_addr(sta_nif))
            || (ip4_route(&d) != sta_nif)) {
            return 0;
        }
        if (apsta_nat_rd16(&h[6]) & 0x3FFFU) {   /* fragment: no hdr to map */
            s_apsta_nat_frag++;
            pbuf_free(p);
            return 1;
        }
        if (h[8] < 2) {                 /* let ip4_forward emit ICMP TE */
            return 0;
        }
        th = h + hlen;
        switch (h[9]) {
        case IP_PROTO_TCP:
            if (p->len < (uint16_t)(hlen + 18)) {
                return 0;
            }
            e = apsta_nat_entry_get(IP_PROTO_TCP, &h[12], &th[0], now_s);
            break;
        case IP_PROTO_UDP:
            if (p->len < (uint16_t)(hlen + 8)) {
                return 0;
            }
            e = apsta_nat_entry_get(IP_PROTO_UDP, &h[12], &th[0], now_s);
            break;
        case IP_PROTO_ICMP:
            if ((p->len < (uint16_t)(hlen + 8)) || (th[0] != 8)) {
                return 0;               /* translate echo requests only */
            }
            e = apsta_nat_entry_get(IP_PROTO_ICMP, &h[12], &th[4], now_s);
            break;
        default:
            return 0;
        }

        ext_port = (uint16_t)(APSTA_NAT_PORT_BASE + (uint32_t)(e - s_apsta_nat));
        sip = netif_ip4_addr(sta_nif);
        new_ip[0] = ip4_addr1(sip);
        new_ip[1] = ip4_addr2(sip);
        new_ip[2] = ip4_addr3(sip);
        new_ip[3] = ip4_addr4(sip);
        if (h[9] == IP_PROTO_ICMP) {
            old_pb[0] = th[4];          /* ICMP echo id */
            old_pb[1] = th[5];
        } else {
            old_pb[0] = th[0];          /* transport src port */
            old_pb[1] = th[1];
        }
        new_pb[0] = (uint8_t)(ext_port >> 8);
        new_pb[1] = (uint8_t)(ext_port & 0xFF);

        /* Transport checksums: TCP/UDP cover src port AND src address     */
        /* (pseudo-header); ICMP covers only the id.                       */
        if (h[9] == IP_PROTO_TCP) {
            apsta_nat_adj_cksum(&th[16], old_pb, new_pb);
            apsta_nat_adj_cksum(&th[16], &h[12], &new_ip[0]);
            apsta_nat_adj_cksum(&th[16], &h[14], &new_ip[2]);
        } else if (h[9] == IP_PROTO_UDP) {
            if (apsta_nat_rd16(&th[6]) != 0) {   /* 0 = no UDP checksum */
                apsta_nat_adj_cksum(&th[6], old_pb, new_pb);
                apsta_nat_adj_cksum(&th[6], &h[12], &new_ip[0]);
                apsta_nat_adj_cksum(&th[6], &h[14], &new_ip[2]);
            }
        } else {
            apsta_nat_adj_cksum(&th[2], old_pb, new_pb);
        }
        if (h[9] == IP_PROTO_ICMP) {
            th[4] = new_pb[0];
            th[5] = new_pb[1];
        } else {
            th[0] = new_pb[0];
            th[1] = new_pb[1];
        }
        h[12] = new_ip[0];
        h[13] = new_ip[1];
        h[14] = new_ip[2];
        h[15] = new_ip[3];
        h[8]--;                         /* router hop */
        apsta_nat_fix_ip_cksum(h, hlen);

        /* etharp_output does not take ownership (ARP queuing pbuf_ref's), */
        /* so mirror ip4_input-after-ip4_forward: free it ourselves.       */
        sta_nif->output(sta_nif, p, &d);
        pbuf_free(p);
        if ((++s_apsta_nat_out & 0x3FFU) == 0) {
            LOG(LOG_LVL_INFO, "APSTA: nat out=%d in=%d frag=%d\r\n",
                (int)s_apsta_nat_out, (int)s_apsta_nat_in, (int)s_apsta_nat_frag);
        }
        return 1;
    }

    if (inp == sta_nif) {
        /* ---------------- internet -> phone (DNAT) ---------------- */
        uint16_t port;

        /* Only replies addressed to the STA address can be reverse-mapped. */
        if (!ip4_addr_cmp(&d, netif_ip4_addr(sta_nif))) {
            return 0;
        }
        th = h + hlen;
        if ((h[9] == IP_PROTO_TCP) || (h[9] == IP_PROTO_UDP)) {
            if (apsta_nat_rd16(&h[6]) & 0x3FFFU) {
                /* fragment: eat TCP/UDP ones so they do not rot in the   */
                /* local reassembly timer                                */
                s_apsta_nat_frag++;
                pbuf_free(p);
                return 1;
            }
            if (p->len < (uint16_t)(hlen + ((h[9] == IP_PROTO_TCP) ? 18 : 8))) {
                return 0;               /* covers port + checksum rewrite */
            }
            port = apsta_nat_rd16(&th[2]);       /* dst port */
        } else if (h[9] == IP_PROTO_ICMP) {
            if ((apsta_nat_rd16(&h[6]) & 0x3FFFU)
                || (p->len < (uint16_t)(hlen + 8)) || (th[0] != 0)) {
                return 0;               /* echo replies only */
            }
            port = apsta_nat_rd16(&th[4]);       /* echo id */
        } else {
            return 0;
        }
        if ((port < APSTA_NAT_PORT_BASE)
            || (port >= (APSTA_NAT_PORT_BASE + APSTA_NAT_ENTRIES))) {
            return 0;                   /* board's own traffic: local path */
        }
        e = &s_apsta_nat[port - APSTA_NAT_PORT_BASE];
        if (!e->used || (e->proto != h[9])) {
            return 0;
        }
        e->last_used_s = now_s;

        new_ip[0] = (uint8_t)(e->cli_ip >> 24);
        new_ip[1] = (uint8_t)(e->cli_ip >> 16);
        new_ip[2] = (uint8_t)(e->cli_ip >> 8);
        new_ip[3] = (uint8_t)(e->cli_ip & 0xFF);
        IP4_ADDR(&new_d, new_ip[0], new_ip[1], new_ip[2], new_ip[3]);
        old_pb[0] = th[2];              /* dst port (ICMP: echo id below) */
        old_pb[1] = th[3];
        if (h[9] == IP_PROTO_ICMP) {
            old_pb[0] = th[4];
            old_pb[1] = th[5];
        }
        new_pb[0] = (uint8_t)(e->int_port >> 8);
        new_pb[1] = (uint8_t)(e->int_port & 0xFF);

        if (h[9] == IP_PROTO_TCP) {
            apsta_nat_adj_cksum(&th[16], old_pb, new_pb);
            apsta_nat_adj_cksum(&th[16], &h[16], &new_ip[0]);
            apsta_nat_adj_cksum(&th[16], &h[18], &new_ip[2]);
            th[2] = new_pb[0];
            th[3] = new_pb[1];
        } else if (h[9] == IP_PROTO_UDP) {
            if (apsta_nat_rd16(&th[6]) != 0) {
                apsta_nat_adj_cksum(&th[6], old_pb, new_pb);
                apsta_nat_adj_cksum(&th[6], &h[16], &new_ip[0]);
                apsta_nat_adj_cksum(&th[6], &h[18], &new_ip[2]);
            }
            th[2] = new_pb[0];
            th[3] = new_pb[1];
        } else {
            apsta_nat_adj_cksum(&th[2], old_pb, new_pb);
            th[4] = new_pb[0];
            th[5] = new_pb[1];
        }
        h[16] = new_ip[0];
        h[17] = new_ip[1];
        h[18] = new_ip[2];
        h[19] = new_ip[3];
        h[8]--;                         /* router hop */
        apsta_nat_fix_ip_cksum(h, hlen);

        ap_nif->output(ap_nif, p, &new_d);
        pbuf_free(p);
        s_apsta_nat_in++;
        return 1;
    }

    return 0;
}
/* ---------- AP+STA minimal NAPT end ------------------------------------- */
#endif /* APSTA_NAT_FORWARD */

static err_t ethernetif_init(struct netif *netif, netif_idx_t nif_idx)
{
    static char *sta_hostname    = NULL;
    static char *softap_hostname = NULL;

    LWIP_ASSERT("netif != NULL", (netif != NULL));

    if (nif_idx == NETIF_IDX_STA) {
#if LWIP_NETIF_HOSTNAME
        if (0 == sysparam_sta_hostname_get(sta_hostname)) {
            netif->hostname = sta_hostname;
        } else {
            netif->hostname = "ln_sta";
        }
#endif
        memcpy(netif->name, IF_NAME_STA, sizeof(netif->name));
    } else if (nif_idx == NETIF_IDX_AP) {
#if LWIP_NETIF_HOSTNAME
        if (0 == sysparam_softap_hostname_get(softap_hostname)) {
            netif->hostname = softap_hostname;
        } else {
            netif->hostname = "ln_softap";
        }
#endif
        memcpy(netif->name, IF_NAME_AP, sizeof(netif->name));
    } else {
        LOG(LOG_LVL_ERROR, "netif idx error\r\n");
        return ERR_ARG;
    }

    netif->output = etharp_output;
    netif->linkoutput = low_level_output;
    netif->hwaddr_len = NETIF_MAX_HWADDR_LEN;
    netif->mtu = NETIF_MTU;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;

#if LWIP_IGMP
    /* make LwIP_Init do igmp_start to add group 224.0.0.1 */
    netif->flags |= NETIF_FLAG_IGMP;
#endif

    return ERR_OK;
}

static err_t ethernetif_sta_init(struct netif *nif) {
    return ethernetif_init(nif, NETIF_IDX_STA);
}

static err_t ethernetif_softap_init(struct netif *nif) {
    return ethernetif_init(nif, NETIF_IDX_AP);
}

static void print_netdev_info(struct netif *nif)
{
    uint8_t * mac = nif->hwaddr;

    LOG(LOG_LVL_INFO, "+--------------- net device info ------------+\r\n");
    LOG(LOG_LVL_INFO, "|netif hostname: %-16s            |\r\n", nif->hostname);
    LOG(LOG_LVL_INFO, "|netif ip      = %-16s            |\r\n", ip4addr_ntoa(&nif->ip_addr));
    LOG(LOG_LVL_INFO, "|netif mask    = %-16s            |\r\n", ip4addr_ntoa(&nif->netmask));
    LOG(LOG_LVL_INFO, "|netif gateway = %-16s            |\r\n", ip4addr_ntoa(&nif->gw));
    LOG(LOG_LVL_INFO, "|netif mac     : [%02X:%02X:%02X:%02X:%02X:%02X] %-7s |\r\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], "");
    LOG(LOG_LVL_INFO, "+--------------------------------------------+\r\n");
}

static void sta_netif_link_changed_cb(struct netif *nif) {
    /* AP+STA debug probe: an unexpected DOWN here after the SoftAP start   */
    /* would explain lwIP going silent on the STA netif (frames then drop  */
    /* inside ip4_input/etharp_output, never reaching low_level_output).   */
    LOG(LOG_LVL_INFO, "APSTA: sta netif link %s\r\n", netif_is_link_up(nif) ? "UP" : "DOWN");
}

#if (LWIP_CONFIG_FAST_DHCP)
#include "ln_kv_api.h"
#define FAST_CONN_IP_INFO  (const char *)"_fastconn_ip_info"
static tcpip_ip_info_t g_ip_info = {0};

/* ---------------dhcp.c defined------------------*/
extern u8_t is_fast_dhcp;
extern ip_addr_t offered_ip_addr;
extern ip_addr_t offered_gw_addr;
extern ip_addr_t offered_mask_addr;
extern ip_addr_t offered_dns_addr;
/* ---------------dhcp.c defined------------------*/

static int _fastconn_set_ip_info(tcpip_ip_info_t *ip_info) {
    if (KV_ERR_NONE == ln_kv_set(FAST_CONN_IP_INFO, (const void *)ip_info, sizeof(tcpip_ip_info_t))) {
        return 0;
    }
    return -1;
}

static int _fastconn_get_ip_info(tcpip_ip_info_t *ip_info) {
    size_t v_len = 0;
    if (KV_ERR_NONE == ln_kv_get(FAST_CONN_IP_INFO, (void *)ip_info, sizeof(tcpip_ip_info_t), &v_len)) {
        hexdump(LOG_LVL_INFO, "_fastconn_ip_info", ip_info, sizeof(tcpip_ip_info_t));
        if ((0 == memcmp(&ip_info->ip, "\x00\x00\x00\x00", 4)) || (0 == memcmp(&ip_info->ip, "\xFF\xFF\xFF\xFF", 4))) {
            return -2;
        } else {
            return 0;
        }
    }
    return -1;
}
#endif /* LWIP_CONFIG_FAST_DHCP */

static void sta_netif_status_changed_cb(struct netif *nif)
{
    if (!ip4_addr_cmp(ip_2_ip4(&nif->ip_addr), IP4_ADDR_ANY4))
    {
#if (LWIP_DHCP != 0)
        if (dhcp_supplied_address(nif) && (nif->flags & NETIF_FLAG_UP) && (netif_is_link_up(nif)))
#else
        if ((nif->flags & NETIF_FLAG_UP) && (netif_is_link_up(nif)))
#endif
        {
            print_netdev_info(nif);
            wifi_set_allow_cpu_sleep_flag(1);
            if (g_get_ip_cb) {
                g_get_ip_cb(nif);
            }
#if (LWIP_CONFIG_FAST_DHCP)
            if (dhcp_supplied_address(nif)) {
                netdev_get_ip_info(NETIF_IDX_STA, &g_ip_info);                
                _fastconn_set_ip_info(&g_ip_info);
            }
#endif /* LWIP_CONFIG_FAST_DHCP */
        }
    }
}

static void tcpip_init_done(void *arg)
{
    LN_UNUSED(arg);

    struct netif *nif = NULL;
    netif_idx_t nif_idx;

    //for STA
    nif_idx = NETIF_IDX_STA;
    nif = netdev_get_netif(nif_idx);
    netif_add(nif, NULL, NULL, NULL, NULL, ethernetif_sta_init, tcpip_input);
    netif_set_default(nif);

    //for AP
    nif_idx = NETIF_IDX_AP;
    nif = netdev_get_netif(nif_idx);
    netif_add(nif, NULL, NULL, NULL, NULL, ethernetif_softap_init, tcpip_input);

    wifi_if_reg_recv_ethernet_pkt_callback2(netif_sta_low_level_input_callback,
                                            netif_softap_low_level_input_callback);

    LOG(LOG_LVL_INFO, "TCP/IP initialized.\r\n");
}

////////////////////////////lwip netdev api/////////////////////////////////////////
int lwip_tcpip_init(void)
{
    /**
     * When powered on, if the tcp task is not the first task to run, 
     * synchronous initialization is recommended.
     * 
     * sync init:
     *    tcpip_init(NULL, NULL);
     *    tcpip_init_done(NULL);
     * async init:
     *    tcpip_init(tcpip_init_done, NULL);
    */
    tcpip_init(NULL, NULL);
    tcpip_init_done(NULL);
    return 0;
}

int netdev_set_state(netif_idx_t nif_idx, netdev_state_t state)
{
    struct netif *nif = NULL;

    if (nif_idx >= NETIF_IDX_MAX) {
        LOG(LOG_LVL_ERROR, "netif idx(%d) invalid!\r\n", nif_idx);
        return -1;
    }

    nif = netdev_get_netif(nif_idx);

    if (nif_idx == NETIF_IDX_STA)
    {
        if (state == NETDEV_UP)
        {
            netifapi_netif_set_up(nif);
            netifapi_netif_set_link_up(nif);

            netif_set_status_callback(nif, sta_netif_status_changed_cb);
            netif_set_link_callback(nif, sta_netif_link_changed_cb);
#if (LWIP_CONFIG_FAST_DHCP)
            int ret = _fastconn_get_ip_info(&g_ip_info);
            if (0 != ret) {
                netifapi_dhcp_stop(nif);
                netifapi_dhcp_start(nif); //DHCP
                LOG(LOG_LVL_INFO, ">>>>>>>>>>FAST_CONN: STA start NORMAL DHCP!\r\n");
            } else {
                is_fast_dhcp = 1;
                memcpy(&offered_ip_addr,   &g_ip_info.ip,      sizeof(ip_addr_t));
                memcpy(&offered_mask_addr, &g_ip_info.netmask, sizeof(ip_addr_t));
                memcpy(&offered_gw_addr,   &g_ip_info.gw,      sizeof(ip_addr_t));
                netifapi_dhcp_stop(nif);
                netifapi_dhcp_start(nif); //DHCP
                LOG(LOG_LVL_INFO, ">>>>>>>>>>FAST_CONN: STA start FAST DHCP!\r\n");
            }
#else
#if (LWIP_DHCP != 0)
            netifapi_dhcp_stop(nif);
            netifapi_dhcp_start(nif);
            LOG(LOG_LVL_INFO, ">>>>>>>>>>Normal_CONN: STA start NORMAL DHCP!\r\n");
#endif /* (LWIP_DHCP != 0) */
#endif /* LWIP_CONFIG_FAST_DHCP */
        }
        else
        {
#if (LWIP_DHCP != 0)
            netifapi_dhcp_stop(nif);
#endif
            netifapi_netif_set_down(nif);
            netifapi_netif_set_link_down(nif);

            netif_set_status_callback(nif, NULL);
            netif_set_link_callback(nif, NULL);
        }
    }
    else if (nif_idx == NETIF_IDX_AP)
    {
        if (state == NETDEV_UP)
        {
            netifapi_netif_set_up(nif);
            netifapi_netif_set_link_up(nif);
            dhcpd_stop();
            dhcpd_start();
            print_netdev_info(nif);
        }
        else
        {
            dhcpd_stop();
            netifapi_netif_set_link_down(nif);
            netifapi_netif_set_down(nif);
        }
    }
    return 0;
}

void netdev_set_active(netif_idx_t nif_idx)
{
    ethernetif_t *eth_if = ethernetif_get_handle();
    eth_if->active = nif_idx;
    /* AP+STA coexistence: the STA netif stays the route default even when  */
    /* the SoftAP role reports state (dhcpd replies are explicitly forced   */
    /* onto the AP netif, so default routing must not flip to it).          */
    if (wifi_current_mode_get() == WIFI_MODE_AP_STATION)
    {
        netif_set_default(netdev_get_netif(NETIF_IDX_STA));
        return;
    }
    netif_set_default(netdev_get_netif(nif_idx));
}

/* AP+STA coexistence: LWIP_HOOK_IP4_ROUTE_SRC implementation. Prefer the   */
/* netif that owns the source IP so PCBs bound to a local address (e.g.     */
/* dhcpd on the SoftAP IP) egress on their own netif; broadcast replies     */
/* would otherwise follow the route default (the STA netif). Ownership is  */
/* only claimed when the destination also lives on that netif (subnet or   */
/* broadcast) - otherwise NULL falls back to plain destination routing, so */
/* a PCB bound to the STA address still reaches a phone on the AP subnet   */
/* via the AP netif instead of leaking onto the uplink.                    */
struct netif *ethernetif_ip4_route_src(const struct ip4_addr *src,
                                       const struct ip4_addr *dest)
{
    struct netif *netif = NULL;

    if (src == NULL) {
        return NULL;
    }

    NETIF_FOREACH(netif) {
        if (netif_is_up(netif) && netif_is_link_up(netif) &&
            !ip4_addr_isany_val(*netif_ip4_addr(netif)) &&
            ip4_addr_cmp(src, netif_ip4_addr(netif))) {
            if ((dest == NULL) || ip4_addr_isbroadcast(dest, netif) ||
                ip4_addr_netcmp(dest, netif_ip4_addr(netif),
                                netif_ip4_netmask(netif))) {
                return netif;
            }
            /* Source matches but the destination lives elsewhere: keep  */
            /* looking / fall back to destination routing.              */
        }
    }
    return NULL;
}

netif_idx_t netdev_get_active(void)
{
    ethernetif_t *eth_if = ethernetif_get_handle();
    return eth_if->active;
}

netdev_link_state_t netdev_get_link_state(netif_idx_t nif_idx)
{
    netdev_t *ndev = ethernetif_get_netdev(nif_idx);
                
    if (netif_is_link_up(&ndev->nif) && (ndev->nif.flags & NETIF_FLAG_UP)) {
        return NETDEV_LINK_UP;
    } else {
        return NETDEV_LINK_DOWN;
    }
}

int netdev_got_ip(void)
{
    struct netif *nif = netdev_get_netif(netdev_get_active());
    /* (DHCP supplied) or ((Static IP) and (LinkUp)) */

#if (LWIP_DHCP != 0)
    return ((0 != dhcp_supplied_address(nif)) || \
            ((IPADDR_ANY != nif->ip_addr.addr) && (nif->flags & (NETIF_FLAG_LINK_UP | NETIF_FLAG_UP))));
#else
    LOG(1,"nif->ip_addr.addr = %x",nif->ip_addr.addr);
    return (((IPADDR_ANY != nif->ip_addr.addr) && (nif->flags & (NETIF_FLAG_LINK_UP | NETIF_FLAG_UP))));
#endif
}

int netdev_set_mac_addr(netif_idx_t nif_idx, uint8_t *mac_addr)
{
    struct netif *nif = netdev_get_netif(nif_idx);

    if (nif && mac_addr) {
        memcpy(nif->hwaddr, mac_addr, NETIF_MAX_HWADDR_LEN);
        return 0;
    }
    return -1;
}

int netdev_get_mac_addr(netif_idx_t nif_idx, uint8_t *mac_addr)
{
    struct netif *nif = netdev_get_netif(nif_idx);

    if (nif && mac_addr) {
        memcpy(mac_addr, nif->hwaddr, NETIF_MAX_HWADDR_LEN);
        return 0;
    }
    return -1;
}

int netdev_set_ip_info(netif_idx_t nif_idx, tcpip_ip_info_t *ip_info)
{
    netdev_t *ndev = ethernetif_get_netdev(nif_idx);

    if (ndev && ip_info) {
        netifapi_netif_set_addr(netdev2netif(ndev), &ip_info->ip, &ip_info->netmask, &ip_info->gw);
        return 0;
    }
    return -1;
}

int netdev_get_ip_info(netif_idx_t nif_idx, tcpip_ip_info_t *ip_info)
{
    netdev_t *ndev = ethernetif_get_netdev(nif_idx);

    if (ndev && ip_info) {
        memcpy(&ip_info->ip,      &(ndev->nif.ip_addr), sizeof(ip4_addr_t));
        memcpy(&ip_info->netmask, &(ndev->nif.netmask), sizeof(ip4_addr_t));
        memcpy(&ip_info->gw,      &(ndev->nif.gw),      sizeof(ip4_addr_t));
        return 0;
    }
    return -1;
}

void netdev_get_ip_cb_set(netdev_get_ip_cb_t cb)
{
    g_get_ip_cb = cb;
}

netdev_get_ip_cb_t netdev_get_ip_cb_get(void)
{
    return g_get_ip_cb;
}
