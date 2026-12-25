# Synthetika - historique des modifications

## 1.13.1 (25 déc. 2026)
- Une taille de fenêtre changée à la main (menu Plugin Size ou coin tiré à la souris) vaut tant que la session est ouverte, même si la fenêtre est fermée puis rouverte. Elle n'est plus enregistrée : à la réouverture du projet, la fenêtre est à la taille par défaut.

## 1.13.0 (25 déc. 2026)
- La fenêtre s'ouvre tout de suite à la bonne taille : la taille par défaut choisie, jamais une autre avant.
- Une taille changée dans une fenêtre (menu Plugin Size ou coin tiré à la souris) est gardée, à la taille exacte, et enregistrée avec le projet.
- Default Size : une taille par défaut pour ce plugin (This Plugin) ou pour tous les plugins NINE HANDS | DSP (All My Plugins). Le dernier choix gagne : il s'applique à toutes les fenêtres, dans tous les projets.
- Un preset rappelé ou une annulation ne change jamais la taille d'une fenêtre.

## 1.12.0 (25 déc. 2026)
- Presets dans un dossier : Load User Preset, Save User Preset et Preset Folder (clic sur la barre de presets ou clic droit) enregistrent et chargent autant de presets que voulu dans le dossier choisi, sous-dossiers compris. Un dossier par pédale, ou un seul pour toutes les pédales.
- Les anciens presets User 1 à 9 sont repris automatiquement dans ce dossier.
- Barre de presets : les flèches ◀ ▶ restent toujours affichées, même pendant un réglage, et parcourent les presets d'usine puis ceux du dossier.
- Le menu des presets s'ouvre centré sur la barre.
- L'écran des presets n'est plus jamais vide : le nom du preset reste affiché, suivi de « * » dès qu'un réglage a changé.
- Taille par défaut de la fenêtre : elle est gardée dans tous les cas (projet rouvert, chaîne ou preset rappelé), et les fenêtres déjà ouvertes la suivent.
- Touches SAVE et DELETE : enregistrer dans le dossier, supprimer le preset en cours (corbeille).
- Nom d'un preset d'usine corrigé : « Synth Bass ».
- Potards toujours nets en rotation (plus de flou).
- Menus communs avec une majuscule à chaque mot.

## 1.11.1 (20 déc. 2026)
- Nom de fabricant « Nine Hands DSP » au lieu de « NINE HANDS | DSP » : REAPER range désormais le plugin dans le dossier « Nine Hands DSP » (il coupait l'ancien nom au « | » et affichait « NINE HANDS »). Les projets existants retrouvent le plugin normalement.

## 1.11.0 (20 déc. 2026)

- Arpégiateur : plus d'attaque parasite quand on change de note. L'ancienne note n'est plus rejouée juste après un nouveau coup de médiator ou un legato (elle quitte l'arpège dès que la nouvelle se confirme), et le rythme ne repart plus de zéro à chaque changement : la grille continue et un pas tombé pendant le changement est joué dès que la nouvelle note arrive.
- Arpégiateur : les harmoniques d'une corde voisine qui sonne encore, ou d'une note dont la fondamentale s'est éteinte la première, ne deviennent plus des notes.
- DRONE NOTE : freeze de la note jouée (la plus grave) quand on allume DRONE, tenue sans fin.
- DRONE TEXTURE refait : chaque note jouée pendant que DRONE est allumé s'empile dans le drone (fondamentale épaisse avec sous-octave, quinte et octave qui respirent chacune à leur rythme), s'installe doucement puis s'éteint sur la durée choisie : 2, 5, 10, 20, 30 ou 60 s. Jusqu'à 8 notes superposées, niveau constant quel que soit leur nombre.
- Réglages du drone (son NOTE / TEXTURE, durée des notes en TEXTURE, MIDI Learn de ces deux réglages) uniquement au clic droit sur l'interrupteur DRONE ; retirés du menu général.
- Ligne d'état : DRONE NOTE (FREEZE) ou DRONE TEXTURE et la durée.

## 1.10.0 (20 déc. 2026)

