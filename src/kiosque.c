/* Kiosque 32 / Kiosque 16 : terminal Minitel pour Windows, en telnet et en
   WebSocket (ws://).
   (c) 2026 LABBEJ27 - licence MIT.

   Un seul source pour deux programmes :
   - Kiosque 32 (MinGW, i686) : Windows 95, 98, NT 4, 2000, XP et suivants,
     sans bibliothèque C ;
   - Kiosque 16 (Open Watcom, -DKIOSQUE16) : Windows 3.1 avec une pile
     TCP/IP, 95, 98 et les NT 32 bits (2000, XP) qui lancent les programmes
     16 bits.
   Interface Windows de base (user, gdi), réseau Winsock 1.1 en mode
   asynchrone (WSAAsyncSelect). Kiosque 32 sait aussi appeler un service
   par un modem branché sur un port série (V.23, voir modem.c). */
#ifndef KIOSQUE16
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winsock.h>
#include "mini.h"
#include "ids.h"
#include "fb.h"
#include "vdt.h"
#include "proto.h"
#ifndef KIOSQUE16
#define HAVE_MODEM
#include "modem.h"
#include "pce.h"
#endif

#ifdef KIOSQUE16
#define APP_NAME   "Kiosque 16"
#define INI_NAME   "kiosq16.ini"
#define CLASS_NAME "Kiosque16"
#define EXPORT     __export          /* rappels appelés par Windows 3.x */
#define TAB        "  "              /* MessageBox de Windows 3.1 : pas de tabulations */
#define UI_FONT    ANSI_VAR_FONT
#define HOME_TITLE " KIOSQUE 16"
#define HOME_L1    "Version 16 bits : Windows 3.1, 95, 98,"
#define HOME_L2    "NT 4, 2000 et XP 32 bits."
#define ABOUT_OS   "pour Windows 3.1 (avec une pile TCP/IP), 95, 98,\nMe, NT 4, 2000 et XP 32 bits.\n\n"
#define ABOUT_PROTO "Terminal Minitel en telnet et en WebSocket (ws://)\n"
#else
#define APP_NAME   "Kiosque 32"
#define INI_NAME   "kiosque32.ini"
#define CLASS_NAME "Kiosque32"
#define EXPORT
#define TAB        "\t"
#define UI_FONT    DEFAULT_GUI_FONT
#define HOME_TITLE " KIOSQUE 32"
#define HOME_L1    "Telnet, WebSocket et modem, de Windows"
#define HOME_L2    "95 à aujourd'hui."
#define ABOUT_OS   "pour Windows 95, 98, NT 4, 2000, XP et suivants.\n\n"
#define ABOUT_PROTO "Terminal Minitel en telnet, en WebSocket (ws://)\net par modem (V.23)\n"
#endif
#ifndef MAX_PATH
#define MAX_PATH   260
#endif
#ifndef MAKEWORD
#define MAKEWORD(a, b) ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
#endif
#define WM_SOCK    (WM_USER + 101)
#define WM_HOST    (WM_USER + 102)
#define TIMER_TICK 1
#define TIMER_WS   2
#define TIMER_COM  3                   /* lecture du port série */
#define TIMER_DIAL 4                   /* délai de réponse du modem */
#define BAR_H      30
#define MIN_W      640

/* --- carnet d'adresses (le même que Kiosque 64) ------------------------ */
struct site {
    const char *name, *host;
    unsigned int port;
    const char *path;
    int kind;
    int echo;          /* écho local au départ (le serveur peut le changer par PRO3) */
};
static const struct site sites[5] = {
    /* 3611.re et 3615co.de renvoient eux-mêmes les frappes (comme le
       faisait le réseau Transpac) ; HACKER compte sur l'écho du Minitel. */
    { "MiniPAVI", "go.minipavi.fr", 516, "", NET_TELNET, 1 },
    { "LABBEJ27", "minitel.labbej.fr", 8180, "", NET_TELNET, 1 },
    { "3615 co.de", "3615co.de", 80, "/ws", NET_WS, 0 },
    { "3611.re", "3611.re", 80, "/ws", NET_WS, 0 },
    { "HACKER", "mntl.joher.com", 2018, "/", NET_WS, 1 },
};

/* --- état ------------------------------------------------------------ */
enum { ST_HOME, ST_RESOLVING, ST_CONNECTING, ST_HANDSHAKE, ST_DIALING, ST_ONLINE, ST_ENDED };
static int state = ST_HOME;
static HWND hwnd;
static HINSTANCE hinst;
static HWND buttons[9];
static int scale = 2, show_bar = 1, grey = 0;
static int eat_char;                   /* touche qui a servi à quitter l'écran de fin */
static int cur_vis = 1, ticks = 0, cur_row = -1, cur_col = -1;
static char ini_path[MAX_PATH];

static SOCKET sock = INVALID_SOCKET;
static HANDLE host_req;
static char host_buf[MAXGETHOSTSTRUCT];
static char c_host[128], c_path[128], c_label[160];
static unsigned int c_port;
static int c_kind, c_echo = 1, echo_pref = 1;
static char last_addr[200];

static unsigned char outq[8192];
static int outq_len;

#ifdef HAVE_MODEM
/* --- modem ---------------------------------------------------------------
   Réglages (section [modem] du fichier .ini) et conversation AT en cours. */
static char m_port[16], m_number[64], m_init[128];
static unsigned long m_speed;
static int m_step;                     /* commande d'initialisation en cours, -1 : ATDT envoyé */
static char m_cmd[64];                 /* dernière commande envoyée */
static char m_line[96];                /* ligne de réponse en cours */
static int m_line_len, m_dcd_seen, m_nc, m_skip;
#endif

/* --- petites aides ----------------------------------------------------- */

static void put_num(char *q, unsigned long n)
{
    char d[12];
    int i = 0;
    q += strlen(q);
    do { d[i++] = '0' + n % 10; n /= 10; } while (n);
    while (i) *q++ = d[--i];
    *q = 0;
}

static long to_long(const char *s)
{
    long n = 0;
    while (*s >= '0' && *s <= '9' && n < 100000L) n = n * 10 + (*s++ - '0');
    return n;
}

