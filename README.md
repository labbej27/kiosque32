# Kiosque 32 et Kiosque 16

Terminal Minitel pour Windows, en **telnet**, en **WebSocket** (`ws://`)
et par **modem** V.23 (Kiosque 32),
en deux versions tirées du même source :

| Programme | Taille | Windows | Testé sur |
|---|---|---|---|
| `KIOSQUE32.EXE` (32 bits) | 43 Ko | 95, 98, Me, NT 4, 2000, XP et suivants, 32 et 64 bits | Windows 2000 Pro ✅, Windows XP (modem) ✅ |
| `KIOSQ16.EXE` (16 bits) | 78 Ko | 3.1 et 3.11 (avec une pile TCP/IP : Trumpet Winsock, Microsoft TCP/IP-32…), 95, 98, Me, NT 4, 2000, XP 32 bits | Windows 2000 Pro ✅, Windows pour Workgroups 3.11 + TCP/IP-32 ✅ |

## Téléchargement (version 0.1.6)

| Fichier | Pour |
|---|---|
| [**KIOSQUE32.EXE**](https://github.com/labbej27/kiosque32/releases/download/v0.1.6/KIOSQUE32.EXE) | Windows 95 à 11 (le plus courant) |
| [**KIOSQ16.EXE**](https://github.com/labbej27/kiosque32/releases/download/v0.1.6/KIOSQ16.EXE) | Windows 3.1 / 3.11, ou si vous préférez la version 16 bits |
| [**kiosque-0.1.6.zip**](https://github.com/labbej27/kiosque32/releases/download/v0.1.6/kiosque-0.1.6.zip) | les deux programmes et le mode d'emploi (`LISEZMOI.TXT`) |

Toutes les versions : [page des versions](https://github.com/labbej27/kiosque32/releases).
Les deux programmes fonctionnent sur Windows 2000 Pro, et Kiosque 16 sous
Windows pour Workgroups 3.11 ; les autres Windows restent à essayer.

**Nouveau dans la 0.1.6** : Kiosque 32 sait appeler un service Minitel par la
ligne téléphonique, avec un vrai modem en V.23 (voir *Appel par modem*).
Un caractère reçu faux s'affiche comme un pavé, au lieu de casser la page.
Kiosque 16 n'a pas le mode modem.

**Dans la 0.1.5** : le terminal se présente aux serveurs comme
« Em3 » (ou « Em1 » pour Kiosque 16) au lieu de « W32 » (« W16 »).
« Em » signale un émulateur, comme EmU pour EMinEx ; le dernier caractère
dit lequel (Em1 Kiosque 16, Em3 Kiosque 32, Em6 Kiosque 64). Convention
convenue avec MiniPavi et SonyTEL.

**Dans la 0.1.4** : sous Windows 3.1/3.11, le fond de la barre de
touches était transparent (on voyait la fenêtre de derrière) ; il est
maintenant gris.

**Dans la 0.1.3** : la page d'accueil tient dans les 40 colonnes
(`minitel.labbej.fr` débordait sur la ligne suivante). Kiosque 16 est testé
sous Windows pour Workgroups 3.11 avec Microsoft TCP/IP-32, en telnet et en
WebSocket.

**Dans la 0.1.2** : les jeux de caractères redéfinis (DRCS) sont
affichés : logos et images fines des serveurs qui les utilisent (essayez le
code `5570*DRCS` sur MiniPAVI). Le terminal se présente aux serveurs comme
« W32 » (ou « W16 ») au lieu de se faire passer pour un Minitel 1B.

**Dans la 0.1.1** : `{` `|` `}` sont des traits verticaux et `_` un
trait en bas, comme sur un Minitel (le logo de HACKER s'affiche enfin
correctement), et l'espace qui ferme une zone soulignée n'est plus soulignée.

Aucune installation ni DLL à ajouter (sous Windows 3.1, il faut seulement
une pile TCP/IP qui fournit `WINSOCK.DLL`). Les Windows 64 bits ne lancent
pas les programmes 16 bits : utiliser `KIOSQUE32.EXE`.

C'est le petit frère de [Kiosque 64](https://github.com/labbej27/kiosque64) (C64), dont il reprend le
décodeur Vidéotex et les couches telnet et WebSocket.

## Utilisation

Au démarrage, la page d'accueil propose les services :

| Touche | Service | Connexion |
|---|---|---|
| 1 | MiniPAVI | telnet `go.minipavi.fr:516` |
| 2 | LABBEJ27 | telnet `minitel.labbej.fr:8180` |
| 3 | 3615 co.de | `ws://3615co.de/ws` |
| 4 | 3611.re | `ws://3611.re/ws` |
| 5 | HACKER | `ws://mntl.joher.com:2018/` |
| 6 | Autre adresse | `hôte:port` (telnet), `ws://hôte:port/chemin` |

On peut aussi passer l'adresse en ligne de commande :
`KIOSQUE32.EXE ws://3611.re/ws`.

### Appel par modem (Kiosque 32 seulement)

La touche **7** de l'accueil compose un numéro avec un modem en V.23
(1200/75 bauds), sur un port série ou en USB s'il apparaît comme un port COM.
Testé sous Windows XP avec un Olitec Smart Memory 56K, et avec un
USRobotics 56K USB.

| Champ | Valeur |
|---|---|
| Port série | `COM1`, `COM3`… (voir le Gestionnaire de périphériques) |
| Numéro | le numéro du service |
| Initialisation | `ATZ` par défaut ; plusieurs commandes se séparent par `\|` |

Certains modems ne passent en V.23 que si on le demande, par exemple
`ATZ|AT+MS=3,0` ; la commande exacte est dans la notice du modem.
La correction d'erreurs du Minitel (PCE) est prise en charge, et un caractère
reçu avec une erreur de parité s'affiche comme un pavé.

Dans la section `[modem]` de `kiosque32.ini`, `vitesse=` règle la vitesse du
port (9600 par défaut) et `trace=1` écrit un journal `modem.log` à côté du
programme, utile si l'appel échoue. Kiosque 16 n'a pas cette fonction.

### Touches

| PC | Minitel |
|---|---|
| Entrée | Envoi |
| Retour arrière | Correction |
| Échap, F6 | Annulation |
| F1, flèche gauche | Sommaire |
| F2 | Guide |
| F3, flèche haut | Retour |
| F4, flèche droite | Répétition |
| F5, flèche bas | Suite |
| F7 | Connexion/Fin (Maj + Cnx/Fin) |
| F8 | Déconnexion |

La barre de boutons sous l'écran donne les mêmes touches à la souris.
Comme sur un Minitel, les lettres sortent en majuscules tant que le service
n'a pas demandé les minuscules ; Maj inverse la casse. Les lettres
accentuées (é, è, à, ç, ê, ë, î, ô, ù…) sont envoyées en Vidéotex.

### Écho local

Certains serveurs renvoient eux-mêmes ce qu'on tape (3611.re, 3615co.de),
d'autres comptent sur l'écho du Minitel (HACKER). Les services de l'accueil
sont déjà réglés ; pour une autre adresse, *Connexion > Écho local* le
change, et les serveurs qui envoient la commande PRO3 le règlent eux-mêmes.

### Réglages

*Affichage* : couleur ou niveaux de gris (comme un Minitel 1), taille ×1,
×2 ou ×3, barre des touches. Les réglages et la dernière adresse sont gardés
dans `kiosque32.ini`, à côté du programme.

## Limites (version 0.1.6)

- Pas de `wss://` (WebSocket chiffré) : Windows 2000 ne connaît pas TLS 1.2.
- Interface en français seulement.

## Compilation (sur Mac ou Linux)

Il faut MinGW-w64 (`brew install mingw-w64`) et Python 3 ; pour la version
16 bits, Open Watcom v2 (instantané `ow-snapshot.tar.xz` de
github.com/open-watcom/open-watcom-v2, binaires Mac dans `armo64/`) décompressé
dans `~/Library/Caches/kiosque16/ow` (ou `make win16 OW=...`).

    make            # -> ~/Library/Caches/kiosque32/build/kiosque32.exe
    make win16      # -> ~/Library/Caches/kiosque16/build/kiosq16.exe
    make imports    # fonctions Windows utilisées (toutes présentes sous Windows 95)
    make dist       # copie dans ~/Documents/dev/livrables/kiosque32
    make test       # banc d'essai sur Mac (connexion réelle, écran en PPM)

Le source Windows est `src/kiosque.c` ; `-DKIOSQUE16` choisit la version
16 bits (WinMain, rappels `__export`, image d'écran en 16 couleurs rangée de
bas en haut avec `-DFB_4BPP`, pour tenir dans un segment de 64 Ko).

La version 32 bits n'est liée à aucune bibliothèque C : `src/mini.c` fournit les
quelques fonctions de chaîne, le point d'entrée est `entry()` dans
`src/win32.c`. L'en-tête PE annonce la version 4.0 du système, sans quoi
Windows 9x/NT 4/2000 refusent de le lancer. Les sources sont en UTF-8 et sont
converties en Windows-1252 à la compilation.

Banc d'essai :

    ~/Library/Caches/kiosque32/test/headless go.minipavi.fr 516 telnet "" ecran.ppm 6 '\x13D'
    python3 tools/ppm2png.py ecran.ppm ecran.png

## Licence

MIT, voir `LICENSE` et `NOTICE`. Police : unscii de viznut (domaine public).
« Minitel » est une marque d'Orange ; Kiosque 32 n'est pas lié à Orange.
