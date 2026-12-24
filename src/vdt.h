/* Kiosque 32 : décodeur Vidéotex (norme Télétel, profil CEPT-2). */
#ifndef VDT_H
#define VDT_H

void vdt_reset(void);                 /* écran effacé, attributs par défaut */
void vdt_put(unsigned char c);        /* un octet reçu du serveur */
void vdt_write(const unsigned char *p, unsigned int n);
void vdt_cursor_update(void);         /* met à jour vdt_row et vdt_col */
void vdt_blink_tick(void);            /* à appeler ~ toutes les 0,5 s */
void vdt_redraw(void);                /* tout redessiner (couleur / gris) */

/* Réponses du terminal (identification, position du curseur) : le
   décodeur les dépose ici, la boucle principale les envoie. */
extern unsigned char vdt_reply[8];
extern unsigned char vdt_reply_len;

extern unsigned char vdt_pce;         /* PCE en cours (statut renvoyé au serveur) */
extern unsigned char vdt_lower;       /* clavier en minuscules (PRO2 iE) */
extern unsigned char vdt_echo;        /* écho local du clavier */
extern unsigned char vdt_cursor_on;
extern unsigned char vdt_grey;        /* 1 = rendu en niveaux de gris */
extern unsigned char vdt_bell;        /* BEL reçu : à faire sonner */
extern unsigned char vdt_row, vdt_col;/* position du curseur */

#endif
