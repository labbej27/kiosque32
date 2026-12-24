/* Kiosque 32 : décodeur Vidéotex (repris de Kiosque 64).
   Écrit d'après la spécification Télétel (STUM1B) ; le modèle des zones
   d'attributs suit le comportement des Minitel :
   - en mode texte (G0), fond, soulignement et masquage sont des attributs
     « série » : ils attendent un délimiteur (une espace) pour s'appliquer,
     et valent jusqu'au délimiteur suivant sur la rangée ;
   - en mode semi-graphique (G1), le fond s'applique case par case. */
#include "mini.h"
#include "fb.h"
#include "font.h"
#include "vdt.h"

/* --- mémoire écran : 25 rangées de 40 cases ------------------------- */
#define NCELLS 1000
static unsigned char vch[NCELLS];     /* caractère G0 (0-127) ou motif G1 (0-63) */
static unsigned char vat[NCELLS];     /* couleur, inversion, clignotement, type */
static unsigned char vbg[NCELLS];     /* fond, masquage, soulignement de zone */
static unsigned char vsz[NCELLS];     /* taille et partie (drapeaux de draw_cell) */

#define A_FG    0x07
#define A_INV   0x08
#define A_BLINK 0x10
#define A_TYPE  0x60
#define A_SEP   0x80
#define T_CHAR  0x00
#define T_DELIM 0x20
#define T_MOS   0x40
#define T_G1L   0x60                   /* lettre en mode G1 */

#define B_BG    0x07
#define B_MASK  0x08
#define B_ZUL   0x10


static const unsigned int rowoff[25] = {
    0, 40, 80, 120, 160, 200, 240, 280, 320, 360, 400, 440, 480, 520,
    560, 600, 640, 680, 720, 760, 800, 840, 880, 920, 960
};

/* Couleurs Minitel (noir, rouge, vert, jaune, bleu, magenta, cyan, blanc) :
   index 0-7 de la palette, ou 8-15 pour les niveaux de gris. */
#define PAL(c) ((unsigned char)((c) | (vdt_grey ? 8 : 0)))
static const unsigned char blank[10] = { 0 };

unsigned char vdt_reply[8];
unsigned char vdt_reply_len;
unsigned char vdt_lower;
unsigned char vdt_pce;
unsigned char vdt_echo;
unsigned char vdt_cursor_on;
unsigned char vdt_grey;
unsigned char vdt_bell;
unsigned char vdt_row, vdt_col;

/* --- état courant ---------------------------------------------------- */
static unsigned char row, col;        /* curseur : rangée 0-24, colonne 0-39 */
static unsigned char fg, bg, inv, blink, size, sep, g1, ul, mask;
static unsigned char w_bg, w_ul, w_mask;   /* attributs série en attente, 0xFF = aucun */
static unsigned char last_char;
static unsigned char page_mode;
static unsigned char global_mask;
static unsigned char blink_phase;

static struct {                       /* sauvegarde en entrant en rangée 0 */
    unsigned char row, col, fg, bg, inv, blink, size, sep, g1, ul, mask;
    unsigned char w_bg, w_ul, w_mask;
} saved;

static void reset_attr(void)
{
    fg = 7; bg = 0; inv = 0; blink = 0; size = 0; sep = 0; g1 = 0;
    ul = 0; mask = 0;
    w_bg = w_ul = w_mask = 0xFF;
}

static void save_state(void)
{
    saved.row = row; saved.col = col; saved.fg = fg; saved.bg = bg;
    saved.inv = inv; saved.blink = blink; saved.size = size; saved.sep = sep;
    saved.g1 = g1; saved.ul = ul; saved.mask = mask;
    saved.w_bg = w_bg; saved.w_ul = w_ul; saved.w_mask = w_mask;
}

static void restore_state(void)
{
    row = saved.row; col = saved.col; fg = saved.fg; bg = saved.bg;
    inv = saved.inv; blink = saved.blink; size = saved.size; sep = saved.sep;
    g1 = saved.g1; ul = saved.ul; mask = saved.mask;
    w_bg = saved.w_bg; w_ul = saved.w_ul; w_mask = saved.w_mask;
}


