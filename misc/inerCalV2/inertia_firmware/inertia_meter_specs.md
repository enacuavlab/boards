# Inertia Meter — Spécifications fonctionnelles et techniques

**Version :** 1.0 (cahier des charges initial)  
**Date :** 27 octobre 2026  
**Statut :** Spécifications consolidées ; détails de mise en œuvre ouverts lorsque signalés

## 1. Objectif

Créer un instrument autonome, sur batterie, permettant de mesurer le **moment d'inertie autour d'un axe vertical Z** d'un objet suspendu à un **pendule bifilaire**. L'instrument, rigidement fixé à l'objet, mesure la vitesse angulaire via une IMU LSM6DSL ; un navigateur Web connecté à l'instrument reçoit, visualise, sauvegarde et traite les mesures.

La **résolution numérique et le calcul du moment d'inertie s'effectuent sur le client Web**, pas sur l'ESP32. Le traitement doit être modulaire afin de pouvoir remplacer ou comparer les algorithmes sans modifier la collecte des données ni l'interface utilisateur.

### 1.1 Principes

- Objet suspendu par deux fils verticaux, parallèles, de même longueur et symétriques autour de son centre de masse (première version).
- Oscillations torsionnelles de faible amplitude autour de la verticale.
- Période attendue : **0,5 à 5 s**.
- L'instrument mesure la projection de la vitesse angulaire sur la verticale physique, indépendamment de son orientation de montage.
- Un seul utilisateur principal est envisagé, mais l'interface doit gérer explicitement les connexions WebSocket et leurs déconnexions.
- La mesure recherchée est **le moment d'inertie**. L'amortissement est identifié en tant que paramètre auxiliaire afin de corriger la fréquence propre et évaluer la qualité de la mesure.

## 2. Matériel

### 2.1 Composants

- Carte **Seeed Studio XIAO ESP32-C3**.
- IMU **ST LSM6DSL**, connectée en I²C, avec sortie d'interruption.
- Batterie **LiPo 1S** connectée aux pads **BAT+ / BAT−** de la carte.
- Deux boutons : **WAKE** et **CONFIG**.
- Deux LED externes : **LED1** et **LED2**, toutes deux **actives à l'état bas**.
- Mesure de tension batterie via un pont diviseur analogique externe.

### 2.2 Affectation des broches

| XIAO | GPIO ESP32-C3 | Affectation | Remarques |
|---|---:|---|---|
| D0 | GPIO2 | NC | Non utilisé |
| D1 | GPIO3 | Bouton **WAKE** | Réveil possible depuis le deep sleep ; polarité électrique exacte à confirmer sur la carte montée |
| D2 | GPIO4 | Mesure batterie (ADC) | Pont diviseur ; entrée ADC1 |
| D3 | GPIO5 | Interruption IMU | Utilisée pour FIFO/data-ready selon configuration |
| D4 | GPIO6 | SDA | I²C LSM6DSL |
| D5 | GPIO7 | SCL | I²C LSM6DSL |
| D6 | GPIO21 | **LED2** | Avertissement batterie LOW ; active LOW |
| D7 | GPIO20 | Bouton **CONFIG** | Réinitialisation WiFi par appui long ; ne réveille pas du deep sleep |
| D8 | GPIO8 | NC | Non utilisé |
| D9 | GPIO9 | NC | Non utilisé |
| D10 | GPIO10 | **LED1** | État système / WiFi ; active LOW |

**Convention obligatoire pour les LED :**

```cpp
constexpr int LED_ON  = LOW;   // Niveau logique 0 : allumée
constexpr int LED_OFF = HIGH;  // Niveau logique 1 : éteinte
```