static int starts(const char *s, const char *p)
{
    while (*p) {
        char a = *s++, b = *p++;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (a != b) return 0;
    }
    return 1;
}

/* Caractère Windows-1252 -> octets Vidéotex (SS2 pour les accents).
   Retourne le nombre d'octets, 0 si le caractère n'existe pas. */
static int latin_to_vdt(unsigned char c, unsigned char *o)
{
    static const char from[] = "\xE0\xE2\xE4\xE7\xE8\xE9\xEA\xEB\xEE\xEF\xF4\xF6\xF9\xFB\xFC"
                               "\xC0\xC2\xC4\xC7\xC8\xC9\xCA\xCB\xCE\xCF\xD4\xD6\xD9\xDB\xDC";
    static const char acc[] = "ACHKABCHCHCHACH";
    static const char base[] = "aaaceeeeiioouuu";
    int i;
    if (c >= 0x20 && c < 0x7F) { o[0] = c; return 1; }
    for (i = 0; from[i]; ++i) {
        if ((unsigned char)from[i] == c) {
            int k = i % 15;
            o[0] = 0x19;
            o[1] = 0x40 + (acc[k] - '@');
            o[2] = (i < 15) ? base[k] : base[k] - 32;
            /* SS2 + A grave, B aigu, C circonflexe, H tréma, K cédille */
            return 3;
        }
    }
    switch (c) {
    case 0xA3: o[0] = 0x19; o[1] = 0x23; return 2;   /* £ */
    case 0xB0: o[0] = 0x19; o[1] = 0x30; return 2;   /* ° */
    case 0xB1: o[0] = 0x19; o[1] = 0x31; return 2;   /* ± */
    case 0xF7: o[0] = 0x19; o[1] = 0x38; return 2;   /* ÷ */
    case 0xBC: o[0] = 0x19; o[1] = 0x3C; return 2;   /* ¼ */
    case 0xBD: o[0] = 0x19; o[1] = 0x3D; return 2;   /* ½ */
    case 0xBE: o[0] = 0x19; o[1] = 0x3E; return 2;   /* ¾ */
    case 0x8C: o[0] = 0x19; o[1] = 0x6A; return 2;   /* Œ */
    case 0x9C: o[0] = 0x19; o[1] = 0x7A; return 2;   /* œ */
    }
    return 0;
}

/* Écrit du texte Windows-1252 sur l'écran Minitel. */
static void vtext(const char *s)
{
    unsigned char o[4];
    while (*s) {
        int n = latin_to_vdt((unsigned char)*s++, o);
        vdt_write(o, n);
    }
}

static void vat(int row, int col)       /* col de 1 à 40 */
{
    unsigned char o[3];
    o[0] = 0x1F;
    o[1] = (unsigned char)(0x40 + row);
    o[2] = (unsigned char)(0x40 + col);
    vdt_write(o, 3);
}

static void vesc(unsigned char c)
{
    unsigned char o[2];
    o[0] = 0x1B;
    o[1] = c;
    vdt_write(o, 2);
}

/* Message en rangée 0 (la ligne de service du Minitel). */
static void status(const char *s)
{
    vat(0, 1);
    vtext(s);
    vdt_put(0x18);                      /* efface la fin de la rangée */
    vdt_put(0x0A);                      /* retour à la position d'avant */
}

/* --- fenêtre ------------------------------------------------------------ */

static int screen_w(void) { return FB_W * scale; }
static int client_w(void) { return screen_w() > MIN_W ? screen_w() : MIN_W; }
static int screen_x(void) { return (client_w() - screen_w()) / 2; }

static void invalidate_rows(int r0, int r1)
{
    RECT r;
    r.left = screen_x();
    r.right = r.left + screen_w();
    r.top = r0 * 10 * scale;
    r.bottom = (r1 + 1) * 10 * scale;
    InvalidateRect(hwnd, &r, FALSE);
}

static void flush_screen(void)
{
    if (fb_dirty_top >= 0) {
        invalidate_rows(fb_dirty_top, fb_dirty_bottom);
        fb_dirty_top = fb_dirty_bottom = -1;
    }
    vdt_cursor_update();
    if (vdt_row != cur_row || vdt_col != cur_col) {
        if (cur_row >= 0) invalidate_rows(cur_row, cur_row);
        cur_row = vdt_row;
        cur_col = vdt_col;
        cur_vis = 1;
        invalidate_rows(cur_row, cur_row);
    }
}

static const char *fkey_label[9] = {
    "Sommaire", "Annulation", "Retour", "Répétition", "Guide",
    "Correction", "Suite", "Envoi", "Cnx/Fin"
};
static const char fkey_code[9] = { 'F', 'E', 'B', 'C', 'D', 'G', 'H', 'A', 'I' };