/* --- DRCS : jeux de caractères redéfinis par le serveur --------------
   US # sp sp sp B|C I : on va redéfinir G'0 (lettres) ou G'1 (mosaïques) ;
   US # c 0 : premier caractère redéfini (c), puis pour chaque caractère
   jusqu'à 14 « sextets » (0x40-0x7F, 6 bits chacun, 8x10 points) terminés
   par 0x30 ; un US termine le chargement.
   ESC ( sp B / ESC ( @ : G0 pris dans G'0 / G0 normal ;
   ESC ) sp C / ESC ) c : G1 pris dans G'1 / G1 normal.
   Les caractères 0x21 à 0x7E sont redéfinissables ; dans vch, un caractère
   redéfini est noté 0x80 | (code - 0x21). */
#define DRCS_N 94
#define DRCS_H 10
static unsigned char drcs[2][DRCS_N * DRCS_H];
static unsigned char drcs_use0, drcs_use1;   /* G0 / G1 remplacés par G'0 / G'1 */
static unsigned char drcs_set, drcs_chr, drcs_n, drcs_sx[14];
static unsigned char desig;                  /* 0x28 (G0) ou 0x29 (G1) */
static unsigned char no_drcs;                /* caractère obtenu par SS2 */

static void drcs_define(void)
{
    unsigned char r[10], i, j;
    unsigned char *d;
    for (i = drcs_n; i < 14; ++i)
        drcs_sx[i] = 0;
    /* 4 sextets -> 3 octets */
    for (i = 0, j = 0; i < 9; i += 3, j += 4) {
        r[i] = (drcs_sx[j] << 2) | (drcs_sx[j + 1] >> 4);
        r[i + 1] = (drcs_sx[j + 1] << 4) | (drcs_sx[j + 2] >> 2);
        r[i + 2] = (drcs_sx[j + 2] << 6) | drcs_sx[j + 3];
    }
    r[9] = (drcs_sx[12] << 2) | (drcs_sx[13] >> 4);
    if (drcs_chr >= 0x21 && drcs_chr <= 0x7E) {
    d = drcs[drcs_set] + (drcs_chr - 0x21) * DRCS_H;
    for (i = 0; i < 10; ++i)
        d[i] = r[i];
    }
    ++drcs_chr;
    drcs_n = 0;
}

/* --- rendu ---------------------------------------------------------- */

/* Zone en vigueur juste avant la case zc_idx : fond, soulignement, masque.
   Gardée en cache pour l'écriture séquentielle. */
static unsigned int zc_idx = 0xFFFF;
static unsigned char z_bg, z_ul, z_mask;

static void zone_scan(unsigned int idx, unsigned char c)
{
    unsigned int j = idx;
    unsigned int start = idx - c;
    unsigned char t, found = 0;
    z_bg = 0; z_ul = 0; z_mask = 0;
    while (j > start) {
        --j;
        t = vat[j] & A_TYPE;
        if (t == T_CHAR)
            continue;
        if (!found) {
            found = 1;
            z_bg = vbg[j] & B_BG;
            if (t != T_DELIM)
                continue;          /* semi-graphique : chercher le masque plus loin */
            z_ul = vbg[j] & B_ZUL;
        }
        if (t == T_DELIM) {
            z_mask = vbg[j] & B_MASK;
            break;
        }
    }
    zc_idx = idx;
}

static unsigned char r_row, r_col;
static unsigned int r_idx;

