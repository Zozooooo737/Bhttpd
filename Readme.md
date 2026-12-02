# bhttpd

Serveur HTTP/1.0 en C (module Programmation Systeme et Reseaux). Il ecoute sur un port, lit une requete, repond.
Mon port HTTP : **26130** (le port SSH 13022 sert seulement a se connecter a iot).

## Environnements

- **Local** : WSL2 Debian sur mon PC. Projet dans `~/bhttpd` (jamais dans /mnt/c).
- **Distant** : `iot.devinci.fr`, accessible par `ssh iot`. Machine partagee, utiliser uniquement mon port.

Arborescence (identique des deux cotes pour le projet) :

    ~/bhttpd/Makefile
    ~/bhttpd/src/bhttpd.c
    ~/opt/bhttpd/{etc,sbin,srv,var/log}     (distant : installation)

## 1. Developper

    cd ~/bhttpd
    code .                  # ouvre VS Code dans WSL (barre en bas : "WSL: Debian")

Modifier `src/bhttpd.c`, puis `Ctrl+S`. Terminal integre de VS Code : `Ctrl+`` (c'est un terminal Linux).

## 2. Compiler et tester en local

    make                              # gcc -Wall -Werror -> ./bhttpd
    ./bhttpd -d -p 9000               # lance le serveur (bloque : normal). Ctrl+C pour l'arreter

Dans un 2e terminal (bouton + du terminal VS Code) :

    printf 'GET /index.html HTTP/1.0\r\n\r\n' | nc -q1 localhost 9000   # 200
    printf 'HEAD / HTTP/1.0\r\n\r\n' | nc -q1 localhost 9000            # 200, sans corps
    printf 'FOO /index.html HTTP/1.0\r\n\r\n' | nc -q1 localhost 9000   # 400
    printf 'GET / HTTP/1.1\r\n\r\n' | nc -q1 localhost 9000             # 400
    echo "BLABLA" | nc localhost 9000                                   # 400
    curl --http1.0 -i http://localhost:9000/                            # 200

Le serveur n'accepte que HTTP/1.0 (regex inspiree du §4.2 du sujet, plus stricte) : `curl` sans `--http1.0` et les navigateurs envoient HTTP/1.1 et recoivent un 400.
Un chemin de plus de 255 caracteres recoit aussi un 400.

Tester les options :

    ./bhttpd -h ; echo $?             # aide, 0
    ./bhttpd -x ; echo $?             # "Invalid option" + aide, != 0
    ./bhttpd -p abc ; echo $?         # "Invalid argument", != 0
    ./bhttpd -p ; echo $?             # "Invalid argument: option -p requires an argument", != 0
    ./bhttpd -w xyz ; echo $?         # "bhttpd: Invalid working mode -- xyz", != 0
    ./bhttpd -d -p 9000 -r /tmp -S -w fork   # accepte : la ligne [dbg] du demarrage affiche les valeurs

Options : `-c` fichier de config, `-d` debug (messages prefixes `[dbg]` sur stderr), `-h` aide, `-l` fichier de logs,
`-p` port, `-r` repertoire des fichiers servis, `-s` fichier socket UNIX, `-S` socket UNIX par defaut,
`-w` mode de concurrence (`poll`, `fork` ou `thread`).
`-c`, `-l`, `-r`, `-s`, `-S` et `-w` sont lues et stockees, mais pas encore utilisees.
Sans `-p`, le port par defaut est 26130.

## 3. Envoyer et deployer sur iot (depuis WSL)

    scp ~/bhttpd/src/bhttpd.c iot:bhttpd/src/
    scp ~/bhttpd/Makefile iot:bhttpd/
    ssh iot 'cd bhttpd && make && make install'
    ssh iot 'systemctl --user restart bhttpd'

`scp` copie, `make` compile sur iot (obligatoire), `make install` copie le binaire dans `~/opt/bhttpd/sbin/`.
`restart` est obligatoire : sinon l'ancien binaire continue de tourner et les tests portent sur l'ancien code.
Si `make install` repond "Text file busy" : `systemctl --user stop bhttpd`, refaire `make install`, puis `restart`.

## Service systemd (serveur permanent)

systemd relance le serveur au demarrage de iot, sans terminal ni tmux : les tests automatiques le trouvent toujours en ecoute (T05).
Fichier `~/.config/systemd/user/bhttpd.service` sur iot (hors depot), sans option : port par defaut 26130.

    systemctl --user daemon-reload                 # apres modification du fichier .service
    systemctl --user enable --now bhttpd           # activer et demarrer
    systemctl --user --no-pager status bhttpd      # etat
    systemctl --user restart bhttpd                # APRES chaque deploiement (make install)
    systemctl --user stop bhttpd                   # arreter (necessaire si make install repond "Text file busy")
    systemctl --user disable --now bhttpd          # desactiver
    journalctl --user -u bhttpd --no-pager -n 20   # derniers messages du serveur

- Pas de lancement manuel sur 26130 tant que le service tourne : "Address already in use".
- Pas de `Restart=` : pas de relance apres un crash. Pour l'ajouter : `systemctl --user edit bhttpd`, puis `[Service]` et `Restart=on-failure` (tester avec `kill -9`).
- Changer les options (`-d`, `-l`...) : les ajouter a `ExecStart` via `systemctl --user edit bhttpd`.

## 4. Lancer et tester sur iot

Le serveur tourne en service (section precedente) : `systemctl --user --no-pager status bhttpd`.
Secours sans service (apres `systemctl --user stop bhttpd`) : `tmux new -s bhttpd` puis `~/opt/bhttpd/sbin/bhttpd -p 26130 -d`.

Tester depuis iot (le port n'est pas joignable depuis l'exterieur) :

    echo "GET /index.html HTTP/1.0" | nc localhost 26130
    echo "FOO /index.html HTTP/1.0" | nc localhost 26130
    curl --http1.0 -i http://localhost:26130/

Voir les requetes envoyees par le testeur (mode `-d`, version HTTP comprise) :

    tmux capture-pane -p -t bhttpd -S -2000 | grep -a '^\[dbg\] requete=' | sort | uniq -c

Voir la page dans le navigateur Windows (tunnel SSH, a lancer depuis WSL et laisser ouvert) :

    ssh -L 9000:localhost:26130 iot
    # puis http://localhost:9000/

Verifier / arreter :

    ps -u $USER | grep bhttpd
    ss --family inet --listening --numeric | grep 26130
    pkill -u $USER bhttpd

## 5. Tests automatiques (page web)

Page de reference (tableau de tous les tests T01 a T12 et leurs resultats) : https://iot.devinci.fr/pub/psr/
Page de mes resultats : http://iot.devinci.fr/psr/eb222724
Identifiant : `eb222724`, mot de passe dans le fichier local `password`
Archives des tests precedents : https://iot.devinci.fr/pub/psr/archives/

Les tests sont lances periodiquement : apres un deploiement, **le service doit etre actif sur iot** (T05 en depend), puis recharger la page plus tard.
Une case a `1` = test reussi, `0` = echec.

| Test | Verifie | Etat |
|---|---|---|
| T01 | `~/bhttpd/src/bhttpd.c` existe | ok |
| T02 | `~/bhttpd/Makefile` avec une regle `install` | ok |
| T03 | executable dans `~/opt/bhttpd/sbin` avec droit d'execution | ok |
| T04 | binaire au format ELF 64-bit LSB pie executable | ok |
| T05 | un programme ecoute sur mon port | ok |
| T06 | 200 sur une requete valide | ok |
| T07 | 400 sur une requete invalide | ok |
| T08 | 403 sur un fichier existant non lisible | ok |
| T09 | 404 sur un fichier inexistant | ok |
| T10 | requete traitee pendant qu'une autre connexion est bloquee | ok |
| T11 | demarrage sur le port lu dans le fichier de config passe par `-c` | ok |
| T12 | une ligne de log par requete dans le fichier passe par `-l` | ok |

Si un test passe a `0` : le reproduire a la main avec les commandes de la section 4 (le plus souvent, le serveur n'est plus lance ou l'ancien binaire tourne encore).

## Nouvelles commandes a retenir

- `tmux new -s nom` / `tmux attach -t nom` / `tmux ls` : sessions persistantes.
- `ssh -L local:localhost:distant iot` : tunnel pour voir le serveur distant dans un navigateur.
- `ss --family inet --listening --numeric` : ports en ecoute.
- `ps -u $USER`, `pkill -u $USER nom` : mes processus uniquement.
- `curl --http1.0 -i` : requete HTTP/1.0 avec les en-tetes de reponse.

## 6. Bloc-notes — Tests bonus et améliorations à réaliser

Pistes à explorer une fois les tests principaux validés :

- Connexion bloquante : tester le cas où un client monopolise le serveur en se connectant sans envoyer de requête, empêchant ainsi le traitement des autres clients.

- Timeout client : mettre en place un délai maximal d'attente pour déconnecter les clients qui restent bloqués sans envoyer de requête.

- Sockets UNIX : implémenter les options -s et -S pour que le serveur écoute sur un socket UNIX en plus du socket TCP (spec §4.3).

- Gestion de plusieurs connexions avec poll() : faire évoluer le serveur pour qu'il puisse surveiller plusieurs sockets et traiter plusieurs clients sans rester bloqué sur un seul.