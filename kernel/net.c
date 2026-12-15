// net.c - networking: the Intel e1000 card (QEMU and VirtualBox both emulate
// it), Ethernet, ARP, IPv4, ICMP echo, UDP, DHCP, DNS and a small TCP.
// Everything is polled: net_poll() runs from the window manager loop and from
// any task waiting on the network.
#include "kernel.h"

bool g_net_up;
u32 g_net_ip, g_net_gw, g_net_dns, g_net_mask;
char g_net_status[64] = "no network card";

// ------------------------------------------------------------------ helpers

static u16 bswap16(u16 v) { return (u16)((v >> 8) | (v << 8)); }
static u32 bswap32(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }
#define HTONS(x) bswap16(x)
#define HTONL(x) bswap32(x)

static u16 rd16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
static u32 rd32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static void wr16(u8 *p, u16 v) { p[0] = v >> 8; p[1] = (u8)v; }
static void wr32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static u32 csum_add(u32 sum, const u8 *p, int n) {
    for (int i = 0; i + 1 < n; i += 2) sum += (p[i] << 8) | p[i + 1];
    if (n & 1) sum += p[n - 1] << 8;
    return sum;
}

static u16 csum_fold(u32 sum) {
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}

static void *alloc_aligned(usize n, usize align) {
    u8 *p = kcalloc_sys(n + align);
    return (void *)(((u64)p + align - 1) & ~(u64)(align - 1));
}

// ------------------------------------------------------------------ PCI

static u32 pci_read(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl(0xCFC);
}

static void pci_write(int bus, int dev, int fn, int off, u32 v) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    outl(0xCFC, v);
}

// ------------------------------------------------------------------ e1000

#define E_CTRL  0x0000
#define E_STATUS 0x0008
#define E_EERD  0x0014
#define E_IMC   0x00D8
#define E_RCTL  0x0100
#define E_TCTL  0x0400
#define E_TIPG  0x0410
#define E_RDBAL 0x2800
#define E_RDBAH 0x2804
#define E_RDLEN 0x2808
#define E_RDH   0x2810
#define E_RDT   0x2818
#define E_TDBAL 0x3800
#define E_TDBAH 0x3804
#define E_TDLEN 0x3808
#define E_TDH   0x3810
#define E_TDT   0x3818
#define E_MTA   0x5200
#define E_RAL   0x5400
#define E_RAH   0x5404

#define NRX 32
#define NTX 16
#define BUFSZ 2048

typedef struct __attribute__((packed)) {
    u64 addr;
    u16 len, csum;
    u8 status, errors;
    u16 special;
} RxDesc;

typedef struct __attribute__((packed)) {
    u64 addr;
    u16 len;
    u8 cso, cmd, status, css;
    u16 special;
} TxDesc;

static volatile u8 *mmio;
static RxDesc *rx;
static TxDesc *tx;
static u8 *rxbuf[NRX], *txbuf[NTX];
static int rx_cur, tx_cur;
static u8 mac[6];
static bool have_nic;

static u32 er(u32 reg) { return *(volatile u32 *)(mmio + reg); }
static void ew(u32 reg, u32 v) { *(volatile u32 *)(mmio + reg) = v; }

static u16 eeprom_read(int addr) {
    ew(E_EERD, (addr << 8) | 1);
    for (int i = 0; i < 100000; i++) {
        u32 v = er(E_EERD);
        if (v & 0x10) return (u16)(v >> 16);
    }
    return 0;
}

static bool nic_init(void) {
    static const u16 ids[] = { 0x100E, 0x100F, 0x1004, 0x1009, 0x100C, 0x1015, 0x1019, 0x101E, 0x1026, 0x1076 };
    for (int bus = 0; bus < 8; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) != 0x8086) continue;
            u16 did = id >> 16;
            bool ok = false;
            for (int k = 0; k < COUNT(ids); k++) if (ids[k] == did) ok = true;
            if (!ok) continue;
            u32 bar = pci_read(bus, dev, 0, 0x10);
            if (bar & 1) continue;
            mmio = (volatile u8 *)(u64)(bar & ~0xFu);
            u32 cmd = pci_read(bus, dev, 0, 0x04);
            pci_write(bus, dev, 0, 0x04, cmd | 0x06);       // memory space + bus master
            klog("net: e1000 %04x at %02x:%02x, registers at %p", did, bus, dev, mmio);
            goto found;
        }
    return false;