static void layout(void)
{
    RECT r;
    int i, w = client_w(), h = FB_H * scale + (show_bar ? BAR_H : 0);
    r.left = 0; r.top = 0; r.right = w; r.bottom = h;
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, TRUE);
    SetWindowPos(hwnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                 SWP_NOMOVE | SWP_NOZORDER);
    /* le menu peut passer sur deux lignes : on corrige avec la vraie zone */
    GetClientRect(hwnd, &r);
    if (r.bottom != h) {
        RECT wr;
        GetWindowRect(hwnd, &wr);
        SetWindowPos(hwnd, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top + h - r.bottom,
                     SWP_NOMOVE | SWP_NOZORDER);
    }
    for (i = 0; i < 9; ++i) {
        int x0 = 4 + (w - 8) * i / 9, x1 = 4 + (w - 8) * (i + 1) / 9;
        MoveWindow(buttons[i], x0 + 1, FB_H * scale + 3, x1 - x0 - 2, BAR_H - 6, TRUE);
        ShowWindow(buttons[i], show_bar ? SW_SHOW : SW_HIDE);
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

static void update_menu(void)
{
    HMENU m = GetMenu(hwnd);
    int i;
    CheckMenuItem(m, IDC_COLOR, grey ? MF_UNCHECKED : MF_CHECKED);
    CheckMenuItem(m, IDC_GREY, grey ? MF_CHECKED : MF_UNCHECKED);
    for (i = 1; i <= 3; ++i)
        CheckMenuItem(m, IDC_SCALE + i, scale == i ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDC_BAR, show_bar ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDC_ECHO, (state == ST_ONLINE ? vdt_echo : echo_pref) ? MF_CHECKED : MF_UNCHECKED);
    EnableMenuItem(m, IDC_HANGUP, state == ST_HOME ? MF_GRAYED : MF_ENABLED);
}

static void set_title(void)
{
    char t[256];
    strcpy(t, APP_NAME);
    if (state != ST_HOME && state != ST_ENDED) {
        strcat(t, " - ");
        strcat(t, c_label);
    }
    SetWindowText(hwnd, t);
    update_menu();
}

static void save_settings(void)
{
    char n[12];
    n[0] = 0; put_num(n, scale);
    WritePrivateProfileString("kiosque", "taille", n, ini_path);
    n[0] = 0; put_num(n, grey);
    WritePrivateProfileString("kiosque", "gris", n, ini_path);
    n[0] = 0; put_num(n, show_bar);
    WritePrivateProfileString("kiosque", "barre", n, ini_path);
    n[0] = 0; put_num(n, echo_pref);
    WritePrivateProfileString("kiosque", "echo", n, ini_path);
    WritePrivateProfileString("kiosque", "adresse", last_addr, ini_path);
#ifdef HAVE_MODEM
    WritePrivateProfileString("modem", "port", m_port, ini_path);
    WritePrivateProfileString("modem", "numero", m_number, ini_path);
    WritePrivateProfileString("modem", "init", m_init, ini_path);
    n[0] = 0; put_num(n, m_speed);
    WritePrivateProfileString("modem", "vitesse", n, ini_path);
#endif
}

static void load_settings(void)
{
    char *p;
    GetModuleFileName(hinst, ini_path, sizeof(ini_path) - 16);
    p = ini_path + strlen(ini_path);
    while (p > ini_path && p[-1] != '\\') --p;
    strcpy(p, INI_NAME);
    scale = GetPrivateProfileInt("kiosque", "taille", 2, ini_path);
    if (scale < 1 || scale > 3) scale = 2;
    grey = GetPrivateProfileInt("kiosque", "gris", 0, ini_path) != 0;
    echo_pref = GetPrivateProfileInt("kiosque", "echo", 1, ini_path) != 0;
    show_bar = GetPrivateProfileInt("kiosque", "barre", 1, ini_path) != 0;
    GetPrivateProfileString("kiosque", "adresse", "go.minipavi.fr:516", last_addr,
                             sizeof(last_addr), ini_path);
#ifdef HAVE_MODEM
    GetPrivateProfileString("modem", "port", "COM1", m_port, sizeof(m_port), ini_path);
    GetPrivateProfileString("modem", "numero", "", m_number, sizeof(m_number), ini_path);
    GetPrivateProfileString("modem", "init", "ATZ", m_init, sizeof(m_init), ini_path);
    m_speed = (unsigned long)GetPrivateProfileInt("modem", "vitesse", 9600, ini_path);
    if (m_speed < 1200) m_speed = 9600;
    if (GetPrivateProfileInt("modem", "trace", 0, ini_path)) {
        char t[MAX_PATH];
        strcpy(t, ini_path);
        p = t + strlen(t);
        while (p > t && p[-1] != '\\') --p;
        strcpy(p, "modem.log");          /* à côté de l'exécutable */
        modem_trace(t);
    }
#endif
}

/* --- page d'accueil ----------------------------------------------------- */

static void home_page(void)
{
    /* 40 colonnes : pavé en 2-4, nom en 6, protocole en 17, hôte en 24
       (le plus long, minitel.labbej.fr, finit pile en colonne 40). */
    static const char *proto[2] = { "telnet", "ws" };
    int i;
    state = ST_HOME;
    vdt_reset();
    vdt_grey = (unsigned char)grey;
    vdt_put(0x0C);
    /* bandeau bleu */
    for (i = 1; i <= 4; ++i) {
        vat(i, 1);
        vdt_put(0x0E);                  /* semi-graphique : fond en case */
        vesc(0x54);                     /* fond bleu */
        vdt_put(0x20);
        vdt_put(0x12); vdt_put(0x40 + 39);
        vdt_put(0x0F);
    }
    vat(3, 11);
    vesc(0x54); vesc(0x4F); vesc(0x47);  /* fond bleu, double taille, blanc */
    vtext(HOME_TITLE);
    vat(4, 7);
    vesc(0x54); vesc(0x46);
    vtext(" Terminal Minitel pour Windows");
    vat(6, 1);
    vesc(0x46);
    vtext(HOME_L1);
    vat(7, 1);
    vesc(0x46);
    vtext(HOME_L2);
    for (i = 0; i < 5; ++i) {
        char n[2];
        n[0] = (char)('1' + i);
        n[1] = 0;
        vat(9 + 2 * i, 2);
        vesc(0x43); vesc(0x5D);         /* jaune, inversé */
        vtext(" "); vtext(n); vtext(" ");
        vesc(0x5C); vesc(0x47);
        vtext(" ");
        vtext(sites[i].name);
        vat(9 + 2 * i, 17);
        vesc(0x42);
        vtext(proto[sites[i].kind == NET_WS]);
        vat(9 + 2 * i, 24);
        vesc(0x42);
        vtext(sites[i].host);
    }
    vat(19, 2);
    vesc(0x43); vesc(0x5D);
    vtext(" 6 ");
    vesc(0x5C); vesc(0x47);
    vtext(" Autre adresse...");
#ifdef HAVE_MODEM
    vat(21, 2);
    vesc(0x43); vesc(0x5D);
    vtext(" 7 ");
    vesc(0x5C); vesc(0x47);
    vtext(" Modem (téléphone)...");
#endif
    vat(22, 1);
    vesc(0x44);
    vdt_put(0x60); vdt_put(0x12); vdt_put(0x40 + 39);
    vat(23, 2);
    vtext("Tapez le numéro du service.");
    vat(24, 2);
    vesc(0x46);
    vtext("F8 : déconnexion   Menu ? : les touches");
    set_title();
    flush_screen();
}

/* --- réseau --------------------------------------------------------------- */

static void sock_close(void)
{
    if (host_req) {
        WSACancelAsyncRequest(host_req);
        host_req = 0;
    }
    if (sock != INVALID_SOCKET) {
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
    outq_len = 0;
    KillTimer(hwnd, TIMER_WS);
#ifdef HAVE_MODEM
    if (modem_is_open()) {
        KillTimer(hwnd, TIMER_COM);
        KillTimer(hwnd, TIMER_DIAL);
        modem_close();                  /* baisse DTR : le modem raccroche */
    }
#endif
}

static void flush_out(void)
{
    while (outq_len > 0 && sock != INVALID_SOCKET) {
        int n = send(sock, (const char *)outq, outq_len, 0);
        if (n == SOCKET_ERROR)
            return;                     /* WSAEWOULDBLOCK : FD_WRITE suivra */
        memmove(outq, outq + n, outq_len - n);
        outq_len -= n;
    }
}

static void net_out(const unsigned char *p, int n)
{
    if (outq_len + n > (int)sizeof(outq))
        n = (int)sizeof(outq) - outq_len;
    memcpy(outq + outq_len, p, n);
    outq_len += n;
    flush_out();
}

static void sink(unsigned char c)
{
    vdt_put(c);
}

/* Fin de connexion : message en rangée 0, une touche ramène à l'accueil. */
static void ended(const char *msg)
{
    sock_close();
    state = ST_ENDED;
    status(msg);
    set_title();
    flush_screen();
}

static void hang_up(void)
{
    if (state == ST_ONLINE || state == ST_HANDSHAKE) {
        proto_close();
        flush_out();
    }
    sock_close();
    home_page();
}

static void start_connect(unsigned long addr)
{
    struct sockaddr_in sa;
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock == INVALID_SOCKET) {
        ended("Winsock : impossible d'ouvrir une connexion.");
        return;
    }
    WSAAsyncSelect(sock, hwnd, WM_SOCK, FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)c_port);
    sa.sin_addr.s_addr = addr;
    state = ST_CONNECTING;
    if (connect(sock, (struct sockaddr *)&sa, sizeof(sa)) == SOCKET_ERROR
        && WSAGetLastError() != WSAEWOULDBLOCK)
        ended("Connexion refusée.");
}

