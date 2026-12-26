# GTA VI Trainer

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | **Français** | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Un trainer solo pour GTA VI sous Windows x64. C’est un fork de [oakboat/gta6master](https://github.com/oakboat/gta6master) avec des améliorations.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Si le trainer a rendu votre partie plus amusante, offrez-moi un café. Ça aide à continuer les mises à jour. Merci beaucoup pour votre soutien ! ❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="Favoris"><br><em>Onglet Favoris : vos véhicules et options au même endroit</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="Véhicule"><br><em>Onglet Véhicule : apparition parmi 329 modèles</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="Neige de nuit"><br><em>Neige de nuit (onglet Monde)</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="Neige de jour"><br><em>Neige de jour (onglet Monde)</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="Traces de pneus dans la neige" width="50%"><br><em>Traces de pneus dans la neige (onglet Monde)</em></td>
  </tr>
</table>

## Démarrage rapide

1. Lancez le jeu et chargez le mode Histoire.
2. Lancez `gta6trainer.exe`. Gardez `gta6trainer.dll` et `gta6trainer-cli.exe` dans le même dossier.
3. Le trainer s’injecte automatiquement dans le jeu. Pour choisir une fenêtre vous-même, désactivez l’injection automatique dans le menu **Options**, sélectionnez la fenêtre et cliquez sur **Injecter la DLL**.
4. En jeu, appuyez sur **Inser** (Insert) ou **Début** (Home) pour ouvrir le menu. Appuyez sur **Échap** ou cliquez sur **X** pour le fermer.
5. Pour retirer le trainer sans fermer le jeu, cliquez sur **Décharger la DLL** ou fermez simplement `gta6trainer.exe`. Fermer le loader décharge le trainer de tous les jeux dans lesquels il l’a injecté.

Injectez dans le jeu lui-même, pas dans son launcher. Tant que le menu est ouvert, le jeu ne lit plus le clavier ni la souris. Le mode natif expérimental de Tequila fonctionne aussi, sauf pour la **Neige**.

## Alertes de l'antivirus

Les antivirus signalent souvent les trainers de jeux par erreur (faux positif), et celui-ci n'y échappe pas. Windows Defender peut l'appeler `Wacatac`, `Bearfoos` ou autre. La raison : un trainer injecte une DLL dans un autre programme, comme le font certains logiciels malveillants, et ces fichiers n'ont pas de certificat de signature de code. Tout le code source est dans ce dépôt : vous pouvez le lire ou le compiler vous-même.

1. Téléchargez le trainer uniquement depuis la [page des versions](https://github.com/dliedke/gta6trainer/releases) et comparez le SHA-256 du ZIP avec celui des notes de version. S'il est différent, supprimez le fichier.
2. Créez un dossier réservé au trainer et excluez uniquement ce dossier. Dans PowerShell en tant qu'administrateur, avec votre propre chemin :

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. Extrayez le ZIP dans ce dossier. Si l'antivirus a déjà supprimé un fichier, extrayez-le de nouveau.

Defender n'analyse plus un dossier exclu : n'y mettez rien d'autre et ne désactivez jamais complètement l'antivirus. Pour annuler l'exclusion :

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

Si vous compilez le trainer vous-même, excluez le dossier `build` de la même façon.

## Nouveautés de ce fork

- **Boutique (expérimentale).** Achetez des maisons, des commerces et des véhicules avec l’argent du jeu. Activez **Plus d’offres dans l’application du téléphone** pour acheter aussi depuis **Vice City Real Estate** sur le téléphone de votre personnage. Les maisons et les commerces génèrent des revenus pendant que vous jouez. **S’y rendre** vous emmène à n’importe quelle maison ou commerce, même avant l’achat.

- **Aucune limite d’argent.** Le jeu ne permet de porter que 20 000 $, et BuckMe n’en contient plus qu’au fil de l’histoire. Activez **Aucune limite d’argent (liquide et BuckMe)** dans l’onglet Joueur : chacun peut alors contenir jusqu’à 999 999 999 $. **Pour garder l’argent après le chargement d’une sauvegarde, ajoutez cette option aux favoris (☆)**, cochez **Activer automatiquement les options favorites au démarrage du trainer** dans l’onglet Favoris et ouvrez le trainer avant de charger la sauvegarde. Si l’option est désactivée pendant le chargement, le jeu ramène votre argent à ses limites.

- **Morphologie.** Dans l’onglet Attributs, activez **Modifier la morphologie (expérimental)** et déplacez les curseurs de **graisse** et de **muscles** pour rendre Lucia ou Jason plus gros, plus minces ou plus musclés, chacun séparément. L’effet est immédiat et rien n’est écrit dans la sauvegarde : une fois désactivé, leur propre corps revient. Porté depuis Kerosene, qui s’appuie sur le Modmee Character Editor et les recherches de KLVS et Z-ROX.

- **Noclip.** Activez **Noclip** dans l’onglet Joueur, ou donnez-lui un raccourci, pour voler à travers tout, à pied ou en véhicule. ZQSD/WASD déplace dans la direction de la caméra, Espace / Ctrl pour monter et descendre, Maj rapide, Alt lent. Manette : stick gauche, RT / LT pour monter et descendre, A rapide. Les commandes s’affichent en bas de l’écran pendant le vol. **Vitesse du noclip** et **Transparence du noclip** se trouvent juste en dessous. Quand vous le désactivez, vous tombez de là où vous êtes, et rien ne vous blesse avant l’atterrissage. Porté depuis [Kerosene](https://github.com/ACDevkit/Kerosene).

- **Neige.** Activez **Neige (expérimental)** dans l’onglet Monde. De gros flocons légers tombent, et les rues, les toits, les voitures et les plantes blanchissent en quelques secondes, de jour comme de nuit. Les curseurs **Chute de neige** et **Neige au sol** règlent l’intensité. Les passants laissent des empreintes et les véhicules des traces de pneus, et il ne pleut pas tant qu’il y a de la neige. Une fois désactivée, la neige fond. Ce n’est qu’un effet visuel : les routes ne deviennent pas glissantes, et il coûte un peu de performances.

- **Recherche.** Tapez dans la zone **Rechercher (Ctrl+F)** en haut du menu pour trouver n’importe quelle option dans n’importe quel onglet. Les cases à cocher se basculent directement dans les résultats ; les autres résultats ouvrent leur onglet et mettent le contrôle en évidence. Cliquez dans la zone vide pour voir vos recherches récentes.

- **Favoris.** Cliquez sur l’étoile ☆ à côté d’une option pour l’ajouter aux favoris. Un onglet **Favoris** apparaît dès que vous en avez au moins un.

- **Raccourcis pour les options.** Faites un clic droit sur une option dans n’importe quel onglet, ou utilisez **Paramètres > Raccourcis des options**, puis appuyez sur une touche (les combinaisons avec Ctrl, Maj et Alt fonctionnent aussi). La touche active et désactive alors l’option depuis le jeu, et un court message dans le jeu indique le nouvel état. Idéal pour le **Super saut** (onglet Joueur) et les **Munitions explosives** (onglet Armes), tous deux repris de Kerosene.

- **Téléportation vers les contacts.** La section **Contacts** de l’onglet Carte a un bouton pour chacun : **Se téléporter chez Yasmani**, **Tyrone**, **Randy** et **Moses**, avec la même arrivée qu’un point de passage sur leur icône de la carte. Faites un clic droit sur un bouton pour lui attribuer un raccourci, comme pour les options. Sur une nouvelle installation, ils sont sur **Ctrl+F1** à **Ctrl+F4**, dans cet ordre.

- **Activer les favoris au démarrage.** Dans l’onglet Favoris, cochez **Activer automatiquement les options favorites au démarrage du trainer**. Une fois le jeu prêt, vos favoris s’activent un par un.

- **Injection automatique.** Le loader s’injecte dans le jeu dès qu’il le trouve. Il attend que le jeu tourne depuis environ 15 secondes. Si vous déchargez le trainer à la main, il n’est pas réinjecté dans la même fenêtre de jeu.

- **Pause pendant que le menu est ouvert.** Activez **Options > Mettre le jeu en pause (Échap) avant d’afficher le trainer** dans le loader. Ouvrir le trainer avec son raccourci appuie d’abord sur Échap dans le jeu, et fermer le menu appuie de nouveau sur Échap pour reprendre. Utilisez-le seulement quand le jeu n’est pas déjà en pause, sinon Échap le relance.

- **Manette.** Maintenez **RT (R2)** et appuyez sur **croix directionnelle gauche** pour ouvrir ou fermer le menu. La croix directionnelle et les deux sticks analogiques parcourent le menu (plus le stick est poussé, plus c’est rapide), **A (×)** sélectionne et **B (○)** revient en arrière ou ferme le menu, **LB / RB (L1 / R1)** changent d’onglet, **Y (△)** ajoute ou retire l’élément sélectionné des favoris. **X (□)** sur un véhicule ouvre ses couleurs de favori. Sur un curseur, la croix ou un stick gauche / droite modifie la valeur. Désactivez ce raccourci dans **Paramètres**.

- **Mises à jour automatiques.** Au démarrage, le loader cherche une nouvelle version sur GitHub, affiche les nouveautés et demande avant de l’installer. Il vérifie le téléchargement, décharge le trainer, remplace ses fichiers et redémarre. Désactivez-les avec **Options > Rechercher les mises à jour au démarrage**, ou vérifiez à la main avec **Options > Rechercher les mises à jour maintenant**. Une version refusée n’est plus proposée au démarrage.

- **Plus de langues.** Anglais, chinois simplifié, allemand, français, espagnol, italien, portugais du Brésil, néerlandais, japonais et arabe.

- **Déchargement à la fermeture.** Fermer `gta6trainer.exe` décharge le trainer des jeux dans lesquels il l’a injecté.

- **Icône du trainer.** Les programmes utilisent l’icône de GTA VI avec un badge « T » rouge.

- Nouvelles touches du menu : **Insert**/**Home** ouvrent le menu et **End** téléporte au point de passage. Vous pouvez les changer dans **Paramètres**.

- Case **Mode dieu** dans l’onglet **Joueur**, et **Munitions infinies (toutes les armes)** dans l’onglet **Armes**.

## Fonctionnalités

| Onglet | Points forts |
| --- | --- |
| Boutique | Fonction expérimentale. Achetez des biens immobiliers et des véhicules ici ou via l’appli mobile facultative. Récupérez vos revenus manuellement ou toutes les 5 minutes de jeu. Les achats sont communs à toutes vos sauvegardes. |
| Joueur | Mode dieu, santé et armure, endurance illimitée, niveau de recherche et jamais recherché, course rapide, invisibilité, pas de ragdoll, mort en un tir, pistolet de téléportation, super saut, noclip, dépôts bancaires BuckMe, aucune limite pour le liquide et BuckMe |
| Attributs | Rangs du personnage, morphologie (graisse et muscles), profil criminel et score, relation (les deux peuvent être verrouillés) et argent |
| Véhicule | Apparition parmi 329 modèles par catégorie, avec favoris et récents, peinture (couleur principale et secondaire), réparation, réparation et nettoyage automatiques, boost, nitro, pneus pare-balles, carburant infini, portes, phares, compteur de vitesse en surimpression |
| Armes | Obtenir et équiper des armes, collections d’armes, recharge, munitions infinies et munitions explosives |
| Carte | Téléportation au point de passage et automatique, lieux enregistrés, coordonnées, annulation de téléportation |
| Monde | Heure et météo, neige expérimentale (de gros flocons qui blanchissent les rues, effet visuel), vitesse du jeu (0.1x-2x), densité de la circulation et des piétons, panne de courant, actions sur la zone proche |
| Scripts | Vos propres onglets et automatisations Lua |
| Paramètres | Langue, touches du menu, touche du point de passage et raccourcis des options |

L’interface est disponible en anglais, chinois simplifié, allemand, français, espagnol, italien, portugais du Brésil, néerlandais, japonais et arabe. Par défaut, elle suit la langue d’affichage de Windows et se rabat sur l’anglais. Pour en choisir une autre, utilisez **Langue** dans le loader. Votre choix, vos favoris et vos paramètres sont enregistrés pour votre compte Windows.

## Scripts Lua

Placez des fichiers `.lua` dans `%LOCALAPPDATA%\gta6master\scripts` puis cliquez sur **Recharger les scripts** dans l’onglet **Scripts**. Les scripts peuvent ajouter des onglets, basculer les options du trainer, appeler les Natives du jeu et lire la mémoire. Voir la [référence Lua](lua-scripting.md) (en anglais) et les [exemples](../examples/).

## Ligne de commande

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
```

## Dépannage

- Les journaux se trouvent dans `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. L’onglet **Journaux** affiche les derniers messages.
- Si des options restent grisées, le jeu est encore en chargement. Patientez un instant. Le trainer réessaie pendant quelques minutes après l’injection.
- Beaucoup de fonctionnalités n’ont pas été entièrement testées en jeu. Signalez tout ce qui ne fonctionne pas correctement.

## Compilation

Il faut Visual Studio avec la charge de travail « Développement Desktop en C++ » et CMake 3.24 ou plus récent.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Les programmes sont générés dans `build\bin\Release`. GitHub Actions construit aussi un ZIP Release à chaque push sur `main`.

## Crédits

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** d’oakboat et ses contributeurs est le trainer d’origine. Presque tout ici vient de ce projet. Pensez à lui donner une étoile et à le soutenir.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** et **[Lua](https://www.lua.org/)** sont utilisés sous leurs propres licences, incluses dans le ZIP de la release.
- Les adresses de certains logements et commerces de la boutique s’appuient sur les données de lieux de **[gtadb.org](https://map.gtadb.org)** et de ses contributeurs ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), déplacées dans la rue devant) et sur **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)** de jeanropke.

## Astuce : la fin heureuse

GTA VI a une fin heureuse, **Two Years Later** (Deux ans plus tard), où Jason et Lucia survivent et restent ensemble avec leur fils. Spoilers sur la fin de l’histoire ci-dessous.

<details>
<summary>Comment obtenir la fin <b>Two Years Later</b></summary>

**1. Avant la dernière mission**

| Condition | Requis | Dans le trainer |
| --- | --- | --- |
| Relation | 🔥 Niveau maximum (4/4) | Onglet **Attributs** : réglez **Points de relation** sur 100, cliquez sur **Appliquer la relation**, puis activez **Verrouiller la relation** |
| Profil criminel de Jason | Professionnel | Onglet **Attributs** : choisissez **Professionnel** dans **Profil de Jason**, puis activez **Verrouiller le profil de Jason** |
| Profil criminel de Lucia | Professionnel | Onglet **Attributs** : choisissez **Professionnel** dans **Profil de Lucia**, puis activez **Verrouiller le profil de Lucia** |
| Épargne familiale BuckMe | 2 000 000 $ | Onglet **Joueur**, **BuckMe (banque)** : déposez l’argent, puis transférez-le vers l’épargne familiale dans le jeu |

L’argent doit être sur l’épargne familiale. L’argent des comptes personnels ne compte pas.

**2. Choix dans la mission finale**

1. Tirez sur Méndez et refusez son marché.
2. Sur le pont, choisissez **Swim for It** (Fuir à la nage).
3. Quand **Exit** (Sortir) apparaît, sortez de la voiture avec Lucia avant la fin du temps.
4. Jason doit sortir sans arme.

**3. Que se passe-t-il dans la fin heureuse ?**

Jason est arrêté et Lucia s’enfuit. Deux ans plus tard, elle utilise l’argent pour lui rendre sa liberté, et ils repartent ensemble avec leur fils.

Si vous avez déjà terminé l’histoire, vous n’avez pas forcément besoin de recommencer. Après le générique, vous pouvez encore améliorer les profils criminels et mettre de l’argent de côté. Le niveau de relation reste toutefois figé, il faudra donc peut-être une sauvegarde plus ancienne.

</details>