found:
    ew(E_IMC, 0xFFFFFFFF);
    ew(E_CTRL, er(E_CTRL) | (1u << 26));                    // reset
    for (int i = 0; i < 100000 && (er(E_CTRL) & (1u << 26)); i++) {}
    ew(E_IMC, 0xFFFFFFFF);
    ew(E_CTRL, (er(E_CTRL) | 0x40 | 0x20) & ~0x08);          // link up, auto speed, no reset of link
    u32 ral = er(E_RAL), rah = er(E_RAH);
    if (ral || (rah & 0xFFFF)) {
        for (int i = 0; i < 4; i++) mac[i] = (u8)(ral >> (8 * i));
        mac[4] = (u8)rah;
        mac[5] = (u8)(rah >> 8);
    } else {
        for (int i = 0; i < 3; i++) {
            u16 w = eeprom_read(i);
            mac[i * 2] = (u8)w;
            mac[i * 2 + 1] = (u8)(w >> 8);
        }
        ew(E_RAL, mac[0] | (mac[1] << 8) | (mac[2] << 16) | ((u32)mac[3] << 24));
        ew(E_RAH, mac[4] | (mac[5] << 8) | (1u << 31));
    }
    for (int i = 0; i < 128; i++) ew(E_MTA + i * 4, 0);
    rx = alloc_aligned(sizeof(RxDesc) * NRX, 128);
    tx = alloc_aligned(sizeof(TxDesc) * NTX, 128);
    for (int i = 0; i < NRX; i++) {
        rxbuf[i] = alloc_aligned(BUFSZ, 16);
        rx[i].addr = (u64)rxbuf[i];
        rx[i].status = 0;
    }
    for (int i = 0; i < NTX; i++) {
        txbuf[i] = alloc_aligned(BUFSZ, 16);
        tx[i].addr = (u64)txbuf[i];
        tx[i].status = 1;                                    // free
        tx[i].cmd = 0;
    }
    ew(E_RDBAL, (u32)(u64)rx);
    ew(E_RDBAH, (u32)((u64)rx >> 32));
    ew(E_RDLEN, sizeof(RxDesc) * NRX);
    ew(E_RDH, 0);
    ew(E_RDT, NRX - 1);
    ew(E_RCTL, 0x2 | 0x8000 | 0x4000000);                    // enable, broadcast, strip CRC, 2 KB buffers
    ew(E_TDBAL, (u32)(u64)tx);
    ew(E_TDBAH, (u32)((u64)tx >> 32));
    ew(E_TDLEN, sizeof(TxDesc) * NTX);
    ew(E_TDH, 0);
    ew(E_TDT, 0);
    ew(E_TCTL, 0x2 | 0x8 | (0x10 << 4) | (0x40 << 12));      // enable, pad short packets
    ew(E_TIPG, 0x0060200A);
    klog("net: mac %02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return true;
}

static void nic_send(const u8 *frame, int len) {
    if (!have_nic || len > BUFSZ) return;
    TxDesc *d = &tx[tx_cur];
    for (int i = 0; i < 100000 && !(d->status & 1); i++) {}
    memcpy(txbuf[tx_cur], frame, len);
    d->len = (u16)len;
    d->cmd = 0x01 | 0x02 | 0x08;                             // end of packet, add CRC, report status
    d->status = 0;
    tx_cur = (tx_cur + 1) % NTX;
    ew(E_TDT, tx_cur);
}

// ------------------------------------------------------------------ Ethernet / ARP

