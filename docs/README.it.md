# GTA VI Trainer

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | **Italiano** | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Un trainer per la modalità giocatore singolo di GTA VI su Windows x64. È un fork di [oakboat/gta6master](https://github.com/oakboat/gta6master) con miglioramenti.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Se il trainer ha reso il tuo gioco più divertente, offrimi un caffè. Aiuta a continuare con gli aggiornamenti. Grazie mille per il supporto! ❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="Preferiti"><br><em>Scheda Preferiti: i tuoi veicoli e le tue opzioni in un solo posto</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="Veicolo"><br><em>Scheda Veicolo: generazione tra 329 modelli</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="Neve di notte"><br><em>Neve di notte (scheda Mondo)</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="Neve di giorno"><br><em>Neve di giorno (scheda Mondo)</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="Tracce di pneumatici nella neve" width="50%"><br><em>Tracce di pneumatici nella neve (scheda Mondo)</em></td>
  </tr>
</table>

## Avvio rapido

1. Avvia il gioco e carica la modalità Storia.
2. Esegui `gta6trainer.exe`. Tieni `gta6trainer.dll` e `gta6trainer-cli.exe` nella stessa cartella.
3. Il trainer si inietta automaticamente nel gioco. Per scegliere tu una finestra, disattiva l'iniezione automatica nel menu **Opzioni**, seleziona la finestra e fai clic su **Inietta DLL**.
4. Nel gioco, premi **Ins** (Insert) o **Home** per aprire il menu. Premi **Esc** o fai clic su **X** per chiuderlo.
5. Per rimuovere il trainer senza chiudere il gioco, fai clic su **Scarica DLL** o chiudi semplicemente `gta6trainer.exe`. Chiudendo il loader, il trainer viene scaricato da tutti i giochi in cui era stato iniettato.

Inietta nel gioco, non nel suo launcher. Mentre il menu è aperto, il gioco non legge tastiera e mouse. Funziona anche la modalità nativa sperimentale di Tequila, tranne la **Neve**.

## Avvisi dell'antivirus

Gli antivirus segnalano spesso per errore i trainer dei giochi (falso positivo), e questo non fa eccezione. Windows Defender può chiamarlo `Wacatac`, `Bearfoos` o in modo simile. Succede perché un trainer inietta una DLL in un altro programma, come fanno alcuni malware, e perché questi file non hanno un certificato di firma del codice. Tutto il codice sorgente è in questo repository, quindi puoi leggerlo o compilarlo da te.

1. Scarica il trainer solo dalla [pagina delle release](https://github.com/dliedke/gta6trainer/releases) e confronta lo SHA-256 dello ZIP con quello nelle note di rilascio. Se non corrisponde, elimina il file.
2. Crea una cartella solo per il trainer ed escludi soltanto quella cartella. In PowerShell come amministratore, con il tuo percorso:

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. Estrai lo ZIP in quella cartella. Se l'antivirus ha già rimosso un file, estrailo di nuovo.

Defender non controlla più una cartella esclusa, quindi non tenerci altro e non disattivare mai del tutto l'antivirus. Per annullare l'esclusione:

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

Se compili il trainer da te, escludi la cartella `build` allo stesso modo.

## Novità di questo fork

- **Negozio (sperimentale).** Compra case, attività e veicoli con i soldi del gioco. Attiva **Più offerte nell'app del telefono** per fare acquisti anche su **Vice City Real Estate** dal telefono del personaggio. Le case e le attività generano entrate mentre giochi. **Vai lì** ti porta a qualsiasi casa o attività, anche prima di comprarla.

- **Nessun limite di denaro.** Il gioco ti fa portare solo 20.000 $, e BuckMe ne contiene di più solo con l'avanzare della storia. Attiva **Nessun limite di denaro (contanti e BuckMe)** nella scheda Giocatore e ciascuno potrà contenere fino a 999.999.999 $. **Per conservare il denaro dopo aver caricato un salvataggio, aggiungi questa opzione ai preferiti (☆)**, spunta **Attiva automaticamente le opzioni preferite all'avvio del trainer** nella scheda Preferiti e apri il trainer prima di caricare il salvataggio. Se lo carichi con l'opzione disattivata, il gioco riduce il denaro ai suoi limiti.

- **Forma del corpo.** Nella scheda Attributi, attiva **Cambia la forma del corpo (sperimentale)** e sposta i cursori di **grasso** e **muscoli** per rendere Lucia o Jason più grassi, più magri o più muscolosi, ognuno per conto suo. Si vede subito e nulla finisce nel salvataggio: disattivandolo torna il corpo originale. Portato da Kerosene, che si basa sul Modmee Character Editor e sulle ricerche di KLVS e Z-ROX.

- **Noclip.** Attiva **Noclip** nella scheda Giocatore, o assegnagli un tasto rapido, per volare attraverso tutto, a piedi o in un veicolo. WASD muove nella direzione della telecamera, Spazio / Ctrl per salire e scendere, Maiusc veloce, Alt lento. Controller: levetta sinistra, RT / LT per salire e scendere, A veloce. Durante il volo i comandi sono mostrati in fondo allo schermo. Subito sotto trovi **Velocità del noclip** e **Trasparenza del noclip**. Disattivandolo cadi da dove ti trovi, e nulla ti ferisce finché non atterri. Portato da [Kerosene](https://github.com/ACDevkit/Kerosene).

- **Neve.** Attiva **Neve (sperimentale)** nella scheda Mondo. Cadono fiocchi grandi e soffici, e strade, tetti, auto e piante diventano bianchi in pochi secondi, di giorno e di notte. I cursori **Intensità della nevicata** e **Neve a terra** regolano la quantità. Le persone lasciano impronte e i veicoli tracce di pneumatici, e finché c'è la neve non piove. Quando la disattivi, la neve si scioglie. È solo un effetto visivo: le strade non diventano scivolose, e riduce un po' le prestazioni.

- **Ricerca.** Scrivi nella casella **Cerca (Ctrl+F)** in alto nel menu per trovare qualsiasi opzione in qualsiasi scheda. Le caselle di controllo si attivano direttamente nei risultati; gli altri risultati aprono la loro scheda ed evidenziano il controllo. Fai clic sulla casella vuota per vedere le ricerche recenti.

- **Preferiti.** Fai clic sulla stella ☆ accanto a un'opzione per aggiungerla ai preferiti. La scheda **Preferiti** compare quando ne hai almeno uno.

- **Tasti rapidi per le opzioni.** Fai clic destro su un'opzione in qualsiasi scheda, oppure usa **Impostazioni > Tasti rapidi delle opzioni**, e premi un tasto (funzionano anche le combinazioni con Ctrl, Maiusc e Alt). Il tasto attiva e disattiva poi l'opzione dal gioco, e un breve messaggio nel gioco mostra il nuovo stato. Utile per il **Super salto** (scheda Giocatore) e le **Munizioni esplosive** (scheda Armi), entrambi presi da Kerosene.

- **Teletrasporto dai contatti.** La sezione **Contatti** della scheda Mappa ha un pulsante per ciascuno: **Teletrasporto da Yasmani**, **Tyrone**, **Randy** e **Moses**, con lo stesso arrivo di un waypoint sulla loro icona della mappa. Fai clic destro su un pulsante per assegnargli un tasto rapido, come per le opzioni. In una nuova installazione sono su **Ctrl+F1** - **Ctrl+F4**, in quest’ordine.

- **Attiva i preferiti all'avvio.** Nella scheda Preferiti, spunta **Attiva automaticamente le opzioni preferite all'avvio del trainer**. Quando il gioco è pronto, i preferiti si attivano uno alla volta.

- **Iniezione automatica.** Il loader si inietta nel gioco appena lo trova. Aspetta che il gioco sia in esecuzione da circa 15 secondi. Se scarichi il trainer a mano, non viene iniettato di nuovo nella stessa finestra di gioco.

- **Pausa con il menu aperto.** Attiva **Opzioni > Metti in pausa il gioco (Esc) prima di mostrare il trainer** nel loader. Aprendo il trainer con il suo tasto, prima viene premuto Esc nel gioco, e chiudendo il menu Esc viene premuto di nuovo per riprendere. Usalo solo quando il gioco non è già in pausa, altrimenti Esc lo fa ripartire.

- **Controller.** Tieni premuto **RT (R2)** e premi **croce direzionale sinistra** per aprire o chiudere il menu. La croce direzionale e le due levette analogiche si spostano nel menu (più inclini la levetta, più è veloce), **A (×)** seleziona e **B (○)** torna indietro o chiude il menu, **LB / RB (L1 / R1)** cambiano scheda, **Y (△)** aggiunge o rimuove dai preferiti l’elemento evidenziato. **X (□)** su un veicolo apre i suoi colori da preferito. Su un cursore, la croce o una levetta sinistra / destra cambia il valore. Puoi disattivare la scorciatoia in **Impostazioni**.

- **Aggiornamenti automatici.** All'avvio il loader cerca una nuova versione su GitHub, mostra le novità e chiede prima di installarla. Verifica il download, scarica il trainer dal gioco, sostituisce i file e si riavvia. Disattivali con **Opzioni > Cerca aggiornamenti all'avvio**, oppure controlla a mano con **Opzioni > Cerca aggiornamenti ora**. Una versione rifiutata non viene più proposta all'avvio.

- **Più lingue.** Inglese, cinese semplificato, tedesco, francese, spagnolo, italiano, portoghese brasiliano, olandese, giapponese e arabo.

- **Scaricamento alla chiusura.** Chiudere `gta6trainer.exe` scarica il trainer dai giochi in cui era stato iniettato.

- **Icona del trainer.** I programmi usano l'icona di GTA VI con un badge «T» rosso.

- Nuovi tasti del menu: **Insert**/**Home** aprono il menu e **End** teletrasporta al waypoint. Puoi cambiarli in **Impostazioni**.

- Casella **Modalità dio** nella scheda **Giocatore** e **Munizioni infinite (tutte le armi)** nella scheda **Armi**.

## Funzionalità

| Scheda | In evidenza |
| --- | --- |
| Negozio | Sperimentale. Acquista immobili e veicoli qui o tramite l’app facoltativa sul telefono. Riscuoti le entrate manualmente o ogni 5 minuti di gioco. Gli acquisti valgono per tutti i salvataggi. |
| Giocatore | Modalità dio, salute e armatura, stamina illimitata, livello di ricercato e mai ricercato, corsa veloce, invisibilità, niente ragdoll, uccisione con un colpo, pistola teletrasporto, super salto, noclip, depositi bancari BuckMe, nessun limite per contanti e BuckMe |
| Attributi | Gradi del personaggio, forma del corpo (grasso e muscoli), profilo criminale e punteggio, relazione (entrambi bloccabili) e denaro |
| Veicolo | Generazione tra 329 modelli per categoria, con preferiti e recenti, verniciatura (colore primario e secondario), riparazione, riparazione e pulizia automatiche, boost, nitro, gomme antiproiettile, carburante infinito, portiere, luci, tachimetro in sovrimpressione |
| Armi | Ottieni ed equipaggia armi, collezioni di armi, ricarica, munizioni infinite e munizioni esplosive |
| Mappa | Teletrasporto al waypoint e automatico, posizioni salvate, coordinate, annulla teletrasporto |
| Mondo | Ora e meteo, neve sperimentale (fiocchi soffici che imbiancano le strade, effetto visivo), velocità di gioco (0.1x-2x), densità di traffico e pedoni, blackout, azioni nella zona vicina |
| Script | Le tue schede e automazioni Lua |
| Impostazioni | Lingua, tasti del menu, tasto del waypoint e tasti rapidi delle opzioni |

L'interfaccia è disponibile in inglese, cinese semplificato, tedesco, francese, spagnolo, italiano, portoghese brasiliano, olandese, giapponese e arabo. Per impostazione predefinita segue la lingua di visualizzazione di Windows, altrimenti usa l'inglese. Per sceglierne un'altra usa **Lingua** nel loader. La scelta, i preferiti e le impostazioni vengono salvati per il tuo account Windows.

## Script Lua

Metti i file `.lua` in `%LOCALAPPDATA%\gta6master\scripts` e fai clic su **Ricarica script** nella scheda **Script**. Gli script possono aggiungere schede, attivare opzioni del trainer, chiamare le Native del gioco e leggere la memoria. Vedi il [riferimento Lua](lua-scripting.md) (in inglese) e gli [esempi](../examples/).

## Riga di comando

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
```

## Risoluzione dei problemi

- I log si trovano in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. La scheda **Log** mostra gli ultimi messaggi.
- Se le opzioni restano in grigio, il gioco sta ancora caricando. Attendi un momento. Il trainer continua a riprovare per qualche minuto dopo l'iniezione.
- Molte funzionalità non sono state testate a fondo nel gioco. Segnala qualsiasi cosa non funzioni bene.

## Compilazione

Serve Visual Studio con il carico di lavoro «Sviluppo di applicazioni desktop con C++» e CMake 3.24 o successivo.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

I programmi vengono creati in `build\bin\Release`. GitHub Actions crea anche uno ZIP Release a ogni push su `main`.

## Crediti

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** di oakboat e collaboratori è il trainer originale. Quasi tutto qui viene da quel progetto. Lasciagli una stella e sostienilo.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** e **[Lua](https://www.lua.org/)** sono usati secondo le rispettive licenze, incluse nello ZIP della release.
- Gli indirizzi di alcune case e attività del negozio si basano sui dati dei luoghi di **[gtadb.org](https://map.gtadb.org)** e collaboratori ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), spostati sulla strada davanti) e su **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)** di jeanropke.

## Suggerimento: il finale felice

GTA VI ha un finale felice, **Two Years Later** (Due anni dopo), in cui Jason e Lucia sopravvivono e restano insieme con il figlio. Più sotto ci sono spoiler sul finale della storia.

<details>
<summary>Come ottenere il finale <b>Two Years Later</b></summary>

**1. Prima dell’ultima missione**

| Requisito | Necessario | Nel trainer |
| --- | --- | --- |
| Relazione | 🔥 Livello massimo (4/4) | Scheda **Attributi**: imposta **Punti relazione** a 100, clicca **Applica relazione** e attiva **Blocca la relazione** |
| Profilo criminale di Jason | Professionista | Scheda **Attributi**: scegli **Professionista** in **Profilo di Jason** e attiva **Blocca il profilo di Jason** |
| Profilo criminale di Lucia | Professionista | Scheda **Attributi**: scegli **Professionista** in **Profilo di Lucia** e attiva **Blocca il profilo di Lucia** |
| Risparmi di famiglia BuckMe | 2.000.000 $ | Scheda **Giocatore**, **BuckMe (banca)**: deposita il denaro e poi spostalo nei risparmi di famiglia nel gioco |

Il denaro deve stare nei risparmi di famiglia. Quello sui conti personali non conta.

**2. Scelte nella missione finale**

1. Spara a Méndez e rifiuta il suo accordo.
2. Sul ponte, scegli **Swim for It** (Fuggire a nuoto).
3. Quando compare **Exit** (Esci), scendi dall’auto con Lucia prima che scada il tempo.
4. Jason deve scendere disarmato.

**3. Cosa succede nel finale felice?**

Jason viene arrestato e Lucia riesce a fuggire. Due anni dopo usa il denaro per ottenere la sua libertà, e i due se ne vanno insieme con il figlio.

Se hai già finito la storia, non devi per forza ricominciare. Dopo i titoli di coda puoi ancora migliorare i profili criminali e mettere da parte denaro. Il livello della relazione però resta bloccato, quindi potrebbe servire un salvataggio precedente.

</details>
