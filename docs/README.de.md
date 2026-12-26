# GTA VI Trainer

[English](../README.md) | [简体中文](README.zh-CN.md) | **Deutsch** | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Ein Einzelspieler-Trainer für GTA VI unter Windows x64. Dies ist ein Fork von [oakboat/gta6master](https://github.com/oakboat/gta6master) mit Verbesserungen.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Wenn der Trainer dein Spiel unterhaltsamer gemacht hat, spendier mir gern einen Kaffee. Das hält die Updates am Laufen. Vielen Dank für deine Unterstützung! ❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="Favoriten"><br><em>Tab Favoriten: deine Fahrzeuge und Optionen an einem Ort</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="Fahrzeug"><br><em>Tab Fahrzeug: Spawnen aus 329 Modellen</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="Schnee bei Nacht"><br><em>Schnee bei Nacht (Tab Welt)</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="Schnee am Tag"><br><em>Schnee am Tag (Tab Welt)</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="Reifenspuren im Schnee" width="50%"><br><em>Reifenspuren im Schnee (Tab Welt)</em></td>
  </tr>
</table>

## Schnellstart

1. Starte das Spiel und lade den Story-Modus.
2. Starte `gta6trainer.exe`. Lass `gta6trainer.dll` und `gta6trainer-cli.exe` im selben Ordner.
3. Der Trainer injiziert sich automatisch in das Spiel. Um selbst ein Fenster zu wählen, schalte das automatische Injizieren im Menü **Optionen** aus, wähle das Fenster und klicke auf **DLL injizieren**.
4. Drücke im Spiel **Einfg** (Insert) oder **Pos1** (Home), um das Menü zu öffnen. Mit **Esc** oder einem Klick auf **X** schließt du es.
5. Um den Trainer zu entfernen, ohne das Spiel zu beenden, klicke auf **DLL entladen** oder schließe einfach `gta6trainer.exe`. Beim Schließen entlädt der Loader den Trainer aus allen Spielen, in die er injiziert hat.

Injiziere in das Spiel selbst, nicht in den Launcher. Solange das Menü geöffnet ist, liest das Spiel weder Tastatur noch Maus. Der experimentelle native Modus von Tequila funktioniert ebenfalls, nur **Schnee** gibt es dort nicht.

## Warnungen des Virenscanners

Virenscanner stufen Trainer für Spiele oft fälschlich als Schadsoftware ein (Fehlalarm), und dieser ist keine Ausnahme. Windows Defender nennt ihn zum Beispiel `Wacatac` oder `Bearfoos`. Der Grund: Ein Trainer injiziert eine DLL in ein anderes Programm, wie es auch manche Schadsoftware tut, und diese Dateien haben kein Zertifikat für Codesignatur. Der gesamte Quellcode liegt in diesem Repository, du kannst ihn also lesen oder selbst bauen.

1. Lade den Trainer nur von der [Release-Seite](https://github.com/dliedke/gta6trainer/releases) herunter und vergleiche den SHA-256-Wert des ZIP-Archivs mit dem in den Release-Notizen. Stimmt er nicht überein, lösche die Datei.
2. Lege einen Ordner nur für den Trainer an und schließe nur diesen Ordner aus. In PowerShell als Administrator, mit deinem eigenen Pfad:

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. Entpacke das ZIP-Archiv in diesen Ordner. Hat der Virenscanner schon eine Datei entfernt, entpacke es noch einmal.

Defender prüft einen ausgeschlossenen Ordner nicht mehr. Bewahre darin also nichts anderes auf und schalte den Virenscanner nie ganz aus. So machst du den Ausschluss rückgängig:

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

Wenn du den Trainer selbst baust, schließe den Ordner `build` genauso aus.

## Neu in diesem Fork

- **Shop (experimentell).** Kaufe Häuser, Geschäfte und Fahrzeuge mit Spielgeld. Schalte **Mehr Angebote in der Handy-App** ein, um auch über **Vice City Real Estate** auf dem Handy deiner Spielfigur einzukaufen. Häuser und Geschäfte bringen dir beim Spielen Geld ein. **Hingehen** bringt dich zu jedem Haus und Geschäft, auch schon vor dem Kauf.

- **Kein Geldlimit.** Im Spiel kannst du nur 20.000 $ bei dir tragen, und BuckMe fasst erst mit der Story mehr. Schalte im Tab Spieler **Kein Geldlimit (Bargeld und BuckMe)** ein, dann fasst beides jeweils bis zu 999.999.999 $. **Damit das Geld nach dem Laden eines Spielstands bleibt, füge diese Option zu den Favoriten hinzu (☆)**, aktiviere im Tab Favoriten **Favorisierte Optionen beim Start des Trainers automatisch einschalten** und öffne den Trainer, bevor du den Spielstand lädst. Lädst du ihn bei ausgeschalteter Option, kürzt das Spiel dein Geld auf seine Limits.

- **Körperform.** Schalte im Tab Attribute **Körperform ändern (experimentell)** ein und bewege die Regler für **Fett** und **Muskeln**, um Lucia oder Jason dicker, dünner oder muskulöser zu machen, jede Figur für sich. Es zeigt sich sofort, und nichts landet im Spielstand: Ausgeschaltet kommt der eigene Körper zurück. Portiert aus Kerosene, das auf dem Modmee Character Editor und der Forschung von KLVS und Z-ROX aufbaut.

- **Noclip.** Schalte im Tab Spieler **Noclip** ein oder lege eine Taste dafür fest, um durch alles hindurchzufliegen, zu Fuß oder im Fahrzeug. WASD bewegt in Blickrichtung der Kamera, Leertaste / Strg hoch und runter, Umschalt schnell, Alt langsam. Controller: linker Stick, RT / LT hoch und runter, A schnell. Beim Fliegen steht die Steuerung unten im Bild. Direkt darunter stehen **Noclip-Tempo** und **Noclip-Transparenz**. Beim Ausschalten fällst du dort herunter, wo du bist, und bis zur Landung verletzt dich nichts. Portiert aus [Kerosene](https://github.com/ACDevkit/Kerosene).

- **Schnee.** Schalte im Tab Welt **Schnee (experimentell)** ein. Große, weiche Flocken fallen, und Straßen, Dächer, Autos und Pflanzen werden in wenigen Sekunden weiß, bei Tag und bei Nacht. Die Regler **Schneefall** und **Schnee am Boden** bestimmen, wie viel. Menschen hinterlassen Fußspuren und Fahrzeuge Reifenspuren, und solange Schnee liegt, regnet es nicht. Beim Ausschalten schmilzt der Schnee. Das ist nur ein optischer Effekt: Die Straßen werden nicht rutschig, und er kostet etwas Leistung.

- **Suche.** Tippe in das Feld **Suchen (Strg+F)** oben im Menü, um jede Option auf jedem Tab zu finden. Kontrollkästchen lassen sich direkt in den Ergebnissen umschalten; andere Ergebnisse öffnen ihren Tab und heben das Element hervor. Ein Klick in das leere Feld zeigt deine letzten Suchen.

- **Favoriten.** Klicke auf den ☆-Stern neben einer Option, um sie zu den Favoriten hinzuzufügen. Sobald es mindestens einen Favoriten gibt, erscheint der Tab **Favoriten**.

- **Tasten für Optionen.** Klicke eine Option in einem beliebigen Tab mit der rechten Maustaste an oder nutze **Einstellungen > Tasten für Optionen** und drücke eine Taste (auch Kombinationen mit Strg, Umschalt und Alt). Die Taste schaltet die Option dann im Spiel ein und aus, und eine kurze Meldung im Spiel zeigt den neuen Zustand. Praktisch für **Supersprung** (Tab Spieler) und **Explosive Munition** (Tab Waffen), beide aus Kerosene übernommen.

- **Zu Kontakten teleportieren.** Der Abschnitt **Kontakte** im Tab Karte hat je eine Schaltfläche **Zu Yasmani teleportieren**, **Tyrone**, **Randy** und **Moses**; du landest dort, wo ein Wegpunkt auf ihrem Kartensymbol dich hinbringt. Mit Rechtsklick gibst du einer Schaltfläche eine Taste, wie bei den Optionen. Bei einer Neuinstallation liegen sie in dieser Reihenfolge auf **Strg+F1** bis **Strg+F4**.

- **Favoriten beim Start einschalten.** Aktiviere im Tab Favoriten **Favorisierte Optionen beim Start des Trainers automatisch einschalten**. Sobald das Spiel bereit ist, werden deine Favoriten nacheinander eingeschaltet.

- **Automatisches Injizieren.** Der Loader injiziert in das Spiel, sobald er es findet. Er wartet, bis das Spiel etwa 15 Sekunden läuft. Wenn du den Trainer manuell entlädst, wird er nicht erneut in dasselbe Spielfenster injiziert.

- **Pause, solange das Menü offen ist.** Schalte im Loader **Optionen > Spiel vor dem Anzeigen des Trainers pausieren (Esc)** ein. Beim Öffnen des Trainers per Hotkey wird im Spiel zuerst Esc gedrückt und beim Schließen des Menüs erneut, damit das Spiel weiterläuft. Nutze das nur, wenn das Spiel nicht schon pausiert ist, sonst setzt Esc es fort.

- **Controller.** Halte **RT (R2)** gedrückt und drücke **Steuerkreuz links**, um das Menü zu öffnen oder zu schließen. Mit dem Steuerkreuz und beiden Analogsticks bewegst du dich durch das Menü (je weiter der Stick, desto schneller), **A (×)** wählt aus, **B (○)** geht zurück oder schließt das Menü, **LB / RB (L1 / R1)** wechseln den Tab, **Y (△)** fügt das markierte Element den Favoriten hinzu oder entfernt es. **X (□)** öffnet bei einem Fahrzeug die Favoritenfarben. Auf einem Schieberegler ändert das Steuerkreuz oder ein Stick links / rechts den Wert. Die Tastenkombination lässt sich unter **Einstellungen** abschalten.

- **Automatische Updates.** Der Loader sucht beim Start auf GitHub nach einer neuen Version, zeigt die Neuerungen und fragt vor der Installation nach. Er prüft den Download, entlädt den Trainer, ersetzt seine Dateien und startet neu. Abschalten kannst du das mit **Optionen > Beim Start nach Updates suchen**, manuell prüfen mit **Optionen > Jetzt nach Updates suchen**. Eine abgelehnte Version wird beim Start nicht erneut angeboten.

- **Mehr Sprachen.** Englisch, vereinfachtes Chinesisch, Deutsch, Französisch, Spanisch, Italienisch, brasilianisches Portugiesisch, Niederländisch, Japanisch und Arabisch.

- **Entladen beim Schließen.** Das Schließen von `gta6trainer.exe` entlädt den Trainer aus den Spielen, in die er injiziert hat.

- **Trainer-Symbol.** Die Programme verwenden das GTA-VI-Symbol mit einem roten „T“.

- Neue Menütasten: **Insert**/**Home** öffnen das Menü, **End** teleportiert zum Wegpunkt. Du kannst sie unter **Einstellungen** ändern.

- Checkbox **Gottmodus** im Tab **Spieler** und **Unbegrenzte Munition (alle Waffen)** im Tab **Waffen**.

## Funktionen

| Tab | Highlights |
| --- | --- |
| Shop | Experimentell. Kaufe Immobilien und Fahrzeuge hier oder über die optionale Handy-App. Hole Einnahmen manuell oder alle 5 Spielminuten ab. Käufe gelten für alle Spielstände. |
| Spieler | Gottmodus, Gesundheit und Panzerung, unbegrenzte Ausdauer, Fahndungslevel und nie gesucht, schnelles Laufen, Unsichtbarkeit, kein Ragdoll, One-Shot-Kill, Teleport-Waffe, Supersprung, Noclip, BuckMe-Bankeinzahlungen, kein Limit für Bargeld und BuckMe |
| Attribute | Charakterränge, Körperform (Fett und Muskeln), kriminelles Profil und Wert, Beziehung (beides sperrbar) und Geld |
| Fahrzeug | Spawnen aus 329 Modellen nach Kategorie, mit Favoriten und zuletzt erzeugten, Lackierung (Primär- und Sekundärfarbe), Reparatur, automatische Reparatur und Reinigung, Boost, Nitro, kugelsichere Reifen, unbegrenzter Treibstoff, Türen, Lichter, Tacho-Overlay |
| Waffen | Waffen erhalten und ausrüsten, Waffensammlungen, Munition auffüllen, unbegrenzte Munition und explosive Munition |
| Karte | Teleport zum Wegpunkt und Auto-Teleport, gespeicherte Orte, Koordinaten, Teleport rückgängig machen |
| Welt | Zeit und Wetter, experimenteller Schnee (weiche Flocken, die die Straßen weiß färben, nur optisch), Spieltempo (0.1x-2x), Verkehrs- und Fußgängerdichte, Stromausfall, Aktionen in der Umgebung |
| Skripte | Eigene Lua-Tabs und Automatisierungen |
| Einstellungen | Sprache, Menütasten, Wegpunkt-Taste und Tasten für Optionen |

Die Oberfläche gibt es auf Englisch, vereinfachtem Chinesisch, Deutsch, Französisch, Spanisch, Italienisch, brasilianischem Portugiesisch, Niederländisch, Japanisch und Arabisch. Standardmäßig folgt sie der Anzeigesprache von Windows und fällt sonst auf Englisch zurück. Eine andere Sprache wählst du im Loader unter **Sprache**. Deine Auswahl, Favoriten und Einstellungen werden für dein Windows-Konto gespeichert.

## Lua-Skripte

Lege `.lua`-Dateien in `%LOCALAPPDATA%\gta6master\scripts` ab und klicke im Tab **Skripte** auf **Skripte neu laden**. Skripte können Tabs hinzufügen, Trainer-Optionen schalten, Natives des Spiels aufrufen und Speicher lesen. Siehe die [Lua-Referenz](lua-scripting.md) (auf Englisch) und die [Beispiele](../examples/).

## Kommandozeile

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
```

## Fehlerbehebung

- Die Logs liegen in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. Der Tab **Logs** zeigt die neuesten Meldungen.
- Wenn Optionen ausgegraut bleiben, lädt das Spiel noch. Warte einen Moment. Der Trainer versucht es nach dem Injizieren noch einige Minuten lang weiter.
- Viele Funktionen wurden im Spiel noch nicht vollständig getestet. Bitte melde alles, was nicht richtig funktioniert.

## Bauen

Du brauchst Visual Studio mit der Workload „Desktopentwicklung mit C++“ und CMake 3.24 oder neuer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Die Programme landen in `build\bin\Release`. GitHub Actions baut außerdem bei jedem Push auf `main` ein Release-ZIP.

## Danksagung

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** von oakboat und Mitwirkenden ist der ursprüngliche Trainer. Fast alles hier stammt aus diesem Projekt. Bitte gib ihm einen Stern und unterstütze es.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** und **[Lua](https://www.lua.org/)** werden unter ihren eigenen Lizenzen verwendet, die dem Release-ZIP beiliegen.
- Die Adressen einiger Häuser und Geschäfte im Shop beruhen auf Ortsdaten von **[gtadb.org](https://map.gtadb.org)** und Mitwirkenden ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), auf die Straße davor verschoben) und auf **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)** von jeanropke.

## Tipp: das Happy End

GTA VI hat ein Happy End, **Two Years Later** (Zwei Jahre später), in dem Jason und Lucia überleben und mit ihrem Sohn zusammenbleiben. Unten folgen Spoiler zum Ende der Geschichte.

<details>
<summary>So erreichst du das Ende <b>Two Years Later</b></summary>

**1. Vor der letzten Mission**

| Voraussetzung | Nötig | Im Trainer |
| --- | --- | --- |
| Beziehung | 🔥 Höchste Stufe (4/4) | Tab **Attribute**: **Beziehungspunkte** auf 100 setzen, **Beziehung anwenden** klicken, dann **Beziehung sperren** einschalten |
| Jasons kriminelles Profil | Profi | Tab **Attribute**: in **Jasons Profil** **Profi** wählen, dann **Jasons Profil sperren** einschalten |
| Lucias kriminelles Profil | Profi | Tab **Attribute**: in **Lucias Profil** **Profi** wählen, dann **Lucias Profil sperren** einschalten |
| BuckMe-Familiensparkonto | 2.000.000 $ | Tab **Spieler**, **BuckMe (Bank)**: das Geld einzahlen und im Spiel aufs Familiensparkonto verschieben |

Das Geld muss auf dem Familiensparkonto liegen. Geld auf den eigenen Konten zählt nicht.

**2. Entscheidungen in der letzten Mission**

1. Erschieße Méndez und lehne seinen Deal ab.
2. Wähle auf der Brücke **Swim for It** (Wegschwimmen).
3. Wenn **Exit** (Aussteigen) erscheint, steig mit Lucia aus dem Auto, bevor die Zeit abläuft.
4. Jason muss unbewaffnet aussteigen.

**3. Was passiert im Happy End?**

Jason wird verhaftet, Lucia entkommt. Zwei Jahre später kauft sie ihn mit dem Geld frei, und die beiden gehen mit ihrem Sohn zusammen fort.

Wenn du die Geschichte schon beendet hast, musst du nicht unbedingt neu anfangen. Nach dem Abspann kannst du die kriminellen Profile noch verbessern und Geld sparen. Die Beziehungsstufe bleibt aber fest, deshalb brauchst du eventuell einen früheren Spielstand.

</details>