typedef struct { u32 ip; u8 mac[6]; u64 when; } ArpEntry;
static ArpEntry arp[16];
static const u8 bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static void eth_send(const u8 *dst, u16 type, const u8 *payload, int len) {
    u8 f[1600];
    if (len > 1500) return;
    memcpy(f, dst, 6);
    memcpy(f + 6, mac, 6);
    wr16(f + 12, type);
    memcpy(f + 14, payload, len);
    nic_send(f, 14 + len);
}

static void arp_learn(u32 ip, const u8 *m) {
    int slot = 0;
    u64 oldest = ~0ull;
    for (int i = 0; i < 16; i++) {
        if (arp[i].ip == ip) { slot = i; break; }
        if (arp[i].when < oldest) { oldest = arp[i].when; slot = i; }
    }
    arp[slot].ip = ip;
    memcpy(arp[slot].mac, m, 6);
    arp[slot].when = g_ticks;
}

static void arp_send(u16 op, const u8 *tmac, u32 tip) {
    u8 p[28];
    wr16(p, 1);
    wr16(p + 2, 0x0800);
    p[4] = 6;
    p[5] = 4;
    wr16(p + 6, op);
    memcpy(p + 8, mac, 6);
    wr32(p + 14, g_net_ip);
    memcpy(p + 18, tmac, 6);
    wr32(p + 24, tip);
    eth_send(op == 1 ? bcast : tmac, 0x0806, p, 28);
}

static void arp_in(const u8 *p, int len) {
    if (len < 28) return;
    u16 op = rd16(p + 6);
    u32 sip = rd32(p + 14), tip = rd32(p + 24);
    if (sip) arp_learn(sip, p + 8);
    if (op == 1 && g_net_ip && tip == g_net_ip) arp_send(2, p + 8, sip);
}

static bool arp_lookup(u32 ip, u8 *out) {
    for (int i = 0; i < 16; i++)
        if (arp[i].ip == ip && arp[i].when) { memcpy(out, arp[i].mac, 6); return true; }
    return false;
}

static bool arp_resolve(u32 ip, u8 *out) {
    if (arp_lookup(ip, out)) return true;
    for (int tries = 0; tries < 4; tries++) {
        static const u8 zero[6];
        arp_send(1, zero, ip);
        u64 end = g_ticks + 400;
        while (g_ticks < end) {
            net_poll();
            if (arp_lookup(ip, out)) return true;
            task_sleep(2);
        }
    }
    return false;
}

// ------------------------------------------------------------------ IPv4

static u16 ip_id;

static bool ip_send(u32 dst, u8 proto, const u8 *payload, int len) {
    if (len > 1480) return false;
    u8 p[1500];
    p[0] = 0x45;
    p[1] = 0;
    wr16(p + 2, (u16)(20 + len));
    wr16(p + 4, ip_id++);
    wr16(p + 6, 0x4000);                     // don't fragment
    p[8] = 64;
    p[9] = proto;
    wr16(p + 10, 0);
    wr32(p + 12, g_net_ip);
    wr32(p + 16, dst);
    wr16(p + 10, csum_fold(csum_add(0, p, 20)));
    memcpy(p + 20, payload, len);
    u8 dmac[6];
    if (dst == 0xFFFFFFFF) memcpy(dmac, bcast, 6);
    else {
        u32 hop = (g_net_mask && (dst & g_net_mask) == (g_net_ip & g_net_mask)) ? dst : g_net_gw;
        if (!arp_resolve(hop, dmac)) return false;
    }
    eth_send(dmac, 0x0800, p, 20 + len);
    return true;
}

static void udp_in(u32 src, const u8 *p, int len);
static void tcp_in(u32 src, const u8 *p, int len);