/* Dessine la case (r_row, r_col), d'indice r_idx. */
static void render(void)
{
    unsigned char at = vat[r_idx], b = vbg[r_idx], t = at & A_TYPE;
    unsigned char f, k;
    const unsigned char *dc_src;
    unsigned char dc_flags;

    if (zc_idx != r_idx)
        zone_scan(r_idx, r_col);
    f = at & A_FG;
    if (t == T_MOS) {
        dc_src = (vch[r_idx] & 0x80) ? drcs[1] + (vch[r_idx] & 0x7F) * DRCS_H
               : ((at & A_SEP) ? font_g1s : font_g1) + (vch[r_idx] * 10);
        dc_flags = 0;
        k = b & B_BG;
    } else if (t == T_G1L) {
        dc_src = (vch[r_idx] & 0x80) ? drcs[0] + (vch[r_idx] & 0x7F) * DRCS_H
                                  : font_g0 + (vch[r_idx] * 10);
        dc_flags = 0;
        k = b & B_BG;
    } else {
        k = (t == T_DELIM) ? (b & B_BG) : z_bg;
        dc_src = (vch[r_idx] & 0x80) ? drcs[0] + (vch[r_idx] & 0x7F) * DRCS_H
                                  : font_g0 + (vch[r_idx] * 10);
        /* un délimiteur n'est souligné que si le soulignement continue
           des deux côtés : l'espace qui ouvre ou ferme une zone soulignée
           ne l'est pas, comme sur un Minitel */
        dc_flags = vsz[r_idx] | ((t == T_DELIM ? (z_ul && (b & B_ZUL)) : z_ul) ? F_UL : 0);
        if (z_mask && global_mask)
            dc_src = blank;
        if (at & A_INV) {
            unsigned char x = f; f = k; k = x;
        }
    }
    if ((at & A_BLINK) && blink_phase)
        dc_src = blank;
    fb_cell(r_row, r_col, dc_src, dc_flags, PAL(f), PAL(k));

    /* zone pour la case suivante */
    if (t == T_DELIM) {
        z_bg = b & B_BG; z_ul = b & B_ZUL; z_mask = b & B_MASK;
    } else if (t != T_CHAR) {
        z_bg = b & B_BG; z_ul = 0;
    }
    zc_idx = (r_col == 39) ? 0xFFFF : r_idx + 1;
}

/* Effet d'une case sur la zone qui suit (0 = transparente). */
static unsigned char zone_key(unsigned int idx)
{
    unsigned char t = vat[idx] & A_TYPE;
    if (t == T_CHAR)
        return 0;
    if (t == T_DELIM)
        return 0x80 | (vbg[idx] & (B_BG | B_MASK | B_ZUL));
    return 0x40 | (vbg[idx] & B_BG);
}

/* Redessine les caractères qui suivent (r_row, r_col) jusqu'à la prochaine
   case qui définit une zone. */
static void refresh_after(void)
{
    unsigned char rr = r_row, cc = r_col;
    unsigned int ii = r_idx;
    while (r_col < 39) {
        ++r_col;
        ++r_idx;
        if ((vat[r_idx] & A_TYPE) != T_CHAR)
            break;
        render();
    }
    r_row = rr; r_col = cc; r_idx = ii;
}

/* Pose une case et la dessine, avec mise à jour des zones voisines. */
static void put_cell(unsigned char rr, unsigned char cc, unsigned char ch,
                     unsigned char at, unsigned char b, unsigned char sz)
{
    unsigned char before;
    if (rr > 24 || cc > 39)
        return;
    r_row = rr; r_col = cc; r_idx = rowoff[rr] + cc;
    before = zone_key(r_idx);
    vch[r_idx] = ch; vat[r_idx] = at; vbg[r_idx] = b; vsz[r_idx] = sz;
    render();
    if (zone_key(r_idx) != before)
        refresh_after();
}

static void clear_cells(unsigned int from, unsigned int n)
{
    memset(vch + from, 0, n);
    memset(vat + from, 7 | T_MOS, n);
    memset(vbg + from, 0, n);
    memset(vsz + from, 0, n);
    zc_idx = 0xFFFF;
}

static void clear_rows(unsigned char first, unsigned char count)
{
    clear_cells(rowoff[first], count * 40);
    fb_clear_rows(first, count, PAL(0));
}

/* Efface les cases [from, to] d'une même rangée (redessinées). */
static void clear_span(unsigned char rr, unsigned char c0, unsigned char c1)
{
    unsigned int i = rowoff[rr] + c0;
    clear_cells(i, c1 - c0 + 1);
    for (r_row = rr, r_col = c0, r_idx = i; r_col <= c1; ++r_col, ++r_idx)
        render();
    zc_idx = 0xFFFF;
    r_col = c1;
    r_idx = rowoff[rr] + c1;
    refresh_after();
}

static void redraw_row(unsigned char rr)
{
    zc_idx = 0xFFFF;
    for (r_row = rr, r_col = 0, r_idx = rowoff[rr]; r_col < 40; ++r_col, ++r_idx)
        render();
}

/* Défilement des rangées first..last d'une rangée vers le haut (up=1) ou
   vers le bas. */
