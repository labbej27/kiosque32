/* Kiosque 32 : port série pour un modem (voir modem.h).
   Seulement des fonctions de kernel32 présentes depuis Windows 95. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "mini.h"
#include "modem.h"

static HANDLE com = INVALID_HANDLE_VALUE;

/* --- journal de diagnostic (option [modem] trace=1) ---------------------- */
static HANDLE tr = INVALID_HANDLE_VALUE;
static DWORD tr_t0, tr_last = 0xFFFFFFFF;

static void tr_put(const char *s)
{
    DWORD w;
    if (tr != INVALID_HANDLE_VALUE)
        WriteFile(tr, s, (DWORD)strlen(s), &w, NULL);
}

static void tr_num(char *o, unsigned long v)
{
    char t[12];
    int i = 0;
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (i) *o++ = t[--i];
    *o = 0;
}

static void tr_head(const char *what)
{
    char b[24];
    tr_num(b, GetTickCount() - tr_t0);
    tr_put(b);
    tr_put(" ms ");
    tr_put(what);
}

/* octets en hexadécimal, puis lisibles, 16 par ligne */
static void tr_bytes(const char *what, const unsigned char *p, int n)
{
    static const char hx[] = "0123456789ABCDEF";
    char l[80];
    int i, k;
    if (tr == INVALID_HANDLE_VALUE)
        return;
    tr_head(what);
    tr_num(l, (unsigned long)n);
    tr_put(l);
    tr_put(" octets\r\n");
    for (i = 0; i < n; i += 16) {
        char *o = l;
        *o++ = ' '; *o++ = ' ';
        for (k = 0; k < 16; ++k) {
            if (i + k < n) {
                *o++ = hx[p[i + k] >> 4];
                *o++ = hx[p[i + k] & 15];
            } else {
                *o++ = ' '; *o++ = ' ';
            }
            *o++ = ' ';
        }
        *o++ = ' ';
        for (k = 0; k < 16 && i + k < n; ++k) {
            unsigned char c = p[i + k] & 0x7F;
            *o++ = (char)(c >= 0x20 && c < 0x7F ? c : '.');
        }
        *o++ = '\r'; *o++ = '\n'; *o = 0;
        tr_put(l);
    }
}