static void icmp_in(u32 src, const u8 *p, int len) {
    if (len < 8 || p[0] != 8) return;            // echo request -> reply
    u8 m[6];
    u32 hop = (g_net_mask && (src & g_net_mask) == (g_net_ip & g_net_mask)) ? src : g_net_gw;
    if (!arp_lookup(hop, m)) return;             // never block the caller here
    u8 r[1480];
    if (len > (int)sizeof r) return;
    memcpy(r, p, len);
    r[0] = 0;
    wr16(r + 2, 0);
    wr16(r + 2, csum_fold(csum_add(0, r, len)));
    ip_send(src, 1, r, len);
}

static void ip_in(const u8 *p, int len) {
    if (len < 20 || (p[0] >> 4) != 4) return;
    int hl = (p[0] & 15) * 4;
    int total = rd16(p + 2);
    if (total > len || total < hl) return;
    u32 src = rd32(p + 12), dst = rd32(p + 16);
    if (g_net_ip && dst != g_net_ip && dst != 0xFFFFFFFF) return;
    if (rd16(p + 6) & 0x3FFF) return;            // fragments are not supported
    const u8 *d = p + hl;
    int dl = total - hl;
    switch (p[9]) {
    case 1: icmp_in(src, d, dl); break;
    case 17: udp_in(src, d, dl); break;
    case 6: tcp_in(src, d, dl); break;
    }
}

// ------------------------------------------------------------------ UDP / DHCP / DNS

static bool udp_send(u32 dst, u16 sport, u16 dport, const u8 *data, int len) {
    u8 p[1480];
    if (len + 8 > (int)sizeof p) return false;
    wr16(p, sport);
    wr16(p + 2, dport);
    wr16(p + 4, (u16)(8 + len));
    wr16(p + 6, 0);
    memcpy(p + 8, data, len);
    u8 ph[12];
    wr32(ph, g_net_ip);
    wr32(ph + 4, dst);
    ph[8] = 0;
    ph[9] = 17;
    wr16(ph + 10, (u16)(8 + len));
    u16 c = csum_fold(csum_add(csum_add(0, ph, 12), p, 8 + len));
    wr16(p + 6, c ? c : 0xFFFF);
    return ip_send(dst, 17, p, 8 + len);
}

static u32 dhcp_xid;
static u8 dhcp_reply[600];
static int dhcp_reply_len;
static u16 dns_port, dns_id;
static u8 dns_reply[600];
static int dns_reply_len;

static void udp_in(u32 src, const u8 *p, int len) {
    if (len < 8) return;
    u16 dport = rd16(p + 2);
    int dl = MIN(len, rd16(p + 4)) - 8;
    if (dl < 0) return;
    if (dport == 68 && dl >= 240 && rd32(p + 8 + 4) == dhcp_xid) {
        dhcp_reply_len = MIN(dl, (int)sizeof dhcp_reply);
        memcpy(dhcp_reply, p + 8, dhcp_reply_len);
    } else if (dport == dns_port && dl >= 12 && rd16(p + 8) == dns_id) {
        dns_reply_len = MIN(dl, (int)sizeof dns_reply);
        memcpy(dns_reply, p + 8, dns_reply_len);
    }
    (void)src;
}

static int dhcp_build(u8 *b, int type, u32 req_ip, u32 server) {
    memset(b, 0, 300);
    b[0] = 1;
    b[1] = 1;
    b[2] = 6;
    wr32(b + 4, dhcp_xid);
    wr16(b + 10, 0x8000);
    memcpy(b + 28, mac, 6);
    wr32(b + 236, 0x63825363);
    int o = 240;
    b[o++] = 53; b[o++] = 1; b[o++] = (u8)type;
    if (req_ip) { b[o++] = 50; b[o++] = 4; wr32(b + o, req_ip); o += 4; }
    if (server) { b[o++] = 54; b[o++] = 4; wr32(b + o, server); o += 4; }
    b[o++] = 55; b[o++] = 3; b[o++] = 1; b[o++] = 3; b[o++] = 6;
    b[o++] = 12; b[o++] = 8; memcpy(b + o, "ziggurat", 8); o += 8;
    b[o++] = 255;
    return MAX(o, 300);
}

