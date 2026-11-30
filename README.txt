AtelierDSP Lo-Fi : 4 plugins VST3 originaux, dans un dépôt séparé des 3 premiers.
  - RetroDeck   : émulation cassette, vinyle et VHS
  - RetroDeck 2 : seconde version pour comparaison (hystérésis magnétique Jiles-Atherton, traçage géométrique
                  de la pointe sur le sillon avec RIAA, effets plus prononcés) ; s'installe à côté de RetroDeck
  - SampleGrade : grades d'échantillonnage d'un sampler de phrases de la fin des années 90
                  (Hi-Fi 31,25 kHz, Standard/Long 15,63 kHz, Lo-Fi 1 7,81 kHz, Lo-Fi 2 3,91 kHz)
  - WowLab      : pleurage et scintillement (wow & flutter) avec couleur bande, aléatoire, synchro tempo, mode HQ
  - SampleGrade 2 : grades de sampler calés sur des mesures de vraies machines (sweeps, paliers, salves, bruit, drum breaks).
                  A = SP-202 (Hi-Fi 31,25 k, Standard 15,63 k, Lo-Fi 1 7,81 k, Lo-Fi 2 3,91 k), B = SP-303 (Standard 44,1 k,
                  Long 22,05 k, Lo-Fi 11,025 k). Ecrêtage d'entrée asymétrique, filtre anti-repliement elliptique, codec ADPCM,
                  restitution par blocage sans filtre de lissage (images). Tous les étages réglables. S'installe à côté de SampleGrade.
  - SnapShape   : transient shaper à enveloppe différentielle (indépendant du niveau), Attack / Sustain avec plage x1/x2/x4
                  (jusqu'à environ +-40 dB), 1 à 3 bandes avec réglages par bande et Band Link, look-ahead, maintien de crête
                  anti-distorsion sur les basses, filtres de détection et sidechain externe, saturation et égalisation du
                  transitoire et du sustain, écoute Transient / Sustain / Delta / Detector, soft clipper, affichage du gain.
  - FlipFX      : multi-effet de performance sur tampon glissant : Reverse, Tape Stop (+ redémarrage), Stutter, Halftime,
                  Scratch, Spinback, Gate, balayage de filtre, Crush, Echo Throw. Déclenchement par pads (automatisables,
                  Maj+clic pour verrouiller), notes MIDI (C1 à A1) et séquenceur 8/16/32 pas par effet synchronisé au tempo,
                  quantification des déclenchements, dry/wet interne.
  - VinylSim    : simulateur de vinyle centré sur la brillance : résonance électrique de la cellule (bobine + charge R/C),
                  résonance de la pointe, distorsion de lecture paire ("Sheen", modèle géométrique de la pointe sphérique),
                  limiteur d'aigus de gravure, EQ elliptique, voile, surface. Plages x1/x2/x4/x8 sur brillance, sheen,
                  limiteur, voile et surface. Latence fixe d'environ 7,5 ms (compensée par le DAW).

Compilation : poussez ce dossier sur un nouveau dépôt GitHub ; l'onglet Actions produit l'artefact AtelierLoFi-macOS.
Installation macOS (14.4 ou plus) : copiez uniquement RetroDeck.vst3, "RetroDeck 2.vst3", SampleGrade.vst3, WowLab.vst3, VinylSim.vst3, "SampleGrade 2.vst3", SnapShape.vst3 et FlipFX.vst3 dans ~/Library/Audio/Plug-Ins/VST3/,
puis pour chacun : xattr -dr com.apple.quarantine <bundle> ; codesign --force --deep -s - <bundle>
Presets utilisateur : ~/Documents/AtelierDSP/RetroDeck et ~/Documents/AtelierDSP/SampleGrade
Tests du moteur (Linux/macOS) : g++ -std=c++17 -O2 -ISource tests/test_retro.cpp -o tr && ./tr

RetroDeck - Mix Mode :
  Morph (par défaut) : un seul trajet de signal ; Mix dose l'intensité de tous les étages, aucun phasage possible.
  Parallel, aligned  : vrai mélange dry/wet, le dry passe par le même transport (même délai, même pleurage).
  Parallel, classic  : mélange classique (seul le décalage fixe de 2 échantillons est compensé).
Page Response : quantités Réponse / Saturation / Compression de 0 à 100 % avec plages x1, x2, x4, x8,
pente des aigus 12/24/36 dB/oct, réglage des coupures haute et basse, fréquence et gain du head bump.

Windows : copiez les dossiers .vst3 dans C:\Program Files\Common Files\VST3\ (runtime Microsoft intégré, rien d'autre à installer).
Tests du moteur v2 : g++ -std=c++17 -O2 -ISource tests/test_retro2.cpp -o tr2 && ./tr2