static void scroll(unsigned char first, unsigned char last, unsigned char up)
{
    unsigned int a = rowoff[first], n = rowoff[last] - a;
    unsigned char r;
    if (up) {
        memmove(vch + a, vch + a + 40, n);
        memmove(vat + a, vat + a + 40, n);
        memmove(vbg + a, vbg + a + 40, n);
        memmove(vsz + a, vsz + a + 40, n);
        for (r = first; r < last; ++r)
            fb_copy_row(r + 1, r);
        clear_rows(last, 1);
    } else {
        memmove(vch + a + 40, vch + a, n);
        memmove(vat + a + 40, vat + a, n);
        memmove(vbg + a + 40, vbg + a, n);
        memmove(vsz + a + 40, vsz + a, n);
        for (r = last; r > first; --r)
            fb_copy_row(r - 1, r);
        clear_rows(first, 1);
    }
    zc_idx = 0xFFFF;
}

/* --- curseur -------------------------------------------------------- */

static void cursor_down(void)
{
    if (row == 0) {
        restore_state();
        return;
    }
    if (++row > 24) {
        if (page_mode) {
            row = 1;
        } else {
            row = 24;
            scroll(1, 24, 1);
        }
    }
}

static void cursor_up(void)
{
    if (row == 0)
        return;
    if (--row == 0) {
        if (page_mode) {
            row = 24;
        } else {
            row = 1;
            scroll(1, 24, 0);
        }
    }
}

static void cursor_left(void)
{
    if (col == 0) {
        col = 39;
        cursor_up();
    } else {
        --col;
    }
}

static void cursor_right(void)
{
    if (++col > 39) {
        col = 0;
        cursor_down();
    }
}

/* Avance après un caractère de largeur w (1 ou 2), hauteur h. */
static void advance(unsigned char w, unsigned char h)
{
    col += w;
    if (col > 39) {
        if (row == 0) {
            col = 39;
        } else {
            col = 0;
            cursor_down();
            if (h == 2)
                cursor_down();
        }
    }
}

static void locate(unsigned char y, unsigned char x)
{
    if (y >= 0x30 && y <= 0x32) {     /* forme ancienne : rangée en décimal */
        y = 10 * (y - 0x30) + (x - 0x30);
        x = 1;
    } else {
        x -= 0x40;
        y -= 0x40;
    }
    if (x < 1 || x > 40 || y > 24)
        return;
    if (y == 0) {
        save_state();
        vdt_cursor_on = 0;
    }
    row = y;
    col = x - 1;
    reset_attr();
}

/* --- affichage d'un caractère --------------------------------------- */

static void print(unsigned char c)
{
    unsigned char w = 1, h = 1, at, sz;
    if (g1) {
        /* pavés : bits 0-4 et bit 6 (le bit 5 ne compte pas) */
        if (drcs_use1 && row != 0 && c > 0x20 && c < 0x7F)
            c = 0x80 | (c - 0x21);             /* mosaïque redéfinie */
        else
            c = (c & 0x1F) | ((c & 0x40) >> 1);
        put_cell(row, col, c, fg | (blink ? A_BLINK : 0) | T_MOS | (sep ? A_SEP : 0), bg, 0);
    } else {
        unsigned char delim = (c == 0x20) && (w_bg != 0xFF || w_ul != 0xFF || w_mask != 0xFF);
        if (size & F_DW) w = 2;
        if (size & F_DH) h = 2;
        at = fg | (inv ? A_INV : 0);
        if (delim) {
            if (w_bg != 0xFF) { bg = w_bg; w_bg = 0xFF; }
            if (w_ul != 0xFF) { ul = w_ul; w_ul = 0xFF; }
            if (w_mask != 0xFF) { mask = w_mask; w_mask = 0xFF; }
            at |= T_DELIM;
        } else {
            at |= T_CHAR | (blink ? A_BLINK : 0);
        }
        if (drcs_use0 && !no_drcs && row != 0 && c > 0x20 && c < 0x7F)
            c = 0x80 | (c - 0x21);             /* lettre redéfinie */
        /* cases occupées : la rangée du curseur est la moitié basse */
        if (h == 2) {
            sz = (size & (F_DW | F_DH)) | F_TOP;
            put_cell(row - 1, col, c, at, bg | (mask ? B_MASK : 0) | (ul ? B_ZUL : 0), sz);
            if (w == 2)
                put_cell(row - 1, col + 1, c, at, bg | (mask ? B_MASK : 0) | (ul ? B_ZUL : 0), sz | F_RIGHT);
        }
        sz = size & (F_DW | F_DH);
        put_cell(row, col, c, at, bg | (mask ? B_MASK : 0) | (ul ? B_ZUL : 0), sz);
        if (w == 2)
            put_cell(row, col + 1, c, at, bg | (mask ? B_MASK : 0) | (ul ? B_ZUL : 0), sz | F_RIGHT);
    }
    advance(w, h);
}

