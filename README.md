# Scaletta 0.1

Programma per costruire la struttura di un brano una parte dopo l'altra, con Maschine (VST3) e synth hardware via MIDI.

## Scaricarlo
GitHub > Actions > ultima esecuzione "build" > Artifacts: Scaletta-Windows o Scaletta-macOS.
Non è firmato: su Windows "Ulteriori informazioni > Esegui comunque"; su Mac clic destro > Apri
(se resta bloccato: Impostazioni > Privacy e sicurezza > Apri comunque).

## Prima prova
1. Scheda audio: scegli il driver (su Windows ASIO) e le uscite.
2. Maschine: Carica VST3, poi configurala dalla sua finestra.
3. Per Basso, Accordi, Lead ed Extra scegli uscita MIDI e canale.
4. Spunta le uscite che devono ricevere il MIDI clock.
5. "Ascolta ingressi" manda i synth alle uscite. Lascialo spento se ascolti già dalla scheda (rischio di doppio segnale o rientri).

## Cosa NON fa ancora
Registrazione audio, esportazione, ingresso dei controller MIDI, pattern più lunghi di una battuta.
La "nota scena" per Maschine va configurata dentro Maschine e verificata: lasciata vuota non manda nulla.

## Licenze
JUCE 8 (AGPLv3 o licenza commerciale) e SDK ASIO (GPLv3 o licenza Steinberg): da rivedere prima di venderlo.
