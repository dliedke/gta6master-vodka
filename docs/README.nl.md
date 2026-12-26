# GTA VI Trainer

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | **Nederlands** | [日本語](README.ja.md) | [العربية](README.ar.md)

Een singleplayer-trainer voor GTA VI op Windows x64. Dit is een fork van [oakboat/gta6master](https://github.com/oakboat/gta6master) met verbeteringen.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Maakt de trainer je spel leuker? Trakteer me dan op een kopje koffie. Zo blijven de updates komen. Heel erg bedankt voor je steun! ❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="Favorieten"><br><em>Tabblad Favorieten: je voertuigen en opties op één plek</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="Voertuig"><br><em>Tabblad Voertuig: spawnen uit 329 modellen</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="Sneeuw 's nachts"><br><em>Sneeuw 's nachts (tabblad Wereld)</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="Sneeuw overdag"><br><em>Sneeuw overdag (tabblad Wereld)</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="Bandensporen in de sneeuw" width="50%"><br><em>Bandensporen in de sneeuw (tabblad Wereld)</em></td>
  </tr>
</table>

## Snel aan de slag

1. Start het spel en laad de verhaalmodus.
2. Start `gta6trainer.exe`. Houd `gta6trainer.dll` en `gta6trainer-cli.exe` in dezelfde map.
3. De trainer injecteert zichzelf automatisch in het spel. Wil je zelf een venster kiezen, zet dan automatisch injecteren uit in het menu **Opties**, selecteer het venster en klik op **DLL injecteren**.
4. Druk in het spel op **Insert** of **Home** om het menu te openen. Druk op **Esc** of klik op **X** om het te sluiten.
5. Om de trainer te verwijderen zonder het spel te sluiten, klik je op **DLL ontladen** of sluit je gewoon `gta6trainer.exe`. Bij het sluiten ontlaadt de loader de trainer uit alle spellen waarin hij is geïnjecteerd.

Injecteer in het spel zelf, niet in de launcher. Zolang het menu open is, leest het spel je toetsenbord en muis niet. De experimentele native modus van Tequila werkt ook, behalve **Sneeuw**.

## Waarschuwingen van de virusscanner

Virusscanners merken gametrainers vaak ten onrechte aan als malware (vals alarm), en deze is geen uitzondering. Windows Defender kan hem `Wacatac`, `Bearfoos` of iets dergelijks noemen. Dat komt doordat een trainer een DLL in een ander programma injecteert, zoals sommige malware ook doet, en doordat deze bestanden geen certificaat voor codeondertekening hebben. Alle broncode staat in deze repository, dus je kunt die lezen of zelf bouwen.

1. Download de trainer alleen van de [releasepagina](https://github.com/dliedke/gta6trainer/releases) en vergelijk de SHA-256 van het ZIP-bestand met die in de release-opmerkingen. Klopt die niet, verwijder het bestand dan.
2. Maak een map alleen voor de trainer en sluit alleen die map uit. In PowerShell als administrator, met je eigen pad:

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. Pak het ZIP-bestand uit in die map. Heeft de virusscanner al een bestand verwijderd, pak het dan opnieuw uit.

Defender controleert een uitgesloten map niet meer, dus bewaar er niets anders in en zet de virusscanner nooit helemaal uit. Zo maak je de uitsluiting ongedaan:

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

Bouw je de trainer zelf, sluit dan de map `build` op dezelfde manier uit.

## Nieuw in deze fork

- **Winkel (experimenteel).** Koop huizen, bedrijven en voertuigen met geld uit het spel. Zet **Meer aanbod in de telefoonapp** aan om ook via **Vice City Real Estate** op de telefoon van je personage te winkelen. Huizen en bedrijven leveren geld op terwijl je speelt. **Erheen gaan** brengt je naar elk huis of bedrijf, ook voordat je het koopt.

- **Geen geldlimiet.** In de game kun je maar $ 20.000 bij je hebben, en BuckMe kan pas meer bevatten naarmate het verhaal vordert. Zet **Geen geldlimiet (contant en BuckMe)** aan op het tabblad Speler, en elk kan tot $ 999.999.999 bevatten. **Wil je het geld houden na het laden van een save, voeg deze optie dan toe aan je favorieten (☆)**, vink **Favoriete opties automatisch inschakelen bij het starten van de trainer** aan op het tabblad Favorieten en open de trainer voordat je de save laadt. Laad je een save terwijl de optie uit staat, dan verlaagt de game je geld tot zijn eigen limieten.

- **Lichaamsvorm.** Zet op het tabblad Attributen **Lichaamsvorm wijzigen (experimenteel)** aan en verschuif de regelaars voor **vet** en **spieren** om Lucia of Jason dikker, dunner of gespierder te maken, elk apart. Het is meteen te zien en er komt niets in je save: uitgeschakeld komt het eigen lichaam terug. Overgenomen uit Kerosene, dat voortbouwt op de Modmee Character Editor en het onderzoek van KLVS en Z-ROX.

- **Noclip.** Zet **Noclip** aan op het tabblad Speler, of geef het een sneltoets, om door alles heen te vliegen, te voet of in een voertuig. WASD beweegt in de kijkrichting van de camera, Spatie / Ctrl omhoog en omlaag, Shift snel, Alt langzaam. Controller: linkerstick, RT / LT omhoog en omlaag, A snel. Tijdens het vliegen staat de besturing onder in beeld. Direct eronder staan **Noclip-snelheid** en **Noclip-transparantie**. Als je het uitzet, val je vanaf waar je bent, en tot je landt doet niets je pijn. Overgenomen uit [Kerosene](https://github.com/ACDevkit/Kerosene).

- **Sneeuw.** Zet **Sneeuw (experimenteel)** aan op het tabblad Wereld. Er vallen grote, zachte vlokken en de straten, daken, auto's en planten worden in een paar seconden wit, overdag en 's nachts. De schuifregelaars **Sneeuwval** en **Sneeuw op de grond** bepalen hoeveel. Mensen laten voetafdrukken achter en voertuigen bandensporen, en zolang er sneeuw ligt, regent het niet. Als je het uitzet, smelt de sneeuw. Het is alleen een visueel effect: de wegen worden niet glad, en het kost wat prestaties.

- **Zoeken.** Typ in het vak **Zoeken (Ctrl+F)** boven in het menu om elke optie op elk tabblad te vinden. Selectievakjes schakel je direct in de resultaten; andere resultaten openen hun tabblad en markeren het element. Klik in het lege vak om je recente zoekopdrachten te zien.

- **Favorieten.** Klik op de ster ☆ naast een optie om die aan je favorieten toe te voegen. Zodra je er minstens één hebt, verschijnt het tabblad **Favorieten**.

- **Sneltoetsen voor opties.** Klik met de rechtermuisknop op een optie op een willekeurig tabblad, of gebruik **Instellingen > Sneltoetsen voor opties**, en druk op een toets (combinaties met Ctrl, Shift en Alt werken ook). De toets zet die optie dan in het spel aan en uit, en een kort bericht in het spel toont de nieuwe stand. Handig voor **Supersprong** (tabblad Speler) en **Explosieve munitie** (tabblad Wapens), allebei overgenomen uit Kerosene.

- **Teleporteren naar contacten.** Het onderdeel **Contacten** op het tabblad Kaart heeft een knop voor elk: **Teleporteren naar Yasmani**, **Tyrone**, **Randy** en **Moses**, met dezelfde aankomst als een waypoint op hun kaartpictogram. Klik met de rechtermuisknop op een knop om er een sneltoets aan te geven, zoals bij de opties. Bij een nieuwe installatie zitten ze in die volgorde op **Ctrl+F1** tot en met **Ctrl+F4**.

- **Favorieten aanzetten bij het starten.** Vink op het tabblad Favorieten **Favoriete opties automatisch inschakelen bij het starten van de trainer** aan. Zodra het spel klaar is, gaan je favorieten een voor een aan.

- **Automatisch injecteren.** De loader injecteert in het spel zodra hij het vindt. Hij wacht tot het spel ongeveer 15 seconden draait. Als je de trainer handmatig ontlaadt, wordt hij niet opnieuw in hetzelfde spelvenster geïnjecteerd.

- **Pauze zolang het menu open is.** Zet **Opties > Spel pauzeren (Esc) voordat de trainer verschijnt** aan in de loader. Als je de trainer met zijn sneltoets opent, wordt eerst Esc in het spel ingedrukt, en bij het sluiten van het menu nog een keer om verder te spelen. Gebruik dit alleen als het spel nog niet gepauzeerd is, anders hervat Esc het spel.

- **Controller.** Houd **RT (R2)** ingedrukt en druk op **D-pad links** om het menu te openen of te sluiten. Met de D-pad en beide analoge sticks beweeg je door het menu (hoe verder je de stick duwt, hoe sneller), **A (×)** selecteert en **B (○)** gaat terug of sluit het menu, **LB / RB (L1 / R1)** wisselen van tabblad, **Y (△)** zet het gemarkeerde item in of uit de favorieten. **X (□)** op een voertuig opent de favoriete kleuren. Op een schuifregelaar wijzigt de D-pad of een stick links / rechts de waarde. Zet de sneltoets uit bij **Instellingen**.

- **Automatische updates.** Bij het starten zoekt de loader op GitHub naar een nieuwe versie, toont hij wat er nieuw is en vraagt hij of je die wilt installeren. Hij controleert de download, ontlaadt de trainer, vervangt de bestanden en start opnieuw. Zet dit uit met **Opties > Bij opstarten op updates controleren**, of controleer handmatig met **Opties > Nu op updates controleren**. Een geweigerde versie wordt bij het starten niet opnieuw aangeboden.

- **Meer talen.** Engels, vereenvoudigd Chinees, Duits, Frans, Spaans, Italiaans, Braziliaans Portugees, Nederlands, Japans en Arabisch.

- **Ontladen bij sluiten.** Als je `gta6trainer.exe` sluit, wordt de trainer ontladen uit de spellen waarin hij is geïnjecteerd.

- **Trainerpictogram.** De programma's gebruiken het GTA VI-pictogram met een rode „T”.

- Nieuwe menutoetsen: **Insert**/**Home** openen het menu en **End** teleporteert naar het waypoint. Je kunt ze wijzigen bij **Instellingen**.

- Selectievakje **Godmodus** op het tabblad **Speler** en **Oneindige munitie (alle wapens)** op het tabblad **Wapens**.

## Functies

| Tabblad | Hoogtepunten |
| --- | --- |
| Winkel | Experimenteel. Koop vastgoed en voertuigen hier of via de optionele telefoonapp. Haal inkomsten handmatig of elke 5 minuten speeltijd op. Aankopen gelden voor al je opgeslagen spellen. |
| Speler | Godmodus, gezondheid en pantser, onbeperkt uithoudingsvermogen, wanted-niveau en nooit gezocht, snel rennen, onzichtbaarheid, geen ragdoll, in één schot dood, teleportgeweer, supersprong, noclip, BuckMe-bankstortingen, geen limiet voor contant geld en BuckMe |
| Attributen | Rangen van het personage, lichaamsvorm (vet en spieren), crimineel profiel en score, relatie (beide te vergrendelen) en geld |
| Voertuig | Spawnen uit 329 modellen per categorie, met favorieten en recent, lak (primaire en secundaire kleur), reparatie, automatisch repareren en schoonmaken, boost, nitro, kogelvrije banden, oneindige brandstof, deuren, lichten, snelheidsmeter-overlay |
| Wapens | Wapens krijgen en uitrusten, wapencollecties, munitie bijvullen, oneindige munitie en explosieve munitie |
| Kaart | Teleporteren naar het waypoint en automatisch, opgeslagen locaties, coördinaten, teleport ongedaan maken |
| Wereld | Tijd en weer, experimentele sneeuw (zachte vlokken die de straten wit maken, een visueel effect), spelsnelheid (0.1x-2x), verkeers- en voetgangersdichtheid, stroomuitval, acties in de omgeving |
| Scripts | Je eigen Lua-tabbladen en automatiseringen |
| Instellingen | Taal, menutoetsen, waypoint-toets en sneltoetsen voor opties |

De interface is beschikbaar in het Engels, vereenvoudigd Chinees, Duits, Frans, Spaans, Italiaans, Braziliaans Portugees, Nederlands, Japans en Arabisch. Standaard volgt hij de weergavetaal van Windows en anders Engels. Kies een andere taal via **Taal** in de loader. Je keuze, favorieten en instellingen worden voor je Windows-account opgeslagen.

## Lua-scripts

Zet `.lua`-bestanden in `%LOCALAPPDATA%\gta6master\scripts` en klik op **Scripts opnieuw laden** op het tabblad **Scripts**. Scripts kunnen tabbladen toevoegen, traineropties schakelen, Natives van het spel aanroepen en geheugen lezen. Zie de [Lua-referentie](lua-scripting.md) (in het Engels) en de [voorbeelden](../examples/).

## Opdrachtregel

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
```

## Problemen oplossen

- De logs staan in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. Het tabblad **Logboeken** toont de nieuwste berichten.
- Als opties grijs blijven, is het spel nog aan het laden. Wacht even. De trainer blijft na het injecteren nog een paar minuten opnieuw proberen.
- Veel functies zijn nog niet volledig in het spel getest. Meld alles wat niet goed werkt.

## Bouwen

Je hebt Visual Studio nodig met de workload "Desktopontwikkeling met C++" en CMake 3.24 of nieuwer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

De programma's komen in `build\bin\Release`. GitHub Actions bouwt ook bij elke push naar `main` een Release-ZIP.

## Dankwoord

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** van oakboat en bijdragers is de oorspronkelijke trainer. Bijna alles hier komt uit dat project. Geef het een ster en steun het.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** en **[Lua](https://www.lua.org/)** worden gebruikt onder hun eigen licenties, die in de release-ZIP zitten.
- De adressen van sommige huizen en bedrijven in de winkel zijn gebaseerd op plaatsgegevens van **[gtadb.org](https://map.gtadb.org)** en bijdragers ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), verplaatst naar de straat ervoor) en op **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)** van jeanropke.

## Tip: het happy end

GTA VI heeft een happy end, **Two Years Later** (Twee jaar later), waarin Jason en Lucia overleven en samen met hun zoon verder gaan. Hieronder staan spoilers over het einde van het verhaal.

<details>
<summary>Zo krijg je het einde <b>Two Years Later</b></summary>

**1. Voor de laatste missie**

| Voorwaarde | Nodig | In de trainer |
| --- | --- | --- |
| Relatie | 🔥 Hoogste niveau (4/4) | Tab **Attributen**: zet **Relatiepunten** op 100, klik op **Relatie toepassen** en zet **Relatie vergrendelen** aan |
| Crimineel profiel van Jason | Professional | Tab **Attributen**: kies **Professional** bij **Profiel van Jason** en zet **Profiel van Jason vergrendelen** aan |
| Crimineel profiel van Lucia | Professional | Tab **Attributen**: kies **Professional** bij **Profiel van Lucia** en zet **Profiel van Lucia vergrendelen** aan |
| BuckMe-gezinsspaarrekening | $ 2.000.000 | Tab **Speler**, **BuckMe (bank)**: stort het geld en zet het daarna in het spel over naar de gezinsspaarrekening |

Het geld moet op de gezinsspaarrekening staan. Geld op de eigen rekeningen telt niet mee.

**2. Keuzes in de laatste missie**

1. Schiet Méndez neer en weiger zijn deal.
2. Kies op de brug **Swim for It** (Wegzwemmen).
3. Als **Exit** (Uitstappen) verschijnt, stap dan met Lucia uit de auto voordat de tijd om is.
4. Jason moet ongewapend uitstappen.

**3. Wat gebeurt er in het happy end?**

Jason wordt gearresteerd en Lucia ontsnapt. Twee jaar later koopt ze hem met het geld vrij, en samen vertrekken ze met hun zoon.

Heb je het verhaal al uitgespeeld, dan hoef je niet per se opnieuw te beginnen. Na de aftiteling kun je de criminele profielen nog verbeteren en geld sparen. Het relatieniveau ligt dan wel vast, dus misschien heb je een eerdere save nodig.

</details>