/* --- automate de décodage ------------------------------------------- */

enum {
    S_NORMAL, S_ESC, S_US1, S_US2, S_REP, S_SS2, S_SS2ACC, S_SKIP1,
    S_PRO, S_CSI, S_HASH, S_HASH2, S_DESIG, S_DESIG2, S_DRCS,
    S_DRCSH, S_DRCSI, S_DRCS1, S_DRCSD
};
static unsigned char state;
static unsigned char arg, pro_n, pro_i, pro[3];
static unsigned char csi_p[2], csi_n;

static void set_reply(const char *s, unsigned char n)
{
    if (vdt_reply_len + n <= sizeof(vdt_reply)) {
        memcpy(vdt_reply + vdt_reply_len, s, n);
        vdt_reply_len += n;
    }
}

/* REP STATUS FONCTIONNEMENT : ESC : s, puis b1 rouleau, b2 PCE,
   b3 minuscules, b6 toujours à 1 ; 40 colonnes. */
static void status_reply(void)
{
    char r[4];
    r[0] = 0x1B; r[1] = 0x3A; r[2] = 0x73;
    r[3] = (char)(0x40 | (page_mode ? 0 : 0x02) | (vdt_pce ? 0x04 : 0)
                  | (vdt_lower ? 0x08 : 0));
    set_reply(r, 4);
}

static void do_pro(void)
{
    if (pro_n == 1) {
        if (pro[0] == 0x7B)                       /* ENQROM : identification */
#ifdef KIOSQUE16
            set_reply("\x01" "Em1" "\x04", 5);    /* émulateur Kiosque 16 */
#else
            set_reply("\x01" "Em3" "\x04", 5);    /* émulateur Kiosque 32 */
#endif
        else if (pro[0] == 0x72)                  /* STATUS FONCTIONNEMENT */
            status_reply();
    } else if (pro_n == 2) {
        if (pro[0] == 0x69 || pro[0] == 0x6A) {   /* début / fin de fonction */
            unsigned char on = pro[0] == 0x69;
            if (pro[1] == 0x43)
                page_mode = !on;                  /* mode rouleau */
            else if (pro[1] == 0x45)
                vdt_lower = on;                   /* clavier minuscules */
            /* Le Minitel répond toujours par son statut ; la PCE (0x44)
               est décodée par pce.c, en amont, sur une ligne modem. */
            status_reply();
        }
    } else {
        if ((pro[0] == 0x60 || pro[0] == 0x61) && pro[1] == 0x58 && pro[2] == 0x51)
            vdt_echo = pro[0] == 0x61;            /* aiguillage clavier -> écran */
    }
}