static int dhcp_wait(u32 *yiaddr, u32 *server, u32 *mask, u32 *gw, u32 *dns) {
    u64 end = g_ticks + 3000;
    while (g_ticks < end) {
        net_poll();
        if (dhcp_reply_len) {
            u8 *b = dhcp_reply;
            *yiaddr = rd32(b + 16);
            int type = 0;
            for (int o = 240; o < dhcp_reply_len && b[o] != 255;) {
                if (b[o] == 0) { o++; continue; }
                int code = b[o], l = b[o + 1];
                const u8 *v = b + o + 2;
                if (code == 53) type = v[0];
                else if (code == 54 && l >= 4) *server = rd32(v);
                else if (code == 1 && l >= 4) *mask = rd32(v);
                else if (code == 3 && l >= 4) *gw = rd32(v);
                else if (code == 6 && l >= 4) *dns = rd32(v);
                o += 2 + l;
            }
            dhcp_reply_len = 0;
            return type;
        }
        task_sleep(5);
    }
    return 0;
}

static bool dhcp(void) {
    for (int attempt = 0; attempt < 4; attempt++) {
        dhcp_xid = (u32)k_rand();
        u8 b[320];
        int n = dhcp_build(b, 1, 0, 0);
        g_net_ip = 0;
        udp_send(0xFFFFFFFF, 68, 67, b, n);
        u32 ip = 0, server = 0, mask = 0, gw = 0, dns = 0;
        if (dhcp_wait(&ip, &server, &mask, &gw, &dns) != 2) continue;      // OFFER
        n = dhcp_build(b, 3, ip, server);
        udp_send(0xFFFFFFFF, 68, 67, b, n);
        u32 ip2 = ip;
        if (dhcp_wait(&ip2, &server, &mask, &gw, &dns) != 5) continue;     // ACK
        g_net_ip = ip2;
        g_net_mask = mask ? mask : 0xFFFFFF00;
        g_net_gw = gw;
        g_net_dns = dns ? dns : gw;
        return true;
    }
    return false;
}

typedef struct { char host[64]; u32 ip; u64 when; } DnsEntry;
static DnsEntry dcache[16];

static bool parse_ip(const char *s, u32 *out) {
    u32 v = 0;
    for (int part = 0; part < 4; part++) {
        if (!isdigit(*s)) return false;
        int n = 0;
        while (isdigit(*s)) n = n * 10 + (*s++ - '0');
        if (n > 255) return false;
        v = (v << 8) | n;
        if (part < 3 && *s++ != '.') return false;
    }
    if (*s) return false;
    *out = v;
    return true;
}

static int skip_name(const u8 *b, int len, int o) {
    while (o < len) {
        int l = b[o];
        if (l == 0) return o + 1;
        if ((l & 0xC0) == 0xC0) return o + 2;
        o += l + 1;
    }
    return len;
}

bool net_resolve(const char *host, u32 *ip) {
    if (parse_ip(host, ip)) return true;
    for (int i = 0; i < 16; i++)
        if (dcache[i].when && !strcasecmp(dcache[i].host, host)) { *ip = dcache[i].ip; return true; }
    if (!g_net_up) return false;
    for (int attempt = 0; attempt < 3; attempt++) {
        u8 q[300];
        dns_id = (u16)k_rand();
        dns_port = (u16)(50000 + k_rand() % 10000);
        wr16(q, dns_id);
        wr16(q + 2, 0x0100);
        wr16(q + 4, 1);
        wr16(q + 6, 0);
        wr16(q + 8, 0);
        wr16(q + 10, 0);
        int o = 12;
        const char *s = host;
        while (*s && o < 280) {
            const char *dot = strchr(s, '.');
            int l = dot ? (int)(dot - s) : (int)strlen(s);
            if (l > 63) return false;
            q[o++] = (u8)l;
            memcpy(q + o, s, l);
            o += l;
            s += l + (dot ? 1 : 0);
            if (!dot) break;
        }
        q[o++] = 0;
        wr16(q + o, 1); o += 2;
        wr16(q + o, 1); o += 2;
        dns_reply_len = 0;
        udp_send(g_net_dns, dns_port, 53, q, o);
        u64 end = g_ticks + 2000;
        while (g_ticks < end && !dns_reply_len) {
            net_poll();
            task_sleep(3);
        }
        if (!dns_reply_len) continue;
        u8 *b = dns_reply;
        int len = dns_reply_len, an = rd16(b + 6);
        int p = skip_name(b, len, 12) + 4;
        for (int i = 0; i < an && p + 10 <= len; i++) {
            p = skip_name(b, len, p);
            u16 type = rd16(b + p), rdl = rd16(b + p + 8);
            p += 10;
            if (type == 1 && rdl == 4 && p + 4 <= len) {
                *ip = rd32(b + p);
                int slot = (int)(k_rand() % 16);
                strlcpy(dcache[slot].host, host, sizeof dcache[slot].host);
                dcache[slot].ip = *ip;
                dcache[slot].when = g_ticks;
                return true;
            }
            p += rdl;
        }
        return false;
    }
    return false;
}

