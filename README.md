# Scaletta 0.3

Programma per costruire la struttura di un brano una parte dopo l'altra, con Maschine (VST3) e synth hardware via MIDI.

## Scaricarlo
GitHub > Actions > ultima esecuzione "build" > Artifacts: Scaletta-Windows o Scaletta-macOS.
Non è firmato: su Windows "Ulteriori informazioni > Esegui comunque"; su Mac clic destro > Apri
(se resta bloccato: Impostazioni > Privacy e sicurezza > Apri comunque).

## Prima prova
1. In alto a destra: "Studio · ingressi". Scegli la scheda audio (su Windows ASIO).
2. Per ogni strumento: "Note verso" (porta MIDI del synth), Canale (parte da 1), poi "Prova": il synth deve suonare.
3. "Suono con" è il controller; suonando compare il nome della nota. "Audio: entra da" è l'ingresso della scheda.
4. Torna su "Brano": le note hanno il loro nome. Clic per aggiungerle o toglierle, clic sul nome a sinistra per ascoltarle.

## Registrare
In "Brano" scegli la traccia e premi "● Registra": una battuta di conteggio, poi audio e MIDI per tutta la parte.
Se non c'è un controller, il synth suona le note scritte e ne registra l'audio.
I file stanno in Musica/Scaletta/Registrazioni. "Cestina le take non usate" li sposta nel cestino.
L'audio registrato segue il BPM e gli accordi del momento: se li cambi, va rifatto.

## Cosa NON fa ancora
Esportazione del brano, ritocco delle note registrate, mixer, più take insieme sulla stessa traccia.
La "nota scena" per Maschine va configurata dentro Maschine e verificata: lasciata vuota non manda nulla.

## Licenze
JUCE 8 (AGPLv3 o licenza commerciale) e SDK ASIO (GPLv3 o licenza Steinberg): da rivedere prima di venderlo.