static void connect_to(const char *host, unsigned int port, const char *path, int kind, int echo)
{
    unsigned long a;
    char m[200];
    if (state != ST_HOME && state != ST_ENDED)
        hang_up();
    if (state == ST_ENDED)
        home_page();
    strcpy(c_host, host);
    strcpy(c_path, path);
    c_port = port;
    c_kind = kind;
    c_echo = echo;
    strcpy(c_label, host);
    strcat(c_label, ":");
    put_num(c_label, port);
    if (kind == NET_WS) {
        strcat(c_label, c_path);
        strcat(c_label, " (WebSocket)");
    } else {
        strcat(c_label, " (telnet)");
    }
    strcpy(m, "Connexion à ");
    strcat(m, c_host);
    strcat(m, "...");
    status(m);
    state = ST_RESOLVING;
    set_title();
    flush_screen();
    a = inet_addr(host);
    if (a != INADDR_NONE) {
        start_connect(a);
        return;
    }
    host_req = WSAAsyncGetHostByName(hwnd, WM_HOST, host, host_buf, sizeof(host_buf));
    if (!host_req)
        ended("Winsock : recherche d'adresse impossible.");
}

static void on_host(LPARAM lp)
{
    struct hostent *h = (struct hostent *)host_buf;
    host_req = 0;
    if (state != ST_RESOLVING)
        return;
    if (WSAGETASYNCERROR(lp) || !h->h_addr_list[0]) {
        ended("Adresse inconnue (DNS).");
        return;
    }
    start_connect(*(unsigned long *)h->h_addr_list[0]);
}

static void after_data(void)
{
    if (vdt_reply_len) {
        proto_send(vdt_reply, vdt_reply_len);
        vdt_reply_len = 0;
    }
    if (vdt_bell) {
        MessageBeep(MB_OK);
        vdt_bell = 0;
    }
    flush_screen();
}

static void on_sock(WPARAM wp, LPARAM lp)
{
    int ev = WSAGETSELECTEVENT(lp), err = WSAGETSELECTERROR(lp);
    if ((SOCKET)wp != sock)
        return;
    switch (ev) {
    case FD_CONNECT:
        if (err) {
            ended("Le serveur ne répond pas.");
            return;
        }
        vdt_reset();
        vdt_grey = (unsigned char)grey;
        vdt_echo = (unsigned char)c_echo;
        flush_screen();
        proto_init(c_kind, sink, net_out, GetTickCount());
        if (c_kind == NET_WS) {
            state = ST_HANDSHAKE;
            proto_ws_open(c_host, c_port, c_path);
            SetTimer(hwnd, TIMER_WS, 8000, NULL);
        } else {
            state = ST_ONLINE;
        }
        set_title();
        return;
    case FD_WRITE:
        flush_out();
        return;
    case FD_READ:
    case FD_CLOSE: {
        static unsigned char b[4096];
        for (;;) {
            int n = recv(sock, (char *)b, sizeof(b), 0);
            if (n <= 0)
                break;
            proto_feed(b, n);
            if (ev == FD_READ)
                break;                  /* Winsock relance FD_READ s'il reste des octets */
        }
        if (state == ST_HANDSHAKE && proto_state == PROTO_OPEN) {
            KillTimer(hwnd, TIMER_WS);
            state = ST_ONLINE;
        }
        after_data();
        if (proto_state == PROTO_REFUSED)
            ended("Le serveur a refusé le WebSocket.");
        else if (ev == FD_CLOSE || proto_state == PROTO_CLOSED)
            ended("Fin de connexion. Une touche : accueil.");
        return;
    }
    }
}

#ifdef HAVE_MODEM
/* --- modem ----------------------------------------------------------------
   Appel : les commandes d'initialisation (séparées par « | »), chacune
   attend OK, puis ATDT<numéro> ; CONNECT met en ligne. En ligne, les
   octets passent tels quels (le port est en 7 bits, parité paire). La fin
   d'appel se voit à la chute de la porteuse (CD), ou à « NO CARRIER »
   pour un modem qui garde CD levé. */