// ------------------------------------------------------------------ TCP

#define NSOCK 8
#define RXCAP (256 * 1024)
#define TXCAP (64 * 1024)
#define MSS 1400

enum { T_FREE, T_SYN, T_EST, T_FINWAIT, T_CLOSED };

typedef struct {
    int state;
    u32 rip;
    u16 lport, rport;
    u32 iss, snd_una, snd_nxt, rcv_nxt;
    u16 snd_wnd;
    u8 *rxb;
    int rx_head, rx_len;              // ring
    u8 *txb;
    int tx_len;                       // unacknowledged + unsent bytes, starting at snd_una
    int tx_sent;                      // bytes of txb already sent once
    bool fin_in, rst;
    u64 last_tx;
    int rto;
} Sock;

static Sock socks[NSOCK];

static void tcp_out(Sock *s, u8 flags, const u8 *data, int len, u32 seq) {
    u8 p[1480];
    int hl = (flags & 0x02) ? 24 : 20;
    wr16(p, s->lport);
    wr16(p + 2, s->rport);
    wr32(p + 4, seq);
    wr32(p + 8, (flags & 0x10) ? s->rcv_nxt : 0);
    p[12] = (u8)((hl / 4) << 4);
    p[13] = flags;
    int room = s->rxb ? RXCAP - s->rx_len : 0;
    wr16(p + 14, (u16)MIN(room, 65535));
    wr16(p + 16, 0);
    wr16(p + 18, 0);
    if (flags & 0x02) {
        p[20] = 2; p[21] = 4; wr16(p + 22, MSS);
    }
    if (len) memcpy(p + hl, data, len);
    u8 ph[12];
    wr32(ph, g_net_ip);
    wr32(ph + 4, s->rip);
    ph[8] = 0;
    ph[9] = 6;
    wr16(ph + 10, (u16)(hl + len));
    wr16(p + 16, csum_fold(csum_add(csum_add(0, ph, 12), p, hl + len)));
    ip_send(s->rip, 6, p, hl + len);
}

static void tcp_push(Sock *s) {
    // send data not sent yet, inside the peer's window
    while (s->tx_sent < s->tx_len) {
        int inflight = s->tx_sent;
        if (inflight >= s->snd_wnd && s->snd_wnd) break;
        int n = MIN(MSS, s->tx_len - s->tx_sent);
        tcp_out(s, 0x18, s->txb + s->tx_sent, n, s->snd_una + s->tx_sent);
        s->tx_sent += n;
        s->snd_nxt = s->snd_una + s->tx_sent;
        s->last_tx = g_ticks;
    }
}

