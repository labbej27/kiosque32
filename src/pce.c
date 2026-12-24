/* PCE : procédure de correction d'erreurs du Minitel, en réception.
   Sur une ligne téléphonique, le serveur demande la PCE (ESC : i D) ; le
   Minitel répond par son statut, puis le serveur envoie des blocs de
   17 octets : 15 de données, un CRC sur 7 bits, un NUL. Dans les données,
   NUL, DLE, NACK et SYN sont précédés d'un DLE ; un NUL seul complète le
   bloc. Un bloc faux se redemande par NACK puis 0x40 + numéro (modulo
   16) ; le serveur répond SYN SYN 0x40 + numéro et reprend à ce bloc.
   ESC : j D, dans les blocs, met fin à la PCE.
   Format vérifié sur la passerelle MiniPavi (lib/class.PCE.php). */
#include "pce.h"

#define NUL  0x00
#define DLE  0x10
#define NACK 0x15
#define SYN  0x16

unsigned char pce_on;

static unsigned char blk[17], blk_n;
static unsigned char expect;            /* numéro du prochain bloc, 0-15 */
static unsigned char synced_skip;
static unsigned char synced;            /* 0 : cherche le premier bloc (fenêtre glissante) */
static unsigned char waiting;           /* 0 ; 1 attend SYN ; 2 SYN vu ; 3 SYN SYN vus */
static unsigned char dle;               /* DLE reçu, octet suivant tel quel */
static unsigned char seq;               /* reconnaissance de ESC : i D / ESC : j D */
static unsigned long nack_at;
static void (*pce_out)(const unsigned char *, int);

void pce_reset(void (*out)(const unsigned char *, int))
{
    pce_out = out;
    pce_on = 0;
    seq = 0;
}

static void start(void)
{
    pce_on = 1;
    blk_n = 0;
    expect = 0;
    waiting = 0;
    dle = 0;
    synced = 0;
    synced_skip = 0;
}

/* ESC : i D (début) ou ESC : j D (fin) ; 1 ou 2 quand la séquence est complète */
static int watch(unsigned char c)
{
    static const unsigned char s[4] = { 0x1B, 0x3A, 0, 0x44 };
    static unsigned char kind;
    if (seq == 2 && (c == 0x69 || c == 0x6A)) {
        kind = c;
        seq = 3;
        return 0;
    }
    if (seq != 2 && c == s[seq]) {
        if (++seq == 4) {
            seq = 0;
            return kind == 0x69 ? 1 : 2;
        }
        return 0;
    }
    seq = (c == 0x1B);
    return 0;
}

static unsigned char parity(unsigned char b)
{
    unsigned char p = 0, i;
    for (i = 0; i < 7; ++i)
        p ^= (unsigned char)((b >> i) & 1);
    return p ? (unsigned char)(b | 0x80) : (unsigned char)(b & 0x7F);
}

/* CRC 7 bits (x^7 + x^3 + 1), sur les octets avec leur bit de parité */
static unsigned char crc7(const unsigned char *p)
{
    unsigned char c = 0, i, k;
    for (i = 0; i < 15; ++i) {
        c ^= parity(p[i]);
        for (k = 0; k < 8; ++k)
            c = (unsigned char)((c & 0x80) ? (c << 1) ^ 0x12 : c << 1);
    }
    return (unsigned char)(c >> 1);
}

static int block_ok(void)
{
    return blk[16] == NUL && crc7(blk) == blk[15];
}

static void ask_again(unsigned long now)
{
    unsigned char r[2];
    r[0] = NACK;
    r[1] = (unsigned char)(0x40 + expect);
    if (pce_out)
        pce_out(r, 2);
    waiting = 1;
    nack_at = now;
}

int pce_filter(const unsigned char *in, int n, unsigned char *out, unsigned long now)
{
    int i, o = 0;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)(in[i] & 0x7F);
        if (!pce_on) {
            out[o++] = c;
            if (watch(c) == 1)
                start();                /* la suite arrive en blocs */
            continue;
        }
        if (waiting) {                  /* après NACK : attendre SYN SYN numéro */
            if (c == SYN)
                waiting = waiting < 3 ? (unsigned char)(waiting + 1) : 3;
            else if (waiting == 3 && c >= 0x40 && c <= 0x4F) {
                expect = (unsigned char)(c - 0x40);
                waiting = 0;
                blk_n = 0;
                dle = 0;
            } else
                waiting = 1;
            continue;
        }
        blk[blk_n++] = c;
        if (blk_n < 17)
            continue;
        if (!synced) {
            /* Avant le premier bloc, des octets parasites peuvent précéder
               (un « 0 » chez MiniPavi) : glisser d'un octet plutôt que de
               redemander, au plus 17 fois. */
            if (!block_ok()) {
                if (++synced_skip > 17) {
                    synced = 1;
                    blk_n = 0;
                    ask_again(now);
                } else {
                    int k;
                    for (k = 0; k < 16; ++k)
                        blk[k] = blk[k + 1];
                    blk_n = 16;
                }
                continue;
            }
            synced = 1;
        }
        blk_n = 0;
        if (!block_ok()) {
            ask_again(now);
            continue;
        }
        expect = (unsigned char)((expect + 1) & 15);
        {
            int k, stop = 0;
            for (k = 0; k < 15; ++k) {
                unsigned char d = blk[k];
                if (dle)
                    dle = 0;
                else if (d == DLE) {
                    dle = 1;
                    continue;
                } else if (d == NUL)
                    continue;           /* remplissage */
                out[o++] = d;
                if (watch(d) == 2)
                    stop = 1;           /* le reste du bloc n'est que du remplissage */
            }
            if (stop)
                pce_on = 0;
        }
    }
    return o;
}

void pce_tick(unsigned long now)
{
    /* NACK perdu sur la voie montante : le redemander */
    if (pce_on && waiting && now - nack_at > 1500)
        ask_again(now);
}