static void modem_out(const unsigned char *p, int n)
{
    modem_write(p, n);
}

/* n-ième commande de m_init ; 0 s'il n'y en a plus. */
static int init_command(int k, char *o, int max)
{
    const char *s = m_init;
    int i = 0;
    while (k > 0 && *s) {
        if (*s++ == '|') --k;
    }
    while (*s == ' ') ++s;
    if (k > 0 || !*s) return 0;
    while (*s && *s != '|' && i < max - 1) o[i++] = *s++;
    while (i > 0 && o[i - 1] == ' ') --i;
    o[i] = 0;
    return i > 0;
}

static void modem_send_cmd(const char *c, UINT wait_ms)
{
    strcpy(m_cmd, c);
    modem_write((const unsigned char *)c, (int)strlen(c));
    modem_write((const unsigned char *)"\r", 1);
    SetTimer(hwnd, TIMER_DIAL, wait_ms, NULL);
}

static void modem_next(void)
{
    char c[64], m[120];
    if (m_step >= 0 && init_command(m_step, c, sizeof(c))) {
        strcpy(m, "Modem ");
        strcat(m, m_port);
        strcat(m, " : ");
        strcat(m, c);
        status(m);
        flush_screen();
        modem_send_cmd(c, 5000);
        return;
    }
    m_step = -1;
    strcpy(c, "ATDT");
    strcat(c, m_number);
    strcpy(m, "Numérotation du ");
    strcat(m, m_number);
    strcat(m, "...");
    status(m);
    flush_screen();
    modem_send_cmd(c, 60000);           /* sonnerie et négociation V.23 */
}

static void modem_online(const char *line)
{
    KillTimer(hwnd, TIMER_DIAL);
    strcat(c_label, " ");
    strcat(c_label, line);
    vdt_reset();
    vdt_grey = (unsigned char)grey;
    vdt_echo = (unsigned char)c_echo;
    proto_init(NET_TCP, sink, modem_out, GetTickCount());
    m_dcd_seen = modem_carrier();
    m_nc = 0;
    m_skip = 1;                         /* fin de la ligne CONNECT */
    pce_reset(modem_out);
    vdt_pce = 0;
    state = ST_ONLINE;
    set_title();
    flush_screen();
}

/* Une ligne de réponse du modem pendant l'appel. */
static void modem_line(const char *l)
{
    char m[120];
    if (!*l || starts(l, "at") || starts(l, "ring"))
        return;                         /* écho de la commande, sonnerie */
    if (starts(l, "ok")) {
        if (m_step >= 0) {
            ++m_step;
            modem_next();
        }
        return;
    }
    if (starts(l, "connect")) {
        modem_online(l);
        return;
    }
    if (starts(l, "busy"))
        ended("Occupé. Une touche : accueil.");
    else if (starts(l, "no dial"))
        ended("Pas de tonalité : vérifiez la ligne.");
    else if (starts(l, "no answer"))
        ended("Pas de réponse. Une touche : accueil.");
    else if (starts(l, "no carrier"))
        ended("Pas de porteuse : le service n'a pas répondu en modem.");
    else if (starts(l, "error")) {
        strcpy(m, "Le modem refuse ");
        strcat(m, m_cmd);
        ended(m);
    }
}

/* Lecture du port, toutes les 50 ms. */
static void modem_poll(void)
{
    static unsigned char b[512];
    static const char nc[] = "NO CARRIER";
    int n, i;
    if (!modem_is_open())
        return;
    n = modem_read(b, sizeof(b));
    for (i = 0; i < n && state == ST_DIALING; ++i) {
        unsigned char c = b[i] & 0x7F;
        if (c == '\r' || c == '\n') {
            m_line[m_line_len] = 0;
            m_line_len = 0;
            modem_line(m_line);
        } else if (c >= 0x20 && m_line_len < (int)sizeof(m_line) - 1) {
            m_line[m_line_len++] = (char)c;
        }
    }
    if (state != ST_ONLINE)
        return;
    if (i < n) {
        int k, j = 0;
        for (k = i; k < n; ++k) {
            unsigned char c = b[k] & 0x7F;
            if (m_skip && (c == '\r' || c == '\n'))
                continue;
            m_skip = 0;
            /* « NO CARRIER » : le modem est revenu en mode commande */
            m_nc = (c == (unsigned char)nc[m_nc]) ? m_nc + 1 : (c == 'N');
            if (!nc[m_nc]) {
                after_data();
                ended("Fin de communication. Une touche : accueil.");
                return;
            }
            b[j++] = c;
        }
        {
            /* tampon séparé : un bloc qui se termine rend d'un coup ses
               15 octets, plus que ce qui vient d'être lu */
            static unsigned char v[sizeof(b) + 16];
            j = pce_filter(b, j, v, GetTickCount());
            vdt_pce = pce_on;
            if (j) {
                proto_feed(v, j);
                after_data();
            }
        }
    }
    pce_tick(GetTickCount());
    if (modem_carrier())
        m_dcd_seen = 1;
    else if (m_dcd_seen)
        ended("Fin de communication. Une touche : accueil.");
}

static void modem_dial(const char *port, const char *number)
{
    int r;
    char m[120];
    if (state != ST_HOME && state != ST_ENDED)
        hang_up();
    if (state == ST_ENDED)
        home_page();
    if (port && *port) {
        strcpy(m_port, port);
    }
    if (number) {
        strcpy(m_number, number);
    }
    if (!m_number[0]) {
        MessageBox(hwnd, "Indiquez le numéro à composer.", APP_NAME, MB_ICONEXCLAMATION);
        return;
    }
    c_echo = echo_pref;
    strcpy(c_label, "modem ");
    strcat(c_label, m_port);
    strcat(c_label, " : ");
    strcat(c_label, m_number);
    r = modem_open(m_port, m_speed);
    if (r) {
        strcpy(m, m_port);
        strcat(m, r == -1 ? " introuvable ou déjà utilisé." : " : réglages refusés.");
        state = ST_ENDED;
        status(m);
        set_title();
        flush_screen();
        return;
    }
    state = ST_DIALING;
    m_step = 0;
    m_line_len = 0;
    set_title();
    SetTimer(hwnd, TIMER_COM, 50, NULL);
    modem_next();
}

