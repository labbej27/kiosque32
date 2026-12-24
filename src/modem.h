/* Kiosque 32 : accès à un modem sur un port série (COM1...), pour appeler
   un service Minitel par la ligne téléphonique (V.23, 1200/75 bauds).
   Version 32 bits seulement (API de communication de Win32). */
#ifndef MODEM_H
#define MODEM_H

/* Journal de diagnostic (fichier texte), à ouvrir avant modem_open. */
void modem_trace(const char *path);
/* Ouvre le port (« COM1 » ...) en 7 bits, parité paire, 1 bit d'arrêt,
   DTR levé, lecture non bloquante. Retourne 0, ou -1 si le port ne
   s'ouvre pas, -2 s'il refuse les réglages. */
int  modem_open(const char *port, unsigned long speed);
/* Baisse DTR (le modem raccroche) puis ferme le port. */
void modem_close(void);
int  modem_is_open(void);
/* Octets disponibles, sans attendre (0 s'il n'y a rien). */
int  modem_read(unsigned char *b, int max);
void modem_write(const unsigned char *p, int n);
/* Porteuse (signal CD du modem). */
int  modem_carrier(void);
/* Raccroche avec « +++ » puis ATH, pour un modem qui ignore DTR. */
void modem_escape_hangup(void);

#endif