- Arpégiateur : les slides et les legatos ne déclenchent plus de notes aiguës parasites. Une note arrivée sans coup de médiator doit tenir 80 ms avant d'entrer dans l'arpège, l'ensemble des notes reste figé pendant le glissement, et les partiels qu'un slide fait apparaître (harmoniques des notes plus graves, hauteurs de passage) sont écartés.
- DRONE : deux sons au choix (clic droit > Drone sound, ou MIDI Learn « Drone Sound »). TEXTURE (nouveau, par défaut) : un vrai bourdon vivant à six couches (sous-octave, fondamentale, quinte, octave, douzième, double octave) qui respirent chacune à leur rythme (cycles de 12 à 43 s), avec un filtre qui dérive et une légère ouverture stéréo ; il change de couleur en permanence sans jamais tourner en boucle. NOTE : le drone d'avant (note tenue et son octave).
- La ligne d'état affiche DRONE TEXTURE / DRONE NOTE.
- Le choix du son de drone est enregistré dans les presets.

## 1.9.0 (20 déc. 2026)
- Nouveau potard SWELL (à droite de MIX, dans SYNTH ENGINE): chaque note jouée monte en douceur (courbe en cosinus surélevé) de OFF à 4 s. En POLY, la montée est note par note : un accord arpégé laisse arriver chaque corde à son rythme.
- HOLD : l'accord qui sonne (ou le prochain joué) est capturé puis tenu sans fin. La hauteur de chaque note est mesurée sur 60 ms dans le banc de filtres polyphonique, affinée par ses harmoniques, puis rejouée par de vrais oscillateurs : pas de boucle d'échantillon, donc ni clic ni battement figé. Le synthé joué en direct s'efface en fondu et la guitare joue par-dessus. Le niveau de la nappe suit la force du jeu au moment de la capture. Le relâcher éteint la nappe en fondu.
- DRONE : la note la plus grave capturée est tenue en bourdon, avec son octave basse (ou haute sur une corde très grave). Le synthé continue au-dessus.
- Arpégiateur (interrupteur ARP) : il joue les notes qui sonnent ou, avec HOLD, l'accord tenu. Motifs UP, DOWN, UP/DN, RAND, sur 1 à 3 octaves ; valeurs 1/4, 1/8., 1/8, 1/8T, 1/16, 1/16T, 1/32. Il se cale sur le tempo du projet et sur la mesure quand le projet joue (HOST), ou sur un tempo choisi de 40 à 240 BPM. Une note n'entre dans l'arpège qu'après 15 ms de présence stable, et les harmoniques ne sont jamais pris pour des notes. Le filtre claque à chaque pas selon le moteur.
- Son des nappes : oscillateurs à tables d'onde limitées en bande (aucun repliement), unisson désaccordé, phases libres. Les oscillateurs désaccordés ne portent que les harmoniques, pour que le grave reste stable sans pompage. Chaque voix dérive lentement (±2 cents) et son filtre respire. Filtre passe-bas 4 pôles suivi de la note. Un timbre par moteur (DEEP chaud avec sous-octave, VINTAGE deux scies, SOLO impulsion, STRINGS supersaw, HARMONY, POLY).
- Arpégiateur réglable note par note : nouveaux motifs DN/UP, CHORD (tout l'accord à chaque pas) et STEPS (16 pas programmables). L'éditeur de pas s'ouvre en cliquant EDIT (écran à droite de PATTERN quand STEPS est choisi) ou par le menu clic droit. Chaque pas peut être une note de l'accord (1 = la plus grave, jusqu'à 6, ou ALL pour tout l'accord) ou, en mode INTERVALS, n'importe quel intervalle de -12 à +24 demi-tons depuis la note la plus grave jouée ou tenue. Par pas aussi : octave de -2 à +2, accent (plus fort, filtre plus ouvert), NOTE / REST (silence) / TIE (liaison, la note précédente dure un pas de plus). Longueur du motif de 1 à 16 pas, GATE (durée des notes, 5 à 100 %) et SWING (0 à 100 %) pour tous les motifs, automatisables et assignables en MIDI Learn (45 commandes). Le pas joué s'allume dans l'éditeur. Le motif est enregistré avec le projet et dans les presets utilisateur.
- GATED REVERB : nouvel interrupteur BLOOM sous TIME, une grande reverb d'ambiance (réseau de 8 retards modulés, matrice de Hadamard, aigus amortis plus vite). TIME règle alors la durée de 1 à 20 s ; en butée, FREEZE : la reverb tient sans fin.
- Façade : MIX et SWELL côte à côte ; cadre à trois rangées de deux écrans (INTERVAL 1 / 2, PATTERN motif / octaves, RATE valeur / tempo) ; interrupteurs HOLD, DRONE et ARP à gauche du ON du synthé ; interrupteur BLOOM dans la plaque GATED REVERB. Tout est assignable en MIDI Learn.
- 7 presets d'usine en plus (27) : Frozen Strings, Ambient Swell, Drone Pad, Arp 16th, Poly Arp, Step Pulse (pas programmés avec accents, liaison et swing), Root Riff (riff en intervalles depuis la note jouée). HOLD et DRONE se jouent au pied et ne font pas partie des presets ; les presets utilisateur gardent SWELL, l'arpège et BLOOM.
- Corrigé : en 1.8.0, le moteur POLY ne pouvait pas être choisi dans le plugin (borné à HARMONY), ce qui touchait aussi les presets Poly Synth et Poly Pad. Il fonctionne maintenant.
- Mesuré (cordes simulées, 20 voicings, 120 captures) : 97 % des notes jouées retrouvées, 2,4 % de notes en trop (harmoniques de cordes graves), écart moyen 2,4 cents. Arpège calé à l'échantillon près sur la mesure du projet. BLOOM : durées mesurées conformes, FREEZE stable sur 60 s. Suivi de hauteur, justesse, creux de son et moteur POLY inchangés. CPU ~18 % d'un cœur avec HOLD + ARP + DRONE + BLOOM (6 % sans).

## 1.8.0 (20 déc. 2026)
- Nouveau moteur POLY (6e touche d'ENGINE SELECT, verte): le son est construit directement depuis les cordes par le banc de filtres de l'octaver, sans détection de note. Chaque note qui sonne (6 au plus) reçoit sa propre dent de scie calée sur la phase de sa corde : accords, arpèges laissés sonner, bends et vibrato exacts, aucune fausse note possible. Les harmoniques d'une corde sont reconnus comme tels (rapport entier à 2,5 % près) et lui donnent leur énergie (corde grave à fondamentale faible : la note garde son niveau). Une note confirmée deux fois de suite (2,7 ms) avant de parler, oscillateur avançant à la rotation moyenne de sa bande (pas de souffle quand deux cordes battent), filtre commun qui s'ouvre avec le jeu, attaque immédiate depuis la corde, un peu de largeur stéréo.
- Mesuré pour POLY (cordes simulées) : 0 note à la mauvaise octave sur 238 notes de 31 Hz à 1,3 kHz ; 99 % de l'énergie sur les harmoniques des notes jouées pour un accord de mi ; arpège rapide en Si1 (là où les moteurs mono font 23 % de fausses notes) : 1 note sur 20 encore absente 30 ms après l'attaque ; son présent dès la première milliseconde. CPU ~15 % d'un cœur avec POLY (6 % avec les autres moteurs).
- Ring Mod : nouvel interrupteur TRACK sous FREQ. La porteuse suit la note jouée et FREQ choisit le rapport (×0,25, 0,5, 0,75, 1, 1,25, 1,5, 2, 2,5, 3, 4) : le Ring Mod reste dans la tonalité ; la ligne d'état affiche le rapport. Assignable en MIDI Learn.
- 3 presets d'usine en plus (20) : Poly Synth, Poly Pad, Tracked Bells.
- Corrigé : les presets utilisateur ne gardaient pas les réglages de l'octaver ; ils les gardent maintenant (avec TRACK).
- Façade : la 2e rangée d'ENGINE SELECT a trois touches alignées sur la première (STRINGS, HARMONY, POLY), plot de l'interrupteur TRACK dans la plaque du Ring Mod.

## 1.7.0 (20 déc. 2026)
- Attaque instantanée : pendant l'identification de la note (15 à 45 ms), le synthé ne laisse plus passer la guitare brute mais la corde transformée en onde de synthé (fondamentale isolée, mise au carré, filtrée selon le moteur), avec 30 % du clic du médiator. Le timbre de l'attaque ressemble désormais au son de la note (0,89 à 0,94 contre 0,58 à 0,65 mesuré), et le son est là dès la première milliseconde.
- Corrigé : sur les notes graves jouées depuis le silence, l'attaque était détectée sur son tout premier clic, avant que la corde monte ; elle n'était pas reconnue comme un vrai coup de médiator et le synthé seul restait muet jusqu'à 36 ms. L'attaque est maintenant confirmée pendant 4 ms d'après le niveau d'avant la note, et le remplissage dure jusqu'à 50 ms.
- Claquement de filtre de chaque note dosé par la force de l'attaque (vélocité) : 45 % sur une note effleurée, 100 % sur une attaque franche.
- SOLO et STRINGS tiennent davantage (sustain des pédales synthé) : +4 dB sur la fin de la note, même niveau sur une attaque franche. Creux de son du SOLO sur la prise DI : 211 par minute contre 208 (DEEP inchangé, 39).
- Mesuré : suivi de hauteur, justesse (4,4 % sur la prise DI), grille de 122 transitions, effleurements et CPU inchangés.

## 1.6.0 (20 déc. 2026)
- Nouveau potard GATE (noise gate façon NGATE) dans le bandeau du haut, à gauche d'INPUT (GATE, INPUT, MIX et OUTPUT désormais à égale distance), avec sa LED verte (allumée quand le son passe) : seuil de -90 à -20 dBFS, OFF au minimum, -60 dB par défaut. Détecteur sur la guitare, ouverture instantanée (0,3 ms), hystérésis 4 dB, maintien 50 ms, fermeture en fondu de 120 ms vers le silence complet. Il coupe guitare, synthé et octaver avant les effets (les queues de la Gated Reverb restent naturelles). Automatisable et assignable en MIDI Learn ; il ne fait pas partie des presets (réglage propre à la guitare et à la chaîne).
- Le fondu automatique de fin de note de la 1.5.2 est retiré : le GATE le remplace. Les notes tiennent de nouveau ~2,2 à 2,4 s (au lieu de ~1,8 s). Le synthé ne démarre toujours que sur une attaque (jamais sur un souffle ou une ronflette).
- OCTAVER refait en octaver polyphonique : banc de ~150 filtres étroits de 24 Hz à 2,6 kHz, chaque partiel de chaque corde transposé d'une ou deux octaves en dessous ou d'une octave au-dessus. Plus besoin d'identifier la note : il ne dépend plus du suivi de hauteur, part en 6 à 20 ms sur toutes les notes (avant : 15 à 45 ms, et parfois pas du tout dans les arpèges graves rapides), suit les accords, les arpèges laissés sonner, les slides et les notes très graves (Si0) ; garde le timbre de la guitare. Dans le grave, la sous-octave reste audible même sous 30 Hz (ses harmoniques portent la note). Niveaux des presets inchangés (écart < 1 dB). Latence 2,7 ms.
- Mesuré : suivi de hauteur, justesse et creux de son inchangés (39 creux par minute sur la prise DI, contre 41 en 1.5.2) ; CPU ~6 % d'un cœur octaver coupé, ~12 % octaver allumé.

## 1.5.2 (20 déc. 2026)
- Fins de note propres, sans noise gate après le plugin : le synthé mesure en continu le bruit de fond de la guitare (souffle, ronflette) et la force de chaque note ; la note s'éteint en fondu avant de se noyer dans le bruit (au plus tard 34 dB sous sa crête). Avant, le synthé continuait plusieurs secondes sur le bruit, en suivant la ronflette (hauteur qui dérive de plusieurs octaves).
- Le synthé ne démarre (ou ne repart) que sur une attaque : un souffle ou un ronflement stable ne fait jamais jouer de note. Pas d'attaque fantôme au chargement du plugin.
- L'octaver se tait aussi en fin de note et dans le bruit de fond.
- Mesuré : plus aucun son de synthé une fois la corde passée sous le bruit (avant : 3 à 4,6 s de queue à -36 / -57 dB) ; effleurements, justesse sur la prise DI (4,4 %) et creux de son (41 par minute) inchangés.

## 1.5.1 (20 déc. 2026)
- Décrochages corrigés : une nouvelle attaque ne coupe plus la note du synthé. Seul un vrai coup de médiator (forte montée du signal) la baisse légèrement (3 dB) le temps d'identifier la nouvelle note ; un effleurement, un frottement ou une main posée sur les cordes ne fait plus aucun trou. L'attaque de la guitare n'est transmise que sur un vrai coup de médiator, 30 ms au plus.
- Détection d'attaque revenue à la sensibilité de la 1.4.1 (moins de fausses attaques en jouant ou en touchant les cordes).
- Plus de fausse note très grave sous deux cordes qui sonnent ensemble (ex. 222 + 186 Hz lus 37 Hz pendant une seconde) : la période commune de deux cordes n'est plus prise pour la note jouée.
- Note plus aiguë jouée juste après une note grave sans attaque détectée (ex. Do3 après Sol#1) : reconnue tout de suite au lieu de rester sur la note grave.
- Corde grave rejouée ou étouffée (chug, palm mute) : la note retrouvée est la note qui sonnait (ou son octave), plus une hauteur au hasard.
- Mesuré sur la prise DI réelle : autant de creux de son que la 1.4.1 (39 contre 38 sur une minute), justesse revenue à son niveau (4,4 % de trames hors note contre 6,2 % en 1.5.0).

## 1.5.0 (19 déc. 2026)
- Nouvel OCTAVER, indépendant du mode Harmony : octave -2, octave -1 et octave +1, chacune avec son niveau, plus un interrupteur ON, dans le bandeau du bas (titre OCTAVER aligné sur BYPASS). Il part directement du son de la guitare (passages par zéro), reste accroché à la corde cycle par cycle (slides, bends, vibrato) et prend le volume de la note jouée. Dès que la note est identifiée, il prend sa hauteur exacte ; quand une nouvelle note est attaquée pendant qu'une autre sonne, il se tait le temps de l'identifier (jamais l'octave d'une autre corde). Aucun clic aux recalages de phase. Les quatre réglages sont automatisables et assignables en MIDI Learn.
- Nouveaux presets : Sub Octaver, Octave Fuzz, Deep + Sub.
- Notes très graves : détection jusqu'à ~20 Hz (Fa0) au lieu de 28 Hz ; slides tenus sans erreur jusqu'au Si0 (guitares 7 et 8 cordes accordées très bas).
- Délai réduit : attaque du synthé plus rapide (Deep 5 ms, Vintage et Harmony 4 ms) : le son du synthé arrive 5 à 15 ms plus tôt sur les notes graves.
- Attaque instantanée : pendant les quelques millisecondes où la note est identifiée, le synthé laisse passer l'attaque du médiator de la guitare puis se fond dans la note du synthé : plus de trou au début des notes (sauf moteur Strings, qui garde sa montée lente).
- Arpèges : à chaque nouvelle attaque, l'ancienne note du synthé se tait en ~2,5 ms au lieu de continuer jusqu'à l'identification de la nouvelle : le son du synthé joué à une fausse hauteur passe de 8 à 0,6 % (arpège laissé sonner), de 25 à 6 % (arpège 7 cordes) et de 41 à 23 % (arpège rapide très grave).
- Détection des attaques plus sensible quand d'autres cordes sonnent (note à l'octave d'une corde qui sonne) ; une seule attaque de plus sur une minute de jeu réel.
- Slides et bends : le synthé anticipe le retard d'analyse (~7 ms) quand la hauteur file régulièrement : sur un slide rapide Mi2 → La2, contrôles faux (> 30 cents) de 56 à 12 ; vibrato suivi en phase.
- Justesse : grain d'analyse lissé en fin de note (quand le niveau tombe 20 dB sous la crête), plus de frémissement de hauteur sur les notes aiguës qui s'éteignent.
- SOLO : saturation anti-repliement (ADAA) ; VINTAGE : filtre 4 pôles attaqué moins fort (chaleur conservée, repliement -7 dB).
- DISTORTION : filtre de décimation du suréchantillonnage abaissé à 15,5 kHz (RICH : repliement de -45 à -58 dB) ; WAVEFOLD anti-repliement (ADAA) et repli plafonné à ~20 dB : repliement de -35 à -84 dB, plus de souffle granuleux au gain maximum, niveau égalisé avec les autres modes.
- MODULATION : vrai chorus stéréo sur le synthé : deux lignes de retard modulées en opposition gauche / droite, grave gardé au centre, couleur analogique (passe-bas 8 kHz, légère saturation) ; DEPTH règle la profondeur et la vitesse, MIX la quantité. Les copies désaccordées restent, plus discrètes (14 cents max, animées par un LFO lent).
- DISTORTION : refaite comme une vraie pédale : grave resserré et médiums poussés avant l'écrêtage (attaque nette, pas de bouillie), aigu arrondi après (deux filtres, d'autant plus bas que le gain monte) : 5 à 8 dB de grésillement en moins au-dessus de 6 kHz. SOFT, légère asymétrie), HARD (diodes franches aux seuils un peu différents en + et en -), RICH façon fuzz / ampli poussé (graves pleins), WAVEFOLD garde l'aigu.
- SYNTH ENGINE : dérive analogique lente de chaque voix (±2 cents, comme un VCO chauffé) ; filtres DEEP et HARMONY qui s'ouvrent avec la force du jeu ; STRINGS avec ensemble stéréo intégré façon string machine (nappe large et mouvante).
- BITCRUSH : CRUSH à 0 % parfaitement transparent (avant : échantillonnage-blocage à 44,1 kHz dans un projet à 48 kHz, bruit à -28 dB même au réglage zéro).
- OCTAVER : cadre aligné sur les colonnes BITCRUSH à GATED REVERB.
- Identification en deux temps : une fenêtre courte (4 ms) rend tout de suite une note sans ambiguïté jouée depuis le silence, sinon fenêtre normale (8 ms).
- Moins de fausses notes : creux du suivi de hauteur évalués à leur minimum interpolé (une période qui tombe entre deux échantillons ne donne plus l'octave du dessous, ex. Ré3) ; une note rejouée alors qu'une corde à l'octave du dessous sonne encore est reconnue (arpèges laissés sonner) ; la période commune de cordes qui sonnent ensemble n'est plus prise pour une nouvelle note sans attaque.

## 1.4.1 (18 déc. 2026)
- Repris du NAS : à chaque ouverture d'un projet, d'une chaîne ou d'un preset, la fenêtre s'ouvre à la taille par défaut choisie ; une taille choisie pour une seule fenêtre reste valable jusqu'à la fermeture de REAPER.
- Repris du NAS : images (verres, repères, interrupteurs) toujours dessinées à 100 % d'opacité (elles ne prennent plus l'opacité d'un texte en fondu).
- Repris du NAS : clic droit dans le champ du nom de preset = menu standard du plugin.

## 1.2.3 (6 déc. 2026)
- Module déplacé : plus transparent pendant le glisser ; touches et interrupteurs du module DIST toujours opaques. Images (verres, repères, interrupteurs) toujours dessinées à 100 % d'opacité : JUCE les dessinait avec l'opacité de la dernière couleur choisie (texte ou trait semi-transparent), d'où des éléments qui changeaient de luminosité ou devenaient transparents.

## 1.2.2 (30 nov. 2026)
- Clic droit dans les champs de texte : meme menu que les autres clics droits du plugin, meme taille de fenetre et de police (avant : menu JUCE agrandi par le zoom de l'interface ou sans le design du plugin).
- Taille de la fenetre : a chaque ouverture d'un projet, d'une chaine ou d'un preset, la fenetre s'ouvre a la taille par defaut choisie (clic droit > Plugin size > Default size). Une taille choisie pour une seule fenetre reste valable jusqu'a la fermeture de REAPER.