/* modem:[COMn:]numéro */
static void modem_address(const char *s)
{
    char port[16], number[64];
    int i = 0;
    const char *c = s;
    while (*c && *c != ':') ++c;
    port[0] = 0;
    if (*c == ':' && starts(s, "com")) {
        while (s < c && i < (int)sizeof(port) - 1) port[i++] = *s++;
        port[i] = 0;
        s = c + 1;
    }
    i = 0;
    while (*s && *s != ' ' && i < (int)sizeof(number) - 1) number[i++] = *s++;
    number[i] = 0;
    modem_dial(port, number);
}

BOOL CALLBACK modem_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDE_PORT, m_port);
        SetDlgItemText(dlg, IDE_NUMBER, m_number);
        SetDlgItemText(dlg, IDE_INIT, m_init);
        SetFocus(GetDlgItem(dlg, IDE_NUMBER));
        SendDlgItemMessage(dlg, IDE_NUMBER, EM_SETSEL, 0, -1);
        return FALSE;                   /* le focus est déjà placé */
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            GetDlgItemText(dlg, IDE_PORT, m_port, sizeof(m_port));
            GetDlgItemText(dlg, IDE_NUMBER, m_number, sizeof(m_number));
            GetDlgItemText(dlg, IDE_INIT, m_init, sizeof(m_init));
            if (!m_port[0]) strcpy(m_port, "COM1");
            save_settings();
            EndDialog(dlg, 1);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(dlg, 0);
            return TRUE;
        }
    }
    return FALSE;
}

static void ask_modem(void)
{
    if (DialogBoxParam(hinst, MAKEINTRESOURCE(IDD_MODEM), hwnd, (DLGPROC)modem_proc, 0) == 1)
        modem_dial(NULL, NULL);
}
#endif

/* Adresse tapée : [telnet://|ws://|tcp://]hôte[:port][/chemin],
   ou modem:[COMn:]numéro (Kiosque 32) */
static void connect_address(const char *s)
{
    char host[128], path[128];
    int kind = NET_TELNET, i = 0;
    long port;
    while (*s == ' ') ++s;
#ifdef HAVE_MODEM
    if (starts(s, "modem:")) {
        modem_address(s + 6);
        return;
    }
#endif
    if (starts(s, "wss://")) {
        MessageBox(hwnd, "Les adresses wss:// (WebSocket chiffré) ne sont pas encore\n"
                          "prises en charge. Essayez ws:// ou telnet.", APP_NAME, MB_ICONINFORMATION);
        return;
    }
    if (starts(s, "ws://")) { kind = NET_WS; s += 5; }
    else if (starts(s, "telnet://")) s += 9;
    else if (starts(s, "tcp://")) { kind = NET_TCP; s += 6; }
    port = (kind == NET_WS) ? 80 : 23;
    while (*s && *s != ':' && *s != '/' && *s != ' ' && i < (int)sizeof(host) - 1)
        host[i++] = *s++;
    host[i] = 0;
    if (*s == ':') {
        ++s;
        port = to_long(s);
        while (*s >= '0' && *s <= '9') ++s;
    }
    i = 0;
    while (*s && *s != ' ' && i < (int)sizeof(path) - 1)
        path[i++] = *s++;
    path[i] = 0;
    if (!host[0] || port <= 0 || port > 65535L) {
        MessageBox(hwnd, "Adresse incomplète.", APP_NAME, MB_ICONEXCLAMATION);
        return;
    }
    connect_to(host, (unsigned int)port, path[0] ? path : "/", kind, echo_pref);
}

BOOL CALLBACK EXPORT address_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDE_ADDRESS, last_addr);
#ifdef KIOSQUE16
        SendDlgItemMessage(dlg, IDE_ADDRESS, EM_SETSEL, 0, MAKELONG(0, 0x7FFF));
#else
        SendDlgItemMessage(dlg, IDE_ADDRESS, EM_SETSEL, 0, -1);
#endif
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            GetDlgItemText(dlg, IDE_ADDRESS, last_addr, sizeof(last_addr));
            save_settings();
            EndDialog(dlg, 1);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(dlg, 0);
            return TRUE;
        }
    }
    return FALSE;
}

static void ask_address(void)
{
    int r;
#ifdef KIOSQUE16
    FARPROC p = MakeProcInstance((FARPROC)address_proc, hinst);
    r = DialogBoxParam(hinst, MAKEINTRESOURCE(IDD_ADDRESS), hwnd, (DLGPROC)p, 0);
    FreeProcInstance(p);
#else
    r = (int)DialogBoxParam(hinst, MAKEINTRESOURCE(IDD_ADDRESS), hwnd, (DLGPROC)address_proc, 0);
#endif
    if (r == 1)
        connect_address(last_addr);
}

/* --- clavier ------------------------------------------------------------- */

static void send_keys(const unsigned char *o, int n)
{
    if (state != ST_ONLINE || n <= 0)
        return;
    proto_send(o, n);
    if (vdt_echo && o[0] != 0x13)
        vdt_write(o, n);
    flush_screen();
}

static void fkey(char code)
{
    unsigned char o[2];
    o[0] = 0x13;                        /* SEP + lettre de la touche de fonction */
    o[1] = (unsigned char)code;
    send_keys(o, 2);
}

static void home_choice(int k)
{
    if (k >= '1' && k <= '5') {
        const struct site *s = &sites[k - '1'];
        connect_to(s->host, s->port, s->path, s->kind, s->echo);
    } else if (k == '6') {
        ask_address();
    }
#ifdef HAVE_MODEM
    else if (k == '7') {
        ask_modem();
    }
#endif
}

