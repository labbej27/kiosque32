/* PCE : correction d'erreurs du Minitel en réception (voir pce.c). */
#ifndef PCE_H
#define PCE_H

extern unsigned char pce_on;            /* blocs PCE en cours */

/* Début d'appel ; out envoie au serveur (demandes de répétition). */
void pce_reset(void (*out)(const unsigned char *, int));
/* Octets reçus de la ligne -> octets Vidéotex dans out (au plus n).
   Repère ESC : i D, puis décode les blocs. now : en millisecondes. */
int  pce_filter(const unsigned char *in, int n, unsigned char *out, unsigned long now);
/* À appeler souvent : relance une demande de répétition sans réponse. */
void pce_tick(unsigned long now);

#endif