- À l'initialisation, placer les sorties LED dans un état sûr, notamment **HIGH = éteinte** avant tout motif lumineux.
- Éviter d'écrire des niveaux bruts dans la logique applicative : utiliser des fonctions `setLed1(bool on)` / `setLed2(bool on)` qui encapsulent l'inversion.
- Pendant le deep sleep, les LED doivent être éteintes (**niveau haut ou configuration matérielle garantissant l'extinction**) ; vérifier le comportement effectif de leurs GPIO pendant la veille.

### 2.3 Batterie et mesure analogique

- Batterie LiPo **1 cellule**.
- Pont diviseur nominal : **rapport 2:1**, soit `V_adc = V_bat / 2`.
- **Facteur de division configurable**, valeur par défaut : `batteryDividerRatio = 2.0`.
- Conversion : `V_bat = V_adc × batteryDividerRatio` (avec calibration/atténuation ADC adaptées).
- Le facteur sera enregistré de façon persistante ; exposé comme **paramètre avancé** (possibilité de corriger ultérieurement la chaîne de mesure).
- Mesure filtrée (moyenne/filtrage robuste) afin de limiter le bruit des transmissions WiFi ; tenir compte de l'erreur ADC et du pont résistif.
- Affichage Web : **tension en volts** et **pourcentage de charge estimé** (courbe LiPo 1S, estimation indicative).
- Seuil **LOW ≤ 3,4 V** : allumer LED2, avec hystérésis/filtrage pour éviter les basculements répétés.
- Seuil **CRITICAL ≤ 3,0 V** : arrêt propre des tâches puis deep sleep automatique ; appliquer confirmation temporelle pour ignorer les chutes brèves sous charge.
- LED2 éteinte hors alarme LOW/CRITICAL (et pendant le deep sleep).
- **À vérifier à l'intégration :** consommation permanente du pont diviseur et de l'ensemble carte + IMU pendant le deep sleep ; impact éventuel du branchement USB et du circuit de charge de la XIAO.

## 3. Boutons, états et mise en veille

### 3.1 Bouton WAKE (D1)

- **Depuis le deep sleep :** appuyer sur WAKE réveille l'ESP32 et lance le démarrage normal.
- **Pendant le fonctionnement :** un appui long de **2 secondes** sur WAKE demande le deep sleep.
- Détection avec anti-rebond ; éviter un endormissement immédiat après le réveil si le bouton est encore maintenu (attendre le relâchement / gérer la séquence de démarrage).
- Le réveil depuis le deep sleep redémarre le firmware ; aucun état RAM ordinaire n'est supposé persistant.

### 3.2 Bouton CONFIG (D7)

- Un **appui long de 2 secondes** efface **uniquement les paramètres de connexion WiFi STA** et ramène l'instrument à la configuration réseau par défaut : **AP ouvert**.
- Après l'appui long : redémarrage/activation du mode AP et de l'interface Web.
- Les **calibrations IMU**, les autres paramètres instrument et les facteurs de conversion ne doivent **pas** être effacés par cette action.
- CONFIG **ne réveille pas** directement l'appareil depuis le deep sleep ; procédure de récupération après échec STA : **WAKE**, puis maintenir CONFIG 2 s durant la fenêtre de connexion de 30 s.
- Comportement d'un appui court sur CONFIG : **aucune fonction requise à ce stade**.

### 3.3 Temporisation d'inactivité

- Deep sleep automatique après **5 minutes sans activité utilisateur**.
- Une activité utilisateur est : interaction avec la page Web qui déclenche une action ou signale explicitement la présence de l'utilisateur, ou interaction avec un bouton.
- **Les mouvements détectés par l'IMU ne constituent pas une activité.**
- Lors du démarrage d'une acquisition : accorder une **grâce de 2 minutes** au compteur d'inactivité. Concrètement, le délai d'expiration ne doit pas intervenir avant 2 minutes après le début d'une acquisition, sans imposer une session active indéfiniment. Une interaction ultérieure réinitialise le délai de 5 minutes.
- Ne pas maintenir le dispositif réveillé indéfiniment simplement parce qu'un onglet Web est connecté : les simples échanges de maintien de connexion (ping/pong, polling technique) ne doivent pas être comptés comme une activité utilisateur.
- Les calibrations en cours doivent pouvoir s'achever normalement ; préciser leur protection courte contre l'inactivité lors de l'implémentation.
- Une acquisition dure normalement quelques secondes. Si le délai d'inactivité expire malgré la grâce, interrompre proprement l'acquisition avant la mise en veille.

### 3.4 Procédure de deep sleep

1. Refuser les nouvelles acquisitions et terminer/interrompre l'opération en cours de manière explicite.
2. Informer si possible le client Web de la mise en veille imminente.
3. Arrêter l'acquisition, le WebSocket, le serveur HTTP et le WiFi.
4. Mettre **gyroscope et accéléromètre LSM6DSL en mode power-down** pour minimiser la consommation (plutôt qu'un mode basse fréquence inutilement actif).
5. Éteindre LED1 et LED2 (sorties **HIGH** si pilotage actif bas et comportement conservé).
6. Configurer le réveil par **D1/GPIO3** dans la polarité correspondant au câblage du bouton ; entrer en deep sleep.

**Pas de réveil automatique sur mouvement IMU** demandé. Aucun réveil périodique n'est requis.

### 3.5 LED1 : état système et WiFi

- **Clignotement rapide** : WiFi non connecté, ou AP actif sans client, ou STA connecté sans client Web actif (états sans client).
- **Clignotement lent** : au moins un client connecté à l'interface Web / au système selon le compteur de connexion retenu.
- Éteinte en deep sleep.
- Les cadences exactes sont des constantes firmware configurables ; valeurs suggérées pour la première version : **rapide 4 Hz** et **lent 1 Hz**.
- Le firmware doit définir sans ambiguïté la notion de « client » (connexion HTTP seule vs WebSocket actif) ; **recommandation : client WebSocket connecté**, plus fiable pour l'indicateur de présence.
- **Toujours respecter l'inversion logique : LOW = allumée, HIGH = éteinte.**

## 4. WiFi et service Web

### 4.1 Modes réseau

**Au premier démarrage / après réinitialisation WiFi :**

- ESP32 en mode **point d'accès (AP)**.
- Réseau WiFi **ouvert, sans mot de passe**.
- Serveur HTTP, WebSocket et **portail captif** disponibles.
- SSID/AP IP exacts à définir en configuration firmware ; ne pas présumer d'un nom d'appareil unique si plusieurs instruments cohabitent.

**Après configuration d'un réseau :**

- Mode **STA**, connexion au SSID et au mot de passe configurés (réseau personnel **WPA2** attendu ; compatibilité exacte selon capacités de l'ESP32-C3).
- Enregistrer les paramètres WiFi en **NVS** : ils survivent au deep sleep et à un redémarrage.
- Délai maximal de connexion STA : **30 secondes**.
- En cas d'échec : **deep sleep**, **sans retour automatique en AP**.
- Un appui long sur CONFIG pendant la tentative permet d'effacer les paramètres STA et de revenir en AP.

### 4.2 Découverte et accès

- Serveur HTTP hébergeant tous les fichiers de l'interface.
- Nom mDNS souhaité : **`inertia.local`** en STA et si possible en AP.
- **Limite :** l'accès en mDNS dépend des clients ; en mode AP, fournir aussi une **IP directe et un portail captif** comme méthodes robustes. Un portail captif n'est pas garanti sur tous les systèmes d'exploitation.
- L'interface doit fonctionner **sans accès Internet**, y compris pour les polices, graphiques, équations et bibliothèques JavaScript : tous les assets sont servis par le dispositif.
- Aucun mécanisme d'authentification Web supplémentaire n'est demandé pour l'AP ouvert ; signaler toutefois que toute personne à portée peut rejoindre le réseau et interagir avec le dispositif.

### 4.3 Interface de configuration WiFi

- Afficher le mode actuel (AP / STA), le SSID et, en STA, l'état de connexion et l'adresse IP.
- Formulaire pour saisir SSID et mot de passe WiFi (WPA2).
- Action explicite « Enregistrer et se connecter » ; validation des entrées et retour visuel.
- La saisie du mot de passe ne doit pas être reproduite en clair dans les logs ni dans les exports d'acquisition.

## 5. IMU : échantillonnage et calibrations

### 5.1 Acquisition IMU

- Capteur : **LSM6DSL**, connecté en I²C sur D4/D5.
- Utiliser D3 pour une interruption **FIFO watermark** ou **data-ready**, selon l'implémentation retenue.
- **Fréquence d'échantillonnage configurable**, **104 Hz par défaut**.
- Fréquence cible des oscillations : **0,2 à 2 Hz** (périodes 5 à 0,5 s).
- Acquisition avec **temps d'échantillonnage réguliers** ; privilégier la FIFO matérielle pour découpler la lecture du capteur du trafic WiFi.
- Transmettre une **base temporelle exploitable** : index d'échantillon + taux effectif, ou timestamps monotones, en évitant d'utiliser les instants d'arrivée WebSocket comme timestamps physiques.
- Détecter et signaler les débordements FIFO, échantillons manquants, interruptions et discontinuités.
- Sélectionner une gamme gyroscope adaptée aux amplitudes prévues, paramétrable côté firmware si nécessaire, en gardant de la marge contre la saturation.
- Échantillons normalisés : vitesse angulaire en **rad/s**, temps en **secondes** ; conserver le contexte de calibration.

### 5.2 Calibration rapide

**Conditions :** dispositif parfaitement immobile sur une surface stable.

- Estimer le biais statique des **trois axes du gyroscope** en moyennant plusieurs secondes.
- Vérifier que le dispositif reste immobile pendant la fenêtre de mesure ; recommencer ou demander une nouvelle pose en cas de mouvement.
- Mesurer une référence de gravité de l'accéléromètre ; cette procédure **ne suffit pas à étalonner indépendamment les offsets et gains des trois axes**.
- Conserver les paramètres calibrés en **NVS**.
- Afficher une progression, un statut de réussite/échec et la date/état de validité si disponible.

### 5.3 Calibration complète (six faces)

- Procédure **simple et guidée** à travers les **six faces** du boîtier.
- Pour chaque face : indication de la position souhaitée, détection de l'immobilité, moyenne des valeurs mesurées, validation puis passage à la suivante.
- Estimer les **offsets et facteurs d'échelle des trois axes de l'accéléromètre** par ajustement des six orientations connues.
- Estimer aussi le biais gyroscope lors des phases immobiles ; **la procédure six faces ne calibre pas les facteurs d'échelle du gyroscope**.
- Utiliser les facteurs d'échelle nominaux du gyroscope sauf étalonnage externe futur.
- Sauvegarder les résultats en NVS. Ne remplacer une calibration existante qu'après réussite de la nouvelle procédure.
- Les faces doivent correspondre à des orientations connues et suffisamment reproductibles ; si le boîtier n'offre pas de plans de référence, la précision sera limitée.

### 5.4 Calibration de la verticale

**Conditions :** instrument **rigidement fixé à l'objet**, déjà suspendu par ses deux fils ; de **petits mouvements résiduels** sont possibles.

- Mesurer l'accélération sur plusieurs secondes puis moyenner pour identifier le vecteur vertical dans le repère de l'IMU.
- Utiliser les paramètres de calibration de l'accéléromètre disponibles.
- Rejeter ou prolonger la mesure si les accélérations dynamiques sont trop importantes ; vérifier la stabilité de la moyenne.
- Normaliser le vecteur de verticale `z_hat`.
- Garder cette calibration **entre plusieurs acquisitions**, et la conserver en NVS tant que l'utilisateur ne la refait pas.
- Afficher l'état « verticale calibrée » et inviter à la refaire après changement du montage/orientation relative du capteur à l'objet.
- À l'acquisition : calculer la projection du vecteur gyroscopique corrigé :

  `omega_vertical = dot(gyro_rad_s - gyro_bias_rad_s, z_hat)`

- La convention de signe de `z_hat` n'affecte pas la période ni le moment d'inertie, mais doit rester stable pour l'affichage et les exports.

### 5.5 Persistance et versionnage

- Paramètres conservés en NVS : biais gyroscope, étalonnage accéléromètre, verticale, réglages configurables IMU, facteur du pont diviseur, paramètres réseau.
- Distinguer les paramètres effacés par « reset WiFi » (seulement WiFi) de ceux qui restent.
- Associer une **version de structure** aux valeurs NVS, afin de traiter proprement les futures évolutions du firmware.

## 6. Acquisition côté dispositif et WebSocket

### 6.1 Workflow utilisateur

1. Fixer l'appareil à l'objet suspendu.
2. S'assurer que les calibrations IMU et verticale pertinentes ont été réalisées.
3. Exciter manuellement l'objet pour produire une oscillation autour de Z.
4. Cliquer sur **Démarrer l'acquisition** dans le navigateur.
5. Recevoir les vitesses angulaires verticales en temps réel et les tracer.
6. Cliquer sur **Arrêter l'acquisition**.
7. Définir au besoin une plage du signal, résoudre, consulter les résultats et exporter.

### 6.2 Comportement firmware

- Démarrer/arrêter sur commande WebSocket ; arrêter **manuellement** en usage normal.
- Stopper l'acquisition en cas de **perte du client WebSocket** ; il n'est **pas nécessaire de poursuivre et d'enregistrer une acquisition complète sur l'ESP32**.
- Un **petit tampon FIFO/RAM** peut lisser le transport ; il ne constitue pas un stockage persistant.
- Distinguer des états : `idle`, `calibrating`, `acquiring`, `sleeping` (ainsi que les états réseau pertinents).
- Refuser les opérations incompatibles simultanées et envoyer des erreurs explicites.
- Enregistrer côté client les mesures reçues, en mémoire vive de l'onglet.
- Protéger la transmission contre des pertes silencieuses : numéros de séquence, statut de perte/overflow ; l'utilisateur doit être prévenu lorsque la mesure est incomplète.

### 6.3 Protocole WebSocket (contrat logique initial)

Les noms exacts des messages et le transport binaire/JSON sont à figer à l'implémentation. Prévoir au minimum :

| Sens | Message logique | Rôle |
|---|---|---|
| Client → ESP32 | `start_acquisition` | Déclenchement avec configuration (dont échantillonnage) |
| Client → ESP32 | `stop_acquisition` | Arrêt manuel |
| ESP32 → Client | `acquisition_started` | Configuration effective, identifiant d'acquisition, base de temps |
| ESP32 → Client | `samples` | Lot de `(index/timestamp, omega_vertical)` avec numéros de séquence |
| ESP32 → Client | `acquisition_stopped` | Raison, quantité reçue/émise, erreurs éventuelles |
| Bidirectionnel | `start_calibration`, `calibration_progress`, `calibration_result` | Calibration rapide, complète ou verticale |
| ESP32 → Client | `device_status` | État, mode WiFi, batterie, configuration et alertes |
| ESP32 → Client | `error` | Erreur structurée, non silencieuse |

- Préférer des **lots d'échantillons** plutôt qu'une trame WebSocket par échantillon.
- L'horodatage doit refléter la capture IMU, **pas l'arrivée des trames réseau**.
- Inclure une version du protocole et, dans les métadonnées d'acquisition, le mode de calibration utilisé.

## 7. Interface Web

### 7.1 Principes généraux

- Interface responsive, utilisable sur téléphone, tablette ou ordinateur.
- Tous les assets embarqués dans la flash de l'ESP32, sans CDN ni API Internet obligatoire.
- L'application conserve les données d'acquisition **en RAM du navigateur** ; **aucune sauvegarde automatique persistante** de type IndexedDB/localStorage des acquisitions.
- Après déconnexion ou veille de l'ESP32, les données déjà reçues, courbes et outils de calcul restent utilisables **tant que la page/onglet et sa mémoire demeurent ouverts**. Un rechargement peut faire perdre les données non exportées.

### 7.2 Pages / sections fonctionnelles

1. **Mesure** : démarrer/arrêter, progression/état, graphe temps réel et sélection interactive d'une portion du signal.
2. **Résultats** : configuration géométrique, masse, lancer la résolution, courbe ajustée superposée, indicateurs numériques et diagnostiques.
3. **Calibration** : calibration rapide, calibration complète six faces, calibration verticale ; état de validité et progression.
4. **WiFi / appareil** : mode réseau, configuration STA, batterie, fréquence d'échantillonnage, informations instrument.
5. **How it works** : explications pédagogiques des équations et limites physiques de la mesure (voir §10).
6. **Paramètres avancés** : incertitudes et facteur de division batterie ; repliée/moins mise en avant par défaut.

Ces sections peuvent être des onglets d'une SPA ou des pages statiques, au choix du développement.

### 7.3 Graphique et sélection

- Tracer `omega_vertical(t)` en **rad/s**, éventuellement afficher des conversions d'unités sans altérer les données conservées.
- Afficher la courbe brute et, après résolution, la **courbe du modèle ajusté** sur les mêmes axes.
- Zoom, déplacement et **sélection d'une plage temporelle** par l'utilisateur.
- **Par défaut, la plage de résolution est la totalité de l'acquisition**.
- Pouvoir revenir facilement à « toute l'acquisition ».
- Indiquer la présence de trous de mesure / erreurs d'horodatage.

### 7.4 Paramètres de mesure

| Paramètre | Unité de saisie suggérée | Obligatoire ? |
|---|---|---|
| Masse de l'objet `m` | kg (ou g avec conversion) | Oui |
| Distance entre les fils `d` | m / mm | Oui |
| Longueur des fils `L` | m / cm | Oui |
| Fréquence d'échantillonnage IMU | Hz | Configurable, défaut 104 Hz |

- Validation des valeurs : `m > 0`, `d > 0`, `L > 0` ; unités explicites.
- L'application doit toujours calculer en unités SI, indépendamment des unités utilisées dans les formulaires.

### 7.5 Incertitudes (options avancées)

Une section **« Incertitudes / Paramètres avancés »**, **repliée par défaut**, expose :

| Grandeur | Symbole | Valeur par défaut |
|---|---|---:|
| Incertitude sur masse | `u(m)` | **10 g = 0,010 kg** |
| Incertitude sur écartement | `u(d)` | **5 mm = 0,005 m** |
| Incertitude sur longueur | `u(L)` | **1 cm = 0,010 m** |

- Les valeurs sont initialement **interprétées comme des incertitudes-types (1σ)**, indépendantes ; le libellé doit l'indiquer.
- L'incertitude de la fréquence/période provient du solveur quand il peut la fournir.
- Afficher le moment d'inertie avec son incertitude, en précisant qu'il s'agit d'une incertitude **modélisée** et non d'une garantie de précision réelle.
- Ne pas masquer une incertitude indéterminée en la remplaçant par zéro ; afficher « non disponible » avec son motif.

### 7.6 Import/export

- **Export CSV** des mesures, avec temps/vitesse angulaire et idéalement métadonnées dans un fichier séparé ou en en-tête commenté.
- **Export JSON** contenant données brutes, géométrie, masse, incertitudes, réglages, calibrations applicables, portion sélectionnée, résultats, **identifiant et version de solveur** et version du format.
- **Import CSV et JSON** pour réafficher des données et relancer une résolution sans connexion au dispositif.
- Les unités et références temporelles doivent être documentées dans les formats ; préserver les données brutes indépendamment du résultat ajusté.
- Un import de CSV sans métadonnées complètes peut demander à l'utilisateur de compléter `m`, `d`, `L`, etc.

## 8. Modèle physique et calcul

### 8.1 Pendule bifilaire : modèle idéal

Pour une suspension **symétrique** à deux fils séparés de `d`, de longueur `L`, et des oscillations de faible amplitude autour de l'axe vertical passant par le centre de masse :

\[
I_z = \frac{m g d^2}{4 L \omega_0^2}
     = \frac{m g d^2 T_0^2}{16 \pi^2 L}
\]

avec :

- `I_z` : moment d'inertie autour de l'axe vertical, en kg·m² ;
- `m` : masse de l'objet avec son montage effectivement oscillant, en kg ;
- `g` : accélération de pesanteur, en m/s² (défaut **9,80665 m/s²**) ;
- `d` : distance entre les fils, en m ;
- `L` : longueur des fils, en m ;
- `omega_0` : pulsation propre non amortie, en rad/s ;
- `T_0 = 2π/omega_0` : période propre non amortie, en s.

**Attention :** selon la définition de `d`, le facteur numérique change. Ici `d` désigne la **distance totale entre les deux fils**, et non la distance de chaque fil au centre.

### 8.2 Modèle d'oscillation amortie

Le gyroscope mesure une **vitesse angulaire**. Le modèle ajusté directement à la donnée verticale est :

\[
\omega_z(t) = A e^{-\lambda t}\sin(\omega_d t + \varphi) + b
\]

- `A` : amplitude initiale de la vitesse angulaire (rad/s) ;
- `lambda` : coefficient d'amortissement (s⁻¹) ;
- `omega_d` : pulsation amortie (rad/s) ;
- `phi` : phase (rad) ;
- `b` : biais résiduel (rad/s).

La pulsation propre vaut :

\[
\omega_0 = \sqrt{\omega_d^2+\lambda^2}
\]

La correction d'amortissement est normalement faible, mais elle est conservée pour la rigueur et le diagnostic. **L'algorithme ne doit pas confondre la fréquence amortie avec la fréquence propre.**

### 8.3 Incertitudes

Si les paramètres sont indépendants et si `u(omega_0)` est disponible :

\[
\frac{u(I_z)}{I_z} \simeq
\sqrt{\left(\frac{u(m)}{m}\right)^2
+ \left(2\frac{u(d)}{d}\right)^2
+ \left(\frac{u(L)}{L}\right)^2
+ \left(2\frac{u(\omega_0)}{\omega_0}\right)^2}
\]

- `u(omega_0)` doit être obtenu à partir de la covariance / incertitude conjointe de `omega_d` et `lambda` ou par une autre méthode statistique justifiée. Ne pas ignorer leur corrélation si elle est significative.
- Si le solveur fournit plutôt `u(T_0)`, utiliser le terme équivalent `2u(T_0)/T_0`.
- Les sources d'erreur systématique (asymétrie, défaut de verticalité, grands angles, déplacement du centre de masse, rotation non pure, glissement des attaches, fils élastiques, erreurs de capteur non modélisées) ne sont **pas** automatiquement prises en compte par la formule ci-dessus.

## 9. Architecture logicielle et solveurs interchangeables

### 9.1 Séparation impérative des responsabilités

Modules distincts :

1. **Firmware capteurs / état / énergie** : lecture IMU, calibrations, alimentation, boutons, LED, réseau.
2. **Transport WebSocket** : commande, flux, statut, signalement d'erreurs.
3. **Client acquisition** : réception et conservation en mémoire des mesures et métadonnées.
4. **Prétraitement** : sélection de la plage, vérification des données, éventuellement filtrage **optionnel et explicite** (ne jamais écraser le signal brut).
5. **Solveur** : identification des paramètres dynamiques à partir des données temporelles.
6. **Calcul physique** : détermination de `omega_0`, du moment d'inertie et de son incertitude à partir des paramètres dynamiques et géométriques.
7. **UI / graphiques / exports** : présentation sans implémenter les calculs au milieu des composants d'interface.

Le solveur doit être **pur ou quasi pur**, testable indépendamment du DOM, des graphiques, du réseau et du matériel.

### 9.2 Contrat logique du solveur

Recommandation : distinguer **ajustement du signal** et **conversion physique** : un solveur de signal ne doit pas avoir besoin de connaître la masse ou la géométrie.

```js
/**
 * @param {Array<{t: number, omega: number}>} samples
 *   Temps en secondes, vitesse angulaire verticale en rad/s.
 * @param {object} options
 *   Options spécifiques au solveur (initialisation, tolérances, etc.).
 * @returns {FitResult}
 */
function solveOscillation(samples, options = {}) {
  // Implémentation interchangeable.
}

/**
 * @param {FitResult} fit
 * @param {{massKg:number, separationM:number, lengthM:number,
 *          sigmaMassKg:number, sigmaSeparationM:number,
 *          sigmaLengthM:number, gravityMps2?:number}} geometry
 * @returns {InertiaResult}
 */
function computeInertia(fit, geometry) {
  // Calcul physique indépendant de la méthode d'ajustement.
}
```

Exemple de **contrat de sortie**, dont les champs optionnels peuvent être absents lorsqu'un algorithme ne les estime pas :

```js
{
  solverId: 'damped-sinusoid-nlls',
  solverVersion: '1.0.0',
  success: true,
  periodDampedS: 1.23,
  angularFrequencyDampedRadS: 5.108,
  dampingPerS: 0.01,
  amplitudeRadS: 0.4,
  phaseRad: 0.0,
  offsetRadS: 0.0,
  parameterCovariance: null,
  uncertainty: { angularFrequencyDampedRadS: null, dampingPerS: null },
  quality: { rmseRadS: null, rSquared: null },
  fittedCurve: [], // [{t, omega}], ou fonction d'évaluation
  diagnostics: {},
  warnings: []
}
```

- Validation stricte des données et gestion des erreurs (trop peu d'oscillations, signal constant, saturation, trous, ajustement instable, etc.).
- Une stratégie d'initialisation robuste peut utiliser la détection de pics, les passages à zéro, l'autocorrélation ou une estimation spectrale.
- La sortie doit fournir de quoi reproduire la courbe ajustée **pour la même base de temps** que les données brutes.
- Les métadonnées JSON enregistrent `solverId`, `solverVersion`, `options` et les résultats.
- Il doit être facile d'ajouter, sélectionner ou comparer un autre algorithme, sans toucher au firmware ni au format d'acquisition.

### 9.3 Algorithmes

**Défaut V1 :** ajustement non linéaire par moindres carrés d'une **sinusoïde amortie avec offset**, avec estimation d'incertitude de paramètres lorsque numériquement défendable.

Algorithmes alternatifs potentiels, non requis initialement :

- Passage par zéro.
- Détection de maxima/minima.
- Autocorrélation.
- FFT / estimation spectrale.

Le système de plugins/registre de solveurs doit rester **simple** : une interface commune suffit ; pas besoin d'une infrastructure dynamique complexe.

## 10. Page « How it works »

Créer une page accessible depuis le menu principal. Elle doit être **pédagogique**, autonome et correcte physiquement, avec équations correctement rendues et définitions des variables.

Contenu minimum :

1. **Montage bifilaire** : dessin schématique du dispositif, écartement `d`, longueur `L`, axe vertical Z, centre de masse et petites oscillations.
2. **Rappel mécanique** : couples de rappel et relation `I_z`, `m`, `d`, `L`, `T_0` ; hypothèses de validité.
3. **Ce que mesure l'IMU** : gyro 3 axes, détermination de la verticale par l'accéléromètre et produit scalaire `omega_z = gyro · z_hat` (avec correction du biais).
4. **Signal mesuré** : sinusoïde amortie et offset ; distinction entre `omega_d` et `omega_0`.
5. **Résolution et calcul** : estimation des paramètres par ajustement, correction de l'amortissement et formule du moment d'inertie.
6. **Incertitudes** : contribution de la masse, de l'écartement, de la longueur et de la fréquence ; caractère indicatif si les hypothèses ne sont pas remplies.
7. **Limites pratiques** : grandes amplitudes, mouvements parasites, asymétrie, déformation des fils, montage non rigide, mauvaise calibration.

**Contraintes :** équations et schémas intégralement consultables **hors ligne**. Choisir un rendu léger : HTML/CSS avec formules simples, MathJax/KaTeX local si nécessaire, ou autre solution locale. Aucune dépendance CDN.

## 11. Robustesse, sécurité et qualité d'usage

- Réponse d'erreur claire si calibration absente/invalide ou mesure impossible.
- État de connexion visible ; indiquer explicitement une acquisition interrompue par perte de liaison.
- Ne pas mélanger silencieusement les échantillons de plusieurs acquisitions ou calibrations.
- Empêcher les appels concurrents au solveur et éviter de bloquer l'interface durant les résolutions potentiellement longues (Web Worker possible si nécessaire).
- Préserver les données brutes inchangées après filtrage, sélection et ajustement.
- Vérifier les unités à chaque frontière firmware/transport/JSON/solveur/UI.
- L'AP est volontairement **ouvert** : ne pas présenter ce mode comme sécurisé ; les commandes de calibration, réseau et acquisition sont accessibles aux clients du réseau.
- Le firmware doit prendre en compte les limites de mémoire/flash de l'ESP32-C3 : assets Web compressés, messages échantillonnés par lots, et buffers bornés.

## 12. Scénarios de validation / critères d'acceptation

### Fonctionnement et énergie

- [ ] WAKE réveille effectivement depuis deep sleep, même après échec de connexion STA.
- [ ] Appui long WAKE 2 s déclenche le deep sleep ; relâchement du bouton ne cause pas de boucle de réveil/veille.
- [ ] Après 5 min d'inactivité, l'appareil s'endort.
- [ ] Une acquisition bénéficie d'au moins 2 minutes de grâce vis-à-vis de l'inactivité.
- [ ] Pendant la veille : WiFi coupé, gyroscope et accéléromètre power-down, LED1/LED2 éteintes.
- [ ] **LOW allume bien LED2 avec GPIO = 0** ; état normal l'éteint avec GPIO = 1.
- [ ] **LED1 s'allume à 0 et s'éteint à 1**, avec clignotement rapide/lent conforme aux états.
- [ ] La tension mesurée reproduit correctement une tension réelle connue avec un **facteur 2,0**, puis avec un autre facteur configuré.
- [ ] Batterie à 3,4 V : alerte LOW ; batterie confirmée à 3,0 V : deep sleep.

### Réseau

- [ ] Premier lancement : AP ouvert et portail captif disponible sur les systèmes compatibles.
- [ ] Interface HTML/JS, graphiques et équations utilisables sans Internet.
- [ ] Configuration STA persistante à travers deep sleep et redémarrage.
- [ ] STA indisponible pendant 30 s → deep sleep, sans fallback AP.
- [ ] Après WAKE, appui long CONFIG 2 s → effacement STA et retour AP ouvert.
- [ ] `inertia.local` fonctionne sur les clients mDNS compatibles ; accès direct par IP possible.

### Mesure et calibration

- [ ] Calibration gyroscope rapide sur appareil immobile, persistante après redémarrage.
- [ ] Calibration accéléromètre six faces simple, avec contrôle d'immobilité et sauvegarde atomique.
- [ ] Calibration verticale sur objet faiblement mobile, persistante et réutilisable.
- [ ] Acquisition à 104 Hz (défaut), taux configurable ; horodatages cohérents.
- [ ] WebSocket transporte l'ordre et le statut de perte éventuelle des échantillons.
- [ ] Arrêt manuel disponible ; perte de client arrête l'acquisition.

### Client et algorithmes

- [ ] Graphe brut temps réel en rad/s ; sélection de période facultative, « tout » par défaut.
- [ ] Ajustement par sinusoïde amortie ; courbe ajustée superposée ; statistiques/diagnostics disponibles.
- [ ] Masse, écartement et longueur permettent le calcul `I_z` avec unités correctes.
- [ ] Incertitudes avancées cachées par défaut : **10 g, 5 mm, 1 cm**.
- [ ] Export/import **CSV et JSON**, possibilité de relancer la résolution sur fichiers importés.
- [ ] Un nouveau solveur peut être substitué **sans modifier la collecte ni le code UI**.
- [ ] Page « How it works » accessible, avec schéma, équations, incertitudes et limites.

## 13. Décisions non bloquantes restant ouvertes

Les éléments suivants ne nécessitent pas de nouvelle décision avant de démarrer une première implémentation :

- **Environnement** : **PlatformIO + Arduino** envisagé, non encore définitivement arrêté.
- **Interface Web** : HTML/CSS/JavaScript léger conseillé ; pas de framework imposé.
- SSID AP, plage IP AP, fréquence précise des clignotements, durée des calibrations, seuils d'immobilité, cadence des lots WebSocket, format final binaire ou JSON.
- Polarité électronique des boutons et mécanisme précis de mise en veille des broches, à vérifier sur le montage réel.
- Détails de l'étalonnage de la chaîne ADC et du pourcentage batterie.
- Niveau de sophistication de l'estimation des incertitudes (covariance/diagnostic statistique fiable).

## 14. Références techniques

- Pinout officiel XIAO ESP32-C3 : https://wiki.seeedstudio.com/XIAO_ESP32C3_Getting_Started/
- Manuel ESP32-C3, gestion basse consommation / réveil : https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/api-reference/system/sleep_modes.html
- Datasheet LSM6DSL (STMicroelectronics) : https://www.st.com/resource/en/datasheet/lsm6dsl.pdf

---

**Périmètre de la première version :** mesure du moment d'inertie pour suspension symétrique, acquisition WiFi/WebSocket, calibrations rapide/complète/verticale, résolution côté client avec solveur remplaçable, graphiques, import/export, aide physique « How it works », mise en veille et gestion batterie.