static int on_keydown(WPARAM vk)
{
    eat_char = 0;
    if (state == ST_ENDED && vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU) {
        home_page();
        eat_char = 1;
        return 1;
    }
    if (vk == VK_F8) {
        if (state != ST_HOME)
            hang_up();
        return 1;
    }
    if (state != ST_ONLINE)
        return 0;
    switch (vk) {
    case VK_F1: fkey('F'); return 1;    /* Sommaire */
    case VK_F2: fkey('D'); return 1;    /* Guide */
    case VK_F3: fkey('B'); return 1;    /* Retour */
    case VK_F4: fkey('C'); return 1;    /* Répétition */
    case VK_F5: fkey('H'); return 1;    /* Suite */
    case VK_F6: fkey('E'); return 1;    /* Annulation */
    case VK_F7: fkey('I'); return 1;    /* Connexion/Fin (avec Maj sur un Minitel) */
    case VK_RETURN: fkey('A'); return 1;/* Envoi */
    case VK_BACK: fkey('G'); return 1;  /* Correction */
    case VK_ESCAPE: fkey('E'); return 1;/* Annulation */
    case VK_DOWN: fkey('H'); return 1;  /* Suite */
    case VK_UP: fkey('B'); return 1;    /* Retour */
    case VK_LEFT: fkey('F'); return 1;  /* Sommaire */
    case VK_RIGHT: fkey('C'); return 1; /* Répétition */
    }
    return 0;
}

static void on_char(unsigned char c)
{
    unsigned char o[4];
    int n;
    if (eat_char) {
        eat_char = 0;
        return;
    }
    if (state == ST_HOME) {
        home_choice(c);
        return;
    }
    if (state != ST_ONLINE || c < 0x20)
        return;
    /* Le Minitel tape en majuscules tant que le serveur n'a pas demandé
       les minuscules (PRO2 iE) : Maj inverse la casse, comme sur le clavier
       du Minitel. */
    if (!vdt_lower) {
        if (c >= 'a' && c <= 'z') c -= 32;
        else if (c >= 'A' && c <= 'Z') c += 32;
    }
    n = latin_to_vdt(c, o);
    send_keys(o, n);
}

/* --- dessin ---------------------------------------------------------------- */

#ifndef FB_4BPP
static unsigned char dib[FB_H][FB_W];
#endif