static void tcp_in(u32 src, const u8 *p, int len) {
    if (len < 20) return;
    u16 sport = rd16(p), dport = rd16(p + 2);
    u32 seq = rd32(p + 4), ack = rd32(p + 8);
    int hl = (p[12] >> 4) * 4;
    u8 flags = p[13];
    if (hl > len) return;
    Sock *s = NULL;
    for (int i = 0; i < NSOCK; i++)
        if (socks[i].state != T_FREE && socks[i].lport == dport && socks[i].rport == sport && socks[i].rip == src)
            s = &socks[i];
    if (!s) return;
    const u8 *data = p + hl;
    int dl = len - hl;
    if (flags & 0x04) {                       // RST
        s->rst = true;
        s->state = T_CLOSED;
        return;
    }
    if (s->state == T_SYN) {
        if ((flags & 0x12) == 0x12 && ack == s->iss + 1) {
            s->rcv_nxt = seq + 1;
            s->snd_una = ack;
            s->snd_nxt = ack;
            s->snd_wnd = rd16(p + 14);
            s->state = T_EST;
            tcp_out(s, 0x10, NULL, 0, s->snd_nxt);
        }
        return;
    }
    if (flags & 0x10) {
        i32 acked = (i32)(ack - s->snd_una);
        if (acked > 0 && acked <= s->tx_sent) {
            memmove(s->txb, s->txb + acked, s->tx_len - acked);
            s->tx_len -= acked;
            s->tx_sent -= acked;
            s->snd_una = ack;
            s->rto = 1000;
            s->last_tx = g_ticks;
        }
        s->snd_wnd = rd16(p + 14);
    }
    bool need_ack = false;
    if (dl > 0) {
        if (seq == s->rcv_nxt) {
            int room = RXCAP - s->rx_len;
            int n = MIN(dl, room);
            for (int i = 0; i < n; i++) s->rxb[(s->rx_head + s->rx_len + i) % RXCAP] = data[i];
            s->rx_len += n;
            s->rcv_nxt += n;
        }
        need_ack = true;
    }
    if ((flags & 0x01) && seq + dl == s->rcv_nxt && !s->fin_in) {
        s->rcv_nxt++;
        s->fin_in = true;
        need_ack = true;
    }
    if (need_ack) tcp_out(s, 0x10, NULL, 0, s->snd_nxt);
    tcp_push(s);
}

static void tcp_timers(void) {
    for (int i = 0; i < NSOCK; i++) {
        Sock *s = &socks[i];
        if (s->state == T_SYN && g_ticks - s->last_tx > (u64)s->rto) {
            tcp_out(s, 0x02, NULL, 0, s->iss);
            s->last_tx = g_ticks;
            s->rto = MIN(s->rto * 2, 8000);
        } else if (s->state == T_EST && s->tx_sent > 0 && g_ticks - s->last_tx > (u64)s->rto) {
            s->tx_sent = 0;                    // go back and resend everything unacknowledged
            s->rto = MIN(s->rto * 2, 8000);
            tcp_push(s);
        }
    }
}

static void wait_tick(void) {
    net_poll();
    task_sleep(1);
}

int tcp_connect(u32 ip, u16 port, int timeout_ms) {
    if (!g_net_up) return -1;
    Sock *s = NULL;
    int id = -1;
    for (int i = 0; i < NSOCK; i++)
        if (socks[i].state == T_FREE) { s = &socks[i]; id = i; break; }
    if (!s) return -1;
    memset(s, 0, sizeof *s);
    s->rxb = kmalloc_sys(RXCAP);
    s->txb = kmalloc_sys(TXCAP);
    if (!s->rxb || !s->txb) {
        kfree(s->rxb);
        kfree(s->txb);
        return -1;
    }
    s->rip = ip;
    s->rport = port;
    s->lport = (u16)(49152 + k_rand() % 15000);
    s->iss = (u32)k_rand();
    s->snd_una = s->snd_nxt = s->iss;
    s->rto = 1000;
    s->state = T_SYN;
    s->last_tx = g_ticks;
    tcp_out(s, 0x02, NULL, 0, s->iss);
    u64 end = g_ticks + timeout_ms;
    while (g_ticks < end && s->state == T_SYN) wait_tick();
    if (s->state != T_EST) {
        tcp_close(id);
        return -1;
    }
    return id;
}

