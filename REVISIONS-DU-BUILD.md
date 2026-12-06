# Révisions du build Windows 1.0

| Composant | Révision |
| --- | --- |
| Base de l’application | FreeDV GUI 3.0.0-dev1 |
| FreeDV Backend | `833a74f5293e33f23fdda1850a131de10950402a` |
| RADE | `79e3374f1cebd8bbccf037243c7f6d83b1ebac14` |

Le dépôt reprend un instantané des sources. L’archive jointe à la release contient aussi les révisions de FreeDV Backend et de RADE dans `dependances/`. Les scripts CMake utilisent les dépôts amont. Pour reconstruire à partir des instantanés, passer le chemin de `dependances/freedv-backend` à `FETCHCONTENT_SOURCE_DIR_FREEDV_BACKEND`, puis épingler le `GIT_TAG` de RADE dans `cmake/BuildRADE.cmake` de ce backend sur la révision du tableau.

Voir [les prérequis et la commande CMake](HORIZON.md#compilation-pour-windows-x64). La recette NSIS s’attend à trouver les fichiers installables dans `Horizon-FREEDV-1.0-Grand-Bandeau-stage`.