/* Séquences CSI (ESC [) : déplacements, effacements, insertions. */
static void do_csi(unsigned char f)
{
    unsigned char n = csi_p[0], i;
    unsigned int a;
    if (row == 0)
        return;
    switch (f) {
    case 'A': if (!n) n = 1; row = (row > n) ? row - n : 1; break;
    case 'B': if (!n) n = 1; row = (row + n > 24) ? 24 : row + n; break;
    case 'C': if (!n) n = 1; col = (col + n > 39) ? 39 : col + n; break;
    case 'D': if (!n) n = 1; col = (col > n) ? col - n : 0; break;
    case 'H':
    case 'f':
        row = csi_p[0] ? csi_p[0] : 1;
        col = csi_p[1] ? csi_p[1] - 1 : 0;
        if (row > 24) row = 24;
        if (col > 39) col = 39;
        break;
    case 'J':
        if (n == 0) {
            clear_span(row, col, 39);
            if (row < 24) clear_rows(row + 1, 24 - row);
        } else if (n == 1) {
            if (row > 1) clear_rows(1, row - 1);
            clear_span(row, 0, col);
        } else {
            clear_rows(1, 24);
        }
        break;
    case 'K':
        if (n == 0) clear_span(row, col, 39);
        else if (n == 1) clear_span(row, 0, col);
        else clear_span(row, 0, 39);
        break;
    case 'P':                                     /* supprime n caractères */
    case '@':                                     /* insère n espaces */
        if (!n) n = 1;
        if (n > 40 - col) n = 40 - col;
        a = rowoff[row];
        if (f == 'P') {
            i = 40 - col - n;
            memmove(vch + a + col, vch + a + col + n, i);
            memmove(vat + a + col, vat + a + col + n, i);
            memmove(vbg + a + col, vbg + a + col + n, i);
            memmove(vsz + a + col, vsz + a + col + n, i);
            clear_cells(a + 40 - n, n);
        } else {
            i = 40 - col - n;
            memmove(vch + a + col + n, vch + a + col, i);
            memmove(vat + a + col + n, vat + a + col, i);
            memmove(vbg + a + col + n, vbg + a + col, i);
            memmove(vsz + a + col + n, vsz + a + col, i);
            clear_cells(a + col, n);
        }
        redraw_row(row);
        break;
    case 'M':                                     /* supprime n rangées */
    case 'L':                                     /* insère n rangées */
        if (!n) n = 1;
        for (i = 0; i < n && i <= 24 - row; ++i)
            scroll(row, 24, f == 'M');
        break;
    }
}

/* Caractères obtenus par SS2 (G2) : code interne de la police. */
static unsigned char g2_simple(unsigned char c)
{
    switch (c) {
    case 0x23: return 0x03;   /* £ */
    case 0x24: return 0x24;   /* $ */
    case 0x26: return 0x23;   /* # */
    case 0x2C: return 0x0C;   /* ← */
    case 0x2D: return 0x5E;   /* ↑ */
    case 0x2E: return 0x0E;   /* → */
    case 0x2F: return 0x0F;   /* ↓ */
    case 0x30: return 0x10;   /* ° */
    case 0x31: return 0x11;   /* ± */
    case 0x38: return 0x18;   /* ÷ */
    case 0x3C: return 0x1C;   /* ¼ */
    case 0x3D: return 0x1D;   /* ½ */
    case 0x3E: return 0x1E;   /* ¾ */
    case 0x6A: return 0x0A;   /* Œ */
    case 0x7A: return 0x1A;   /* œ */
    }
    return 0x5F;
}

static unsigned char g2_accent(unsigned char acc, unsigned char c)
{
    switch (acc) {
    case 0x41:                /* grave */
        if (c == 'a') return 0x17;
        if (c == 'e') return 0x19;
        if (c == 'u') return 0x08;
        if (c == 'A') return 0x07;
        if (c == 'E') return 0x09;
        break;
    case 0x42:                /* aigu */
        if (c == 'e') return 0x12;
        if (c == 'E') return 0x02;
        break;
    case 0x43:                /* circonflexe */
        if (c == 'a') return 0x04;
        if (c == 'e') return 0x1B;
        if (c == 'i') return 0x0D;
        if (c == 'o') return 0x1F;
        if (c == 'u') return 0x16;
        if (c == 'A') return 0x01;
        if (c == 'E') return 0x0B;
        break;
    case 0x48:                /* tréma */
        if (c == 'e') return 0x13;
        if (c == 'i') return 0x14;
        if (c == 'E') return 0x06;
        break;
    case 0x4B:                /* cédille */
        if (c == 'c') return 0x15;
        if (c == 'C') return 0x05;
        break;
    }
    return c;                 /* lettre sans accent */
}