int tcp_send(int id, const void *data, int len) {
    if (id < 0 || id >= NSOCK) return -1;
    Sock *s = &socks[id];
    const u8 *d = data;
    int done = 0;
    while (done < len) {
        if (s->state != T_EST || s->rst) return -1;
        int room = TXCAP - s->tx_len;
        if (room <= 0) {
            wait_tick();
            continue;
        }
        int n = MIN(room, len - done);
        memcpy(s->txb + s->tx_len, d + done, n);
        s->tx_len += n;
        done += n;
        tcp_push(s);
    }
    return done;
}

int tcp_recv(int id, void *buf, int cap, int timeout_ms) {
    if (id < 0 || id >= NSOCK) return -2;
    Sock *s = &socks[id];
    u64 end = g_ticks + timeout_ms;
    for (;;) {
        if (s->rx_len > 0) {
            int n = MIN(cap, s->rx_len);
            u8 *o = buf;
            for (int i = 0; i < n; i++) o[i] = s->rxb[(s->rx_head + i) % RXCAP];
            int was_full = s->rx_len >= RXCAP - MSS;
            s->rx_head = (s->rx_head + n) % RXCAP;
            s->rx_len -= n;
            if (was_full) tcp_out(s, 0x10, NULL, 0, s->snd_nxt);    // window opened again
            return n;
        }
        if (s->fin_in) return 0;
        if (s->rst || s->state == T_CLOSED || s->state == T_FREE) return -2;
        if (g_ticks >= end) return -1;
        wait_tick();
    }
}

void tcp_close(int id) {
    if (id < 0 || id >= NSOCK) return;
    Sock *s = &socks[id];
    if (s->state == T_EST && !s->rst) tcp_out(s, 0x11, NULL, 0, s->snd_nxt);
    kfree(s->rxb);
    kfree(s->txb);
    memset(s, 0, sizeof *s);
}

// ------------------------------------------------------------------ polling and start-up

void net_poll(void) {
    if (!have_nic) return;
    for (int n = 0; n < NRX; n++) {
        RxDesc *d = &rx[rx_cur];
        if (!(d->status & 1)) break;
        int len = d->len;
        u8 *f = rxbuf[rx_cur];
        if (len >= 14 && (d->status & 2)) {
            u16 type = rd16(f + 12);
            if (type == 0x0806) arp_in(f + 14, len - 14);
            else if (type == 0x0800) ip_in(f + 14, len - 14);
        }
        d->status = 0;
        ew(E_RDT, rx_cur);
        rx_cur = (rx_cur + 1) % NRX;
    }
    tcp_timers();
}

static void net_task(void *arg) {
    (void)arg;
    strlcpy(g_net_status, "asking DHCP for an address", sizeof g_net_status);
    for (int round = 0; round < 3 && !g_net_up; round++) {
        if (dhcp()) {
            g_net_up = true;
            snprintf(g_net_status, sizeof g_net_status, "%u.%u.%u.%u", g_net_ip >> 24, (g_net_ip >> 16) & 255,
                     (g_net_ip >> 8) & 255, g_net_ip & 255);
            klog("net: address %s, gateway %u.%u.%u.%u", g_net_status, g_net_gw >> 24, (g_net_gw >> 16) & 255,
                 (g_net_gw >> 8) & 255, g_net_gw & 255);
            wm_dirty();
            return;
        }
        task_sleep(2000);
    }
    strlcpy(g_net_status, "no DHCP answer", sizeof g_net_status);
    klog("net: DHCP failed");
}

void net_init(void) {
    have_nic = nic_init();
    if (!have_nic) {
        klog("net: no supported network card");
        return;
    }
    strlcpy(g_net_status, "starting", sizeof g_net_status);
    Task *t = task_create("Network", net_task, NULL, NULL, 64 * 1024);
    if (t) t->system = false;
}