void modem_trace(const char *path)
{
    if (tr != INVALID_HANDLE_VALUE)
        return;
    tr = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (tr == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(tr, 0, NULL, FILE_END);
    tr_t0 = GetTickCount();
    tr_put("\r\n=== Kiosque 32, journal du modem ===\r\n");
}

/* signaux du port : n'écrit que quand ils changent */
static void tr_status(DWORD s)
{
    if (tr == INVALID_HANDLE_VALUE || s == tr_last)
        return;
    tr_last = s;
    tr_head("signaux :");
    tr_put(s & MS_RLSD_ON ? " CD=1" : " CD=0");
    tr_put(s & MS_CTS_ON ? " CTS=1" : " CTS=0");
    tr_put(s & MS_DSR_ON ? " DSR=1" : " DSR=0");
    tr_put(s & MS_RING_ON ? " RI=1\r\n" : " RI=0\r\n");
}

int modem_open(const char *port, unsigned long speed)
{
    char name[32];
    DCB d;
    COMMTIMEOUTS t;
    modem_close();
    /* « \\.\COM1 » marche aussi pour COM10 et au-delà */
    strcpy(name, "\\\\.\\");
    if (strlen(port) > sizeof(name) - 5)
        return -1;
    strcat(name, port);
    com = CreateFile(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (com == INVALID_HANDLE_VALUE)
        return -1;
    memset(&d, 0, sizeof(d));
    d.DCBlength = sizeof(d);
    if (!GetCommState(com, &d)) {
        modem_close();
        return -2;
    }
    /* Le Minitel parle en 7 bits, parité paire : c'est l'UART qui ajoute et
       retire la parité. Le modem reconnaît ce format sur « AT ». */
    d.BaudRate = speed;
    d.ByteSize = 7;
    d.Parity = EVENPARITY;
    d.StopBits = ONESTOPBIT;
    d.fBinary = TRUE;
    /* Comme le Minitel : un caractère reçu avec une erreur de parité devient
       SUB (0x1A), affiché comme un pavé d'erreur, au lieu d'un autre
       caractère (ou d'un autre code de commande) qui casserait la page. */
    d.fParity = TRUE;
    d.fOutxCtsFlow = TRUE;              /* contrôle de flux matériel RTS/CTS */
    d.fRtsControl = RTS_CONTROL_HANDSHAKE;
    d.fOutxDsrFlow = FALSE;
    d.fDtrControl = DTR_CONTROL_ENABLE;
    d.fDsrSensitivity = FALSE;
    d.fOutX = FALSE;
    d.fInX = FALSE;
    d.fErrorChar = TRUE;
    d.ErrorChar = 0x1A;
    d.fNull = FALSE;
    d.fAbortOnError = FALSE;
    if (!SetCommState(com, &d)) {
        modem_close();
        return -2;
    }
    SetupComm(com, 4096, 1024);
    /* lecture : rend tout de suite ce qui est arrivé ; écriture : 2 s au plus */
    memset(&t, 0, sizeof(t));
    t.ReadIntervalTimeout = MAXDWORD;
    t.WriteTotalTimeoutConstant = 2000;
    SetCommTimeouts(com, &t);
    PurgeComm(com, PURGE_RXCLEAR | PURGE_TXCLEAR);
    if (tr != INVALID_HANDLE_VALUE) {
        char b[16];
        tr_head("ouverture ");
        tr_put(name);
        tr_put(" a ");
        tr_num(b, speed);
        tr_put(b);
        tr_put(" bauds, 7 bits, parite paire, 1 stop, RTS/CTS\r\n");
        modem_carrier();
    }
    return 0;
}

int modem_is_open(void)
{
    return com != INVALID_HANDLE_VALUE;
}

void modem_close(void)
{
    if (com == INVALID_HANDLE_VALUE)
        return;
    EscapeCommFunction(com, CLRDTR);    /* DTR baissé : le modem raccroche */
    Sleep(250);
    if (modem_carrier())                /* modem réglé pour ignorer DTR (AT&D0) */
        modem_escape_hangup();
    CloseHandle(com);
    com = INVALID_HANDLE_VALUE;
    tr_head("port ferme\r\n");
    tr_last = 0xFFFFFFFF;
}

int modem_read(unsigned char *b, int max)
{
    DWORD n = 0, err;
    COMSTAT st;
    if (com == INVALID_HANDLE_VALUE)
        return 0;
    err = 0;
    ClearCommError(com, &err, &st);     /* débloque le port après une erreur de ligne */
    if (err && tr != INVALID_HANDLE_VALUE) {
        tr_head("erreur de ligne :");
        if (err & CE_FRAME) tr_put(" TRAME (vitesse ou format faux ?)");
        if (err & CE_RXPARITY) tr_put(" PARITE");
        if (err & CE_OVERRUN) tr_put(" DEBORDEMENT");
        if (err & CE_RXOVER) tr_put(" TAMPON-PLEIN");
        if (err & CE_BREAK) tr_put(" BREAK");
        tr_put("\r\n");
    }
    if (!ReadFile(com, b, (DWORD)max, &n, NULL))
        return 0;
    if (n)
        tr_bytes("recu ", b, (int)n);
    return (int)n;
}

void modem_write(const unsigned char *p, int n)
{
    DWORD w;
    if (com != INVALID_HANDLE_VALUE && n > 0) {
        w = 0;
        WriteFile(com, p, (DWORD)n, &w, NULL);
        tr_bytes("envoye ", p, n);
        if ((int)w != n && tr != INVALID_HANDLE_VALUE)
            tr_put("  !! ecriture incomplete : CTS bas ?\r\n");
    }
}

int modem_carrier(void)
{
    DWORD s = 0;
    if (com == INVALID_HANDLE_VALUE || !GetCommModemStatus(com, &s))
        return 0;
    tr_status(s);
    return (s & MS_RLSD_ON) != 0;
}

void modem_escape_hangup(void)
{
    if (com == INVALID_HANDLE_VALUE)
        return;
    Sleep(1100);                        /* silence de garde avant « +++ » */
    modem_write((const unsigned char *)"+++", 3);
    Sleep(1100);
    modem_write((const unsigned char *)"ATH\r", 4);
    Sleep(300);
}
