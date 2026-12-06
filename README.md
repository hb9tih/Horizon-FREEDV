# Horizon FREEDV

Horizon FREEDV est une application de voix numérique HF pour radioamateurs, dérivée de FreeDV GUI 3.0.0-dev1. L’édition 1.0 est distribuée pour Windows x64.

![Horizon FREEDV avec le Reporter, la carte du trajet et la région du correspondant](doc/horizon-freedv-demo.png)

*Capture de démonstration avec des stations fictives.*

## Fonctionnalités

- Modems RADEV1, RADEV2, 700D, 700E, 1600, 700C, 800XA et 2020.
- Cascade, spectre, SNR, gain micro, atténuation TX et égaliseurs micro et RX.
- FreeDV Reporter intégré, fiche QRZ et carte mondiale ou double carte **Route + Region**.
- Indices SFI, K et A et prévisions HF jour/nuit. La fréquence s’affiche en ambre pendant un TX signalé sur la fréquence accordée.
- Envoi des QSO par UDP et présélection de l’indicatif dans **Poste radio** avec Horizon Log 2.0.30.

## Installation et premiers réglages

Dans l’onglet **Releases** du dépôt, ouvre la version **v1.0.0** et télécharge **Horizon-FREEDV-1.0-Windows-x64.exe**. Sous **Settings → Settings → Edit Settings…**, configure les entrées et sorties audio. Renseigne ton locator dans **Reporting** pour tracer un trajet.

Le volet carte accepte un fond hors ligne. Le fond détaillé utilise Microsoft Edge WebView2. Les jauges de propagation, le Reporter et les fiches QRZ se mettent à jour via Internet.

## Sources et compilation

Le dépôt contient les sources de l’application et son projet CMake. Voir [la documentation Horizon et le build Windows](HORIZON.md#compilation-pour-windows-x64), [les révisions des dépendances](REVISIONS-DU-BUILD.md) et [le guide de compilation amont](BUILDING-FreeDV.md). L’actif **Horizon-FREEDV-1.0-Sources.zip** de la release contient aussi les instantanés de FreeDV Backend et de RADE utilisés pour le build Windows.

## Crédits et licences

Ce projet dérive de [FreeDV GUI](https://github.com/freedv/freedv-gui). Le fichier [COPYING](COPYING) et les notices des composants font foi. Voir également [la notice MapLibre](src/gui/dialogs/map-web/MapLibre.txt).

Les données du Reporter viennent de [FreeDV Reporter](https://reporter.freedv.org/). Les fonds détaillés utilisent [OpenFreeMap](https://openfreemap.org/) et les données [OpenStreetMap](https://www.openstreetmap.org/copyright). Les indices solaires et les prévisions HF viennent de [HamQSL](https://www.hamqsl.com/solar.html). La carte hors ligne utilise Natural Earth.

## English

Horizon FREEDV is a Windows x64 amateur-radio digital voice application based on FreeDV GUI. Its 1.0 release includes RADEV2, an integrated FreeDV Reporter, QRZ lookup, dual route and station-region maps, propagation gauges, and a UDP link to Horizon Log. See the upstream build guide, the Horizon notes, and the release assets for the Windows installer and matching source archive.