static void control(unsigned char c)
{
    switch (c) {
    case 0x07: vdt_bell = 1; break;
    case 0x08: cursor_left(); break;
    case 0x09: cursor_right(); break;
    case 0x0A: cursor_down(); break;
    case 0x0B: cursor_up(); break;
    case 0x0C:
        clear_rows(1, 24);
        row = 1; col = 0;
        reset_attr();
        break;
    case 0x0D: col = 0; break;
    case 0x0E:                                        /* SO : G1 */
        g1 = 1; sep = 0; inv = 0; size = 0; ul = 0;
        if (w_bg != 0xFF) { bg = w_bg; w_bg = 0xFF; }
        break;
    case 0x0F:                                        /* SI : G0 */
        g1 = 0; sep = 0; inv = 0; size = 0;
        break;
    case 0x11: vdt_cursor_on = 1; break;
    case 0x12: state = S_REP; break;
    case 0x13: state = S_SKIP1; break;
    case 0x14: vdt_cursor_on = 0; break;
    case 0x16:
    case 0x19: state = S_SS2; break;
    case 0x18: {                                      /* CAN : fin de rangée */
        unsigned char r = row, k = col, sz = size, pm = page_mode, n = 40 - col;
        size = 0;
        page_mode = 1;
        while (n--)
            print(0x20);
        size = sz;
        page_mode = pm;
        row = r; col = k;
        break;
    }
    case 0x1A: print(0x7F); break;
    case 0x1B: state = S_ESC; break;
    case 0x1E:
        row = 1; col = 0;
        reset_attr();
        break;
    case 0x1F: state = S_US1; break;
    }
}

static void esc(unsigned char c)
{
    state = S_NORMAL;
    if (c >= 0x40 && c <= 0x47) {
        fg = c & 7;
    } else if (c >= 0x50 && c <= 0x57) {
        if (g1) bg = c & 7; else w_bg = c & 7;
    } else switch (c) {
    case 0x48: blink = 1; break;
    case 0x49: blink = 0; break;
    case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        if (row != 0 && !g1) {
            unsigned char s = 0;
            if (c == 0x4D || c == 0x4F) s |= F_DH;
            if (c == 0x4E || c == 0x4F) s |= F_DW;
            if (!((s & F_DH) && row == 1))
                size = s;
        }
        break;
    case 0x58: w_mask = 1; break;
    case 0x5F: w_mask = 0; break;
    case 0x59: if (g1) sep = 0; else w_ul = 0; break;
    case 0x5A: if (g1) sep = 1; else w_ul = 1; break;
    case 0x5C: if (!g1) inv = 0; break;
    case 0x5D: if (!g1) inv = 1; break;
    case 0x5B: state = S_CSI; csi_p[0] = csi_p[1] = 0; csi_n = 0; break;
    case 0x39: pro_n = 1; pro_i = 0; state = S_PRO; break;
    case 0x3A: pro_n = 2; pro_i = 0; state = S_PRO; break;
    case 0x3B: pro_n = 3; pro_i = 0; state = S_PRO; break;
    case 0x23: state = S_HASH; break;
    case 0x28: case 0x29: desig = c; state = S_DESIG; break;
    case 0x61: {                                       /* position du curseur */
        unsigned char r[3];
        r[0] = 0x1F; r[1] = 0x40 + row; r[2] = 0x41 + col;
        set_reply((const char *)r, 3);
        break;
    }
    case 0x1B: state = S_ESC; break;
    }
}