static void paint(HDC dc)
{
    static const unsigned char rgb[16][3] = {
        {0,0,0},{255,0,0},{0,255,0},{255,255,0},{0,0,255},{255,0,255},{0,255,255},{255,255,255},
        /* niveaux de gris du Minitel : bleu 40 %, rouge 50 %, magenta 60 %,
           vert 70 %, cyan 80 %, jaune 90 % */
        {0,0,0},{128,128,128},{178,178,178},{230,230,230},{102,102,102},{153,153,153},{204,204,204},{255,255,255},
    };
    struct { BITMAPINFOHEADER h; RGBQUAD c[16]; } bi;
    RECT r;
    int y, x0 = screen_x();
    HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
    for (y = 0; y < 16; ++y) {
        bi.c[y].rgbRed = rgb[y][0];
        bi.c[y].rgbGreen = rgb[y][1];
        bi.c[y].rgbBlue = rgb[y][2];
        bi.c[y].rgbReserved = 0;
    }
    memset(&bi.h, 0, sizeof(bi.h));
    bi.h.biSize = sizeof(bi.h);
    bi.h.biWidth = FB_W;
    bi.h.biHeight = FB_H;               /* image de bas en haut : la forme sûre */
    bi.h.biPlanes = 1;
#ifdef FB_4BPP
    bi.h.biBitCount = 4;                /* fb est déjà rangé de bas en haut */
#else
    bi.h.biBitCount = 8;
#endif
    bi.h.biCompression = BI_RGB;
    bi.h.biClrUsed = 16;
#ifdef FB_4BPP
    StretchDIBits(dc, x0, 0, screen_w(), FB_H * scale, 0, 0, FB_W, FB_H,
                  (void FAR *)fb, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS, SRCCOPY);
#else
    for (y = 0; y < FB_H; ++y)
        memcpy(dib[FB_H - 1 - y], fb[y], FB_W);
    StretchDIBits(dc, x0, 0, screen_w(), FB_H * scale, 0, 0, FB_W, FB_H,
                  dib, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
#endif
    /* curseur : pavé inversé, clignotant */
    if (state == ST_ONLINE && vdt_cursor_on && cur_vis && cur_row >= 0) {
        r.left = x0 + cur_col * 8 * scale;
        r.top = cur_row * 10 * scale;
        r.right = r.left + 8 * scale;
        r.bottom = r.top + 10 * scale;
        InvertRect(dc, &r);
    }
    /* marges noires et fond de la barre */
    if (x0 > 0) {
        r.left = 0; r.top = 0; r.right = x0; r.bottom = FB_H * scale;
        FillRect(dc, &r, black);
        r.left = x0 + screen_w(); r.right = client_w();
        FillRect(dc, &r, black);
    }
    if (show_bar) {
        /* Vrai pinceau : (HBRUSH)(COLOR_BTNFACE + 1) ne marche dans FillRect
           qu'à partir de Windows 95/NT ; sous Windows 3.1 rien n'est peint. */
        HBRUSH face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
        r.left = 0; r.top = FB_H * scale; r.right = client_w(); r.bottom = r.top + BAR_H;
        FillRect(dc, &r, face);
        DeleteObject(face);
    }
}

/* --- messages -------------------------------------------------------------- */

static const char keys_help[] =
    "Touches du Minitel :\n\n"
    "Entrée" TAB "Envoi\n"
    "Retour arrière" TAB "Correction\n"
    "Échap" TAB "Annulation\n"
    "F1 ou flèche gauche" TAB "Sommaire\n"
    "F2" TAB "Guide\n"
    "F3 ou flèche haut" TAB "Retour\n"
    "F4 ou flèche droite" TAB "Répétition\n"
    "F5 ou flèche bas" TAB "Suite\n"
    "F6" TAB "Annulation\n"
    "F7" TAB "Connexion/Fin (Maj + Cnx/Fin)\n"
    "F8" TAB "Déconnexion\n\n"
    "Comme sur un Minitel, les lettres sortent en majuscules tant que le\n"
    "service n'a pas choisi les minuscules ; Maj inverse la casse.\n"
    "Les lettres accentuées sont envoyées telles quelles.";

static void command(int id)
{
    if (id >= IDC_FKEY && id < IDC_FKEY + 9) {
        if (state == ST_ONLINE)
            fkey(fkey_code[id - IDC_FKEY]);
        else if (state == ST_ENDED)
            home_page();
        SetFocus(hwnd);
        return;
    }
    if (id >= IDC_SITE && id < IDC_SITE + 5) {
        const struct site *s = &sites[id - IDC_SITE];
        connect_to(s->host, s->port, s->path, s->kind, s->echo);
        return;
    }
    if (id >= IDC_SCALE + 1 && id <= IDC_SCALE + 3) {
        scale = id - IDC_SCALE;
        save_settings();
        update_menu();
        layout();
        return;
    }
    switch (id) {
    case IDC_OTHER: ask_address(); break;
#ifdef HAVE_MODEM
    case IDC_MODEM: ask_modem(); break;
#endif
    case IDC_HANGUP: if (state != ST_HOME) hang_up(); break;
    case IDC_QUIT: DestroyWindow(hwnd); break;
    case IDC_COLOR:
    case IDC_GREY:
        grey = id == IDC_GREY;
        vdt_grey = (unsigned char)grey;
        vdt_redraw();
        save_settings();
        update_menu();
        flush_screen();
        InvalidateRect(hwnd, NULL, FALSE);
        break;
    case IDC_ECHO:
        /* en ligne : change l'écho de la session ; sinon, le réglage des
           « autres adresses » */
        if (state == ST_ONLINE) {
            vdt_echo = !vdt_echo;
        } else {
            echo_pref = !echo_pref;
            save_settings();
        }
        update_menu();
        break;
    case IDC_BAR:
        show_bar = !show_bar;
        save_settings();
        update_menu();
        layout();
        break;
    case IDC_KEYS:
        MessageBox(hwnd, keys_help, APP_NAME, MB_ICONINFORMATION);
        break;
    case IDC_ABOUT:
        MessageBox(hwnd,
            APP_NAME ", version 0.1.6\n"
            ABOUT_PROTO
            ABOUT_OS
            "(c) 2026 LABBEJ27 - licence MIT\n"
            "Police : unscii de viznut (domaine public).\n\n"
            "« Minitel » est une marque d'Orange ; " APP_NAME "\n"
            "n'est pas lié à Orange.",
            APP_NAME, MB_ICONINFORMATION);
        break;
    }
}

LRESULT CALLBACK EXPORT wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        int i;
        HFONT f = (HFONT)GetStockObject(UI_FONT);
        for (i = 0; i < 9; ++i) {
            buttons[i] = CreateWindow("BUTTON", fkey_label[i],
                                       WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                       0, 0, 10, 10, h, (HMENU)(UINT)(IDC_FKEY + i), hinst, NULL);
            SendMessage(buttons[i], WM_SETFONT, (WPARAM)f, 0);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
        if (on_keydown(wp))
            return 0;
        break;
    case WM_CHAR:
        on_char((unsigned char)wp);
        return 0;
    case WM_COMMAND:
        command(LOWORD(wp));
        return 0;
    case WM_TIMER:
        if (wp == TIMER_WS) {
            KillTimer(h, TIMER_WS);
            if (state == ST_HANDSHAKE)
                ended("Le serveur WebSocket ne répond pas.");
#ifdef HAVE_MODEM
        } else if (wp == TIMER_COM) {
            modem_poll();
        } else if (wp == TIMER_DIAL) {
            KillTimer(h, TIMER_DIAL);
            if (state == ST_DIALING)
                ended(m_step >= 0 ? "Le modem ne répond pas : vérifiez le port et le câble."
                                  : "Pas de connexion : le service n'a pas répondu.");
#endif
        } else if (wp == TIMER_TICK) {
            ++ticks;
            if (ticks % 5 == 0) {       /* curseur : 0,5 s */
                cur_vis ^= 1;
                if (cur_row >= 0 && vdt_cursor_on && state == ST_ONLINE)
                    invalidate_rows(cur_row, cur_row);
            }
            if (ticks % 6 == 0) {       /* attributs clignotants : 0,6 s */
                vdt_blink_tick();
                flush_screen();
            }
        }
        return 0;
    case WM_SOCK:
        on_sock(wp, lp);
        return 0;
    case WM_HOST:
        on_host(lp);
        return 0;
    case WM_INITMENUPOPUP:
        update_menu();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE)
            SetFocus(h);
        return 0;
    case WM_DESTROY:
        if (state == ST_ONLINE)
            proto_close();
        flush_out();
        sock_close();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* --- démarrage --------------------------------------------------------------- */

static int run(const char *cmd)
{
    WNDCLASS wc;
    WSADATA wsa;
    MSG m;
    if (WSAStartup(MAKEWORD(1, 1), &wsa)) {
        MessageBox(NULL, "Winsock (réseau TCP/IP) n'est pas installé.", APP_NAME, MB_ICONSTOP);
        return 1;
    }
    load_settings();
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hIcon = LoadIcon(hinst, MAKEINTRESOURCE(IDI_KIOSQUE));
    wc.hCursor = LoadCursor(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszMenuName = MAKEINTRESOURCE(IDM_MAIN);
    wc.lpszClassName = CLASS_NAME;
    RegisterClass(&wc);                 /* sous Windows 3.x, échoue sans gravité si déjà fait */
    hwnd = CreateWindow(CLASS_NAME, APP_NAME,
                         WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                         CW_USEDEFAULT, CW_USEDEFAULT, 660, 580, NULL, NULL, hinst, NULL);
    layout();
    home_page();
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    SetTimer(hwnd, TIMER_TICK, 100, NULL);

    /* kiosque32.exe [adresse] : connexion directe */
    while (*cmd == ' ') ++cmd;
    if (*cmd)
        connect_address(cmd);

    while (GetMessage(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    WSACleanup();
    return 0;
}

#ifdef KIOSQUE16
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev; (void)show;
    hinst = inst;
    return run(cmd);
}
#else
/* Point d'entrée du programme (pas de bibliothèque C, donc pas de WinMain). */
void entry(void)
{
    const char *cmd = GetCommandLine();
    hinst = GetModuleHandle(NULL);
    if (*cmd == '"') { ++cmd; while (*cmd && *cmd != '"') ++cmd; if (*cmd) ++cmd; }
    else while (*cmd && *cmd != ' ') ++cmd;
    ExitProcess((UINT)run(cmd));
}
#endif
