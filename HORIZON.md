# HORIZON FREEDV

Cette version dérive de FreeDV GUI 3.0.0-dev1. Le bandeau et l’icône Windows reprennent le pictogramme de Horizon Log avec le nom Horizon FREEDV dans le bandeau. La fenêtre place les onglets de mesure en haut, accentue le tracé du spectre et rapproche les commandes du modem du haut de la colonne de droite. La boîte À propos reprend les crédits et la version de FreeDV.

Le menu **Tools → FreeDV Reporter** ouvre la liste des stations dans un volet de la fenêtre principale. Le séparateur permet d’ajuster l’espace et le bouton **Close** masque le volet.

Dans dev5, sélectionne une station dans la liste ou sur la carte pour ouvrir sa fiche QRZ sous les commandes radio. Renseigne ton compte dans **Settings → QRZ Account**. L’accès aux données complètes nécessite l’abonnement QRZ XML Logbook Data. Windows conserve les identifiants dans son Gestionnaire d’informations d’identification.

**Map** affiche ou masque la carte. La molette zoome, le glisser-déposer déplace la vue et **World View** revient à la vue mondiale. **Map Options** règle le quadrillage, les frontières, les indicatifs, le filtre TX et la palette. Les positions proviennent du locator transmis à FreeDV Reporter. Le fond Natural Earth utilisé dans Horizon Log est dans le domaine public.

Maintiens le PTT avec le micro pour émettre et relâche-le pour repasser en réception. Le PTT avec le cadenas reste actif jusqu’au clic suivant.

Dans dev6, la fiche QRZ affiche la photo principale lorsqu’elle est fournie par QRZ. Clique sur la miniature pour l’agrandir. Le volet Reporter partage sa hauteur entre la liste et la carte. **Map Options → Detailed worldwide map (OpenFreeMap)** active la carte de Horizon Log avec MapLibre et OpenStreetMap. Cette vue utilise Internet et Microsoft Edge WebView2 sous Windows. La carte Natural Earth reste disponible hors ligne.

Sous Windows, un bouton **Settings** à côté du titre FreeDV Reporter regroupe **File**, **Settings**, **Tools** et **Help**. Quand le volet est fermé, le bouton revient dans le bandeau Horizon. Le SNR RADEV1 devient mesurable quand le modem se synchronise avec un signal reçu.

## Horizon FREEDV 1.0

Le bandeau affiche la fréquence en ambre pendant une émission signalée sur la fréquence réglée, le mode radio connu via CAT, le modem choisi et l’état RX, TX ou sans synchronisation. Quand Hamlib fournit la largeur de réception, elle s’affiche à côté du mode radio. Si les lectures CAT échouent plusieurs fois de suite, le bandeau affiche **CAT retrying** jusqu’à la prochaine lecture valide.

Le démarrage du modem, le PTT et le volume sont accessibles en permanence. **Radio tools** affiche dès le lancement Tune, l’atténuation TX et le lanceur d’appels. Le réglage ALC reste visible à gauche, sous **Logging**. **Equalizers** affiche aussi dès le lancement les réglages du micro et de la réception. **More…** affiche les fréquences et le facteur Q dans la fenêtre des filtres.

Dans le Reporter, **Columns → Compact columns** affiche l’indicatif, la fréquence, le mode et l’activité. La station choisie est repérée en turquoise sur la liste, la carte et la fiche QRZ.

Le bouton jaune **MODEM**, à côté de **Map**, permet de choisir RADEV1, RADEV2, 700D, 700E, 1600, 700C, 800XA ou 2020. Arrête le modem avant de changer de mode, puis relance-le. Les modes historiques utilisent Codec2 1.2.0 et FreeDV 2020 utilise le modèle d’origine de LPCNet 0.5, fourni avec les sources. Les archives de LPCNet 0.5 et de son modèle proviennent du paquet source Debian codec2_1.2.0-5 et sont vérifiées par SHA-256 à la compilation.

Avec les changements automatiques de mode CAT activés, Horizon sélectionne DATA-L sur 160, 80 et 40 m, puis DATA-U sur les autres bandes. Le mode de la station doit utiliser la même bande latérale pour que la voix numérique soit décodée.

La carte affiche les indicatifs par défaut. Sur la carte détaillée, survole un groupe de points pour lire les indicatifs qui se chevauchent ou clique pour choisir une station et ouvrir sa fiche QRZ.

Pour envoyer un contact à Horizon LOG, active **Settings → Edit Settings → Reporting → Enable QSO Logging (UDP)**. Pour les deux applications sur le même ordinateur, utilise **127.0.0.1** et le port de l’entrée **WSJT-X** dans Horizon LOG. Le port par défaut est **2237**. Valide le contact dans **Log QSO** pour envoyer son enregistrement ADIF de type 12. Le réglage UDP est disponible pendant la réception et fonctionne indépendamment du reporting public.

## Repères dans les sources

| Emplacement | Rôle |
| --- | --- |
| `src/main.cpp` | Démarrage wxWidgets, création de la fenêtre principale et orchestration de l’audio. |
| `src/topFrame.cpp`, `src/ongui.cpp`, `src/gui/` | Fenêtre, menus, événements et composants graphiques. |
| `src/audio/AudioEngineFactory.cpp` | Sélection du moteur audio, dont WASAPI sous Windows par défaut. |
| `src/pipeline/`, `src/freedv_interface.cpp` | Chaînes de réception et d’émission, interface avec le modem. |
| `src/rig_control/`, `src/config/` | Commande du poste radio et gestion des réglages. |
| `CMakeLists.txt`, `cmake/BuildFreeDVBackend.cmake` | Configuration C++20 et récupération du backend externe `freedv-backend` à la révision `v2.0-dev`. |

## Compilation pour Windows x64

Le [guide amont](BUILDING-FreeDV.md#building-for-windows) documente la compilation croisée depuis Linux avec CMake et LLVM MinGW. Depuis la racine des sources, avec LLVM MinGW dans le `PATH` et les dépendances indiquées dans le guide installées, les commandes de compilation sont les suivantes.

```sh
cmake -S . -B build_windows -DCMAKE_BUILD_TYPE=Release -DFREEDV_VERSION_TAG=horizon-v1.0 \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cross-compile/freedv-mingw-llvm-x86_64.cmake"
cmake --build build_windows --parallel
```

La cible CMake produit `build_windows/src/freedv.exe`. Pour compiler directement sous Windows, les mêmes commandes s’exécutent dans le shell MSYS avec CMake, GNU Make, Autotools et la distribution Windows de LLVM MinGW dans le `PATH`.

Cette base utilise RADEV1. Les modes 700D, 700E et 1600 figurent dans les sources FreeDV 2.4.1. L’application utilise les mécanismes de configuration de FreeDV.

Le fichier [COPYING](COPYING) et les notices de licence d’origine sont inclus.

Dans la carte du Reporter, **Stations** affiche les stations visibles et **Route + Region** partage le même espace en deux cartes côte à côte. À gauche, un grand cercle relie le locator configuré dans **Reporting** à celui de la station sélectionnée. À droite, la carte se centre sur la région du correspondant. Les deux cartes ont leur propre commande de recentrage et acceptent le fond détaillé ou hors ligne.

Avec l’envoi UDP activé, cliquer sur une station dans le Reporter renseigne l’indicatif du brouillon dans **Poste radio** sous Horizon Log 2.0.30. La fenêtre de saisie continue à protéger les contacts saisis à la main.

Le bandeau de propagation affiche les indices SFI, K et A, ainsi que les estimations Jour/Nuit de HamQSL lorsque la fenêtre offre assez de largeur. Le flux est relu une fois par heure.