void vdt_put(unsigned char c)
{
    c &= 0x7F;
    /* SUB (caractère reçu faux) au milieu d'une séquence : la séquence est
       abandonnée et le pavé d'erreur affiché, plutôt que de prendre le
       caractère faux pour un paramètre (une position, une couleur...). */
    if (c == 0x1A && state != S_NORMAL) {
        state = S_NORMAL;
        print(0x7F);
        return;
    }
    switch (state) {
    case S_NORMAL:
        if (c < 0x20) control(c);
        else { print(c); last_char = c; }
        return;
    case S_ESC:
        esc(c);
        return;
    case S_US1:
        if (c == 0x23) { state = S_DRCS; return; }
        arg = c; state = S_US2;
        return;
    case S_US2:
        state = S_NORMAL;
        locate(arg, c);
        return;
    case S_REP:
        state = S_NORMAL;
        if (c >= 0x40) {
            c -= 0x40;
            while (c--)
                print(last_char);
        }
        return;
    case S_SS2:
        if (c == 0x41 || c == 0x42 || c == 0x43 || c == 0x48 || c == 0x4B) {
            arg = c; state = S_SS2ACC;
            return;
        }
        state = S_NORMAL;
        if (!g1) { last_char = g2_simple(c); no_drcs = 1; print(last_char); no_drcs = 0; }
        return;
    case S_SS2ACC:
        state = S_NORMAL;
        if (!g1) { last_char = g2_accent(arg, c); no_drcs = 1; print(last_char); no_drcs = 0; }
        return;
    case S_SKIP1:
        state = S_NORMAL;
        return;
    case S_PRO:
        pro[pro_i++] = c;
        if (pro_i == pro_n) { state = S_NORMAL; do_pro(); }
        return;
    case S_CSI:
        if (c >= '0' && c <= '9') {
            csi_p[csi_n] = csi_p[csi_n] * 10 + (c - '0');
        } else if (c == ';') {
            if (csi_n == 0) csi_n = 1;
        } else if (c >= 0x40) {
            state = S_NORMAL;
            do_csi(c);
        } else if (c < 0x20) {
            state = S_NORMAL;
            control(c);
        }
        return;
    case S_HASH:
        state = (c == 0x20) ? S_HASH2 : S_NORMAL;
        return;
    case S_HASH2:
        state = S_NORMAL;
        if (c == 0x58 || c == 0x5F) {
            unsigned char r;
            global_mask = c == 0x58;
            for (r = 0; r < 25; ++r)
                redraw_row(r);
        }
        return;
    case S_DESIG:                      /* ESC ( ou ESC ) */
        if (c == 0x20) {
            state = S_DESIG2;
            return;
        }
        state = S_NORMAL;
        if (desig == 0x28 && c == 0x40) drcs_use0 = 0;
        else if (desig == 0x29 && c == 0x63) drcs_use1 = 0;
        return;
    case S_DESIG2:                     /* ESC ( sp B ou ESC ) sp C */
        state = S_NORMAL;
        if (desig == 0x28 && c == 0x42) drcs_use0 = 1;
        else if (desig == 0x29 && c == 0x43) drcs_use1 = 1;
        return;
    case S_DRCS:                       /* après US # */
        if (c == 0x20) {
            state = S_DRCSH;
        } else {
            drcs_chr = c;
            state = S_DRCS1;
        }
        return;
    case S_DRCSH:                      /* US # sp sp sp B|C I */
        if (c == 0x20)
            return;
        if (c == 0x42 || c == 0x43) {
            drcs_set = c - 0x42;
            state = S_DRCSI;
        } else {
            state = S_NORMAL;
        }
        return;
    case S_DRCSI:
        state = S_NORMAL;
        return;
    case S_DRCS1:                      /* US # c 0 */
        if (c == 0x30) {
            drcs_n = 0;
            state = S_DRCSD;
        } else {
            state = S_NORMAL;
        }
        return;
    case S_DRCSD:                      /* dessins des caractères */
        if (c == 0x30) {
            drcs_define();
        } else if (c == 0x1F) {
            drcs_define();
            state = S_US1;
        } else if (drcs_n < 14) {
            drcs_sx[drcs_n++] = (c - 0x40) & 0x3F;
        }
        return;
    }
}

void vdt_write(const unsigned char *p, unsigned int n)
{
    while (n--)
        vdt_put(*p++);
}

void vdt_reset(void)
{
    state = S_NORMAL;
    page_mode = 1;
    global_mask = 1;
    blink_phase = 0;
    vdt_lower = 0;
    vdt_echo = 1;                     /* comme un Minitel : écho local tant que
                                         le serveur ne le coupe pas (PRO3) */
    vdt_cursor_on = 0;
    vdt_reply_len = 0;
    last_char = 0x20;
    drcs_use0 = drcs_use1 = 0;
    memset(drcs, 0, sizeof(drcs));
    reset_attr();
    save_state();
    clear_rows(0, 25);
    row = 1; col = 0;
}

void vdt_cursor_update(void)
{
    vdt_row = row;
    vdt_col = col;
}

void vdt_redraw(void)
{
    unsigned char r;
    for (r = 0; r < 25; ++r)
        redraw_row(r);
}

void vdt_blink_tick(void)
{
    unsigned int i;
    unsigned char rr, cc;
    blink_phase ^= 1;
    zc_idx = 0xFFFF;
    for (i = 0, rr = 0, cc = 0; i < NCELLS; ++i) {
        if (vat[i] & A_BLINK) {
            r_row = rr; r_col = cc; r_idx = i;
            render();
        }
        if (++cc == 40) { cc = 0; ++rr; }
    }
}
