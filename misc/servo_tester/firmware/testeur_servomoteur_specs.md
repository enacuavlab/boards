# Cahier des charges — Testeur de servomoteur PWM

**Spécification consolidée — 23 octobre 2026**  
**Objet :** document de handover et roadmap de développement du firmware : interface physique, WiFi AP, portail captif et interface web.

## 1. Présentation générale

Testeur de servomoteur PWM autonome, alimenté par batterie LiPo 1S (3,7 V nominal), basé sur un **Seeed Studio XIAO ESP32-C3**.

Fonctions :
- Régler la durée à l'état haut du PWM entre **500 et 2500 µs**.
- Régler la fréquence PWM entre **50 et 400 Hz**.
- Disposer de réglages **précis** et **rapide**.
- Mémoriser et rappeler deux durées d'impulsion via **M1** et **M2**.
- Afficher les paramètres, les mémoires et la batterie sur OLED.
- Commander l'alimentation 5 V du servomoteur.
- Entrer en Deep Sleep sur demande ou après 5 min d'inactivité.
- Restaurer les derniers paramètres si le sommeil a duré **moins d'une heure**.

## 2. Matériel

| Élément | Spécification |
|---|---|
| Microcontrôleur | Seeed Studio XIAO ESP32-C3 |
| Alimentation | LiPo 1S, 3,7 V nominal |
| Afficheur | OLED 128 × 64, SSD1306, I²C |
| Interface utilisateur | Encodeur rotatif avec poussoir + boutons M1 et M2 |
| Commande servo | PWM 3,3 V |
| Alimentation servo | Régulateur 5 V avec entrée Enable |
| Mesure batterie | Pont diviseur résistif vers ADC |
| Économie d'énergie | Deep Sleep |

### 2.1. Brochage retenu

| Broche XIAO | GPIO ESP32-C3 | Fonction | Remarque |
|---|---|---|---|
| D0 | GPIO2 | Bouton M2 | Strapping ; pull-up externe 10 kΩ |
| D1 | GPIO3 | Bouton M1 | Pull-up interne en fonctionnement |
| D2 | GPIO4 | Mesure batterie | ADC via pont diviseur |
| D3 | GPIO5 | Enable régulateur 5 V | Sortie numérique |
| D4 | GPIO6 | SDA OLED | I²C |
| D5 | GPIO7 | SCL OLED | I²C |
| D6 | GPIO21 | PWM servo | UART0 TX au démarrage |
| D7 | GPIO20 | Encodeur A | UART0 RX au démarrage |
| D8 | GPIO8 | Libre | Strapping |
| D9 | GPIO9 | Poussoir encodeur | BOOT / strapping |
| D10 | GPIO10 | Encodeur B | Entrée |

### 2.2. Boutons et encodeur

- **M1 :** GPIO3 vers GND, pull-up interne.
- **M2 :** GPIO2 vers GND, pull-up externe de 10 kΩ vers 3,3 V.
- **Poussoir encodeur :** GPIO9 vers GND, pull-up interne.
- **Encodeur A/B :** GPIO20 et GPIO10, commun à GND, pull-up internes.
- Boutons actifs à **LOW** ; filtrage des rebonds à prévoir.
- GPIO2 et GPIO9 sont des broches de strapping : valider le comportement si le bouton est maintenu au démarrage.

### 2.3. Régulateur 5 V

- L'entrée Enable est commandée par **GPIO5**.
- Le régulateur est activé au démarrage ou au réveil, **après initialisation de la sortie PWM**.
- Il est coupé avant le Deep Sleep et reste coupé pendant la veille.
- Si Enable est actif à HIGH, prévoir une **résistance pull-down de 100 kΩ** sur EN pour assurer l'arrêt quand le GPIO est en haute impédance.

### 2.4. Sortie PWM

- Sortie choisie : **D6 / GPIO21**.
- Cette broche peut émettre des signaux UART au démarrage.
- **Décision : aucune protection matérielle spécifique de la sortie PWM.**
- L'alimentation 5 V du servo doit rester coupée jusqu'à l'initialisation du PWM. Cela ne garantit pas l'absence absolue de mouvement intempestif.

## 3. PWM

### 3.1. Paramètres

| Paramètre | Valeur |
|---|---|
| Durée à l'état haut minimale | 500 µs |
| Durée à l'état haut maximale | 2500 µs |
| Durée initiale par défaut | **1500 µs** |
| Fréquence minimale | 50 Hz |
| Fréquence maximale | 400 Hz |
| Fréquence initiale par défaut | **50 Hz** |
| Pas de durée — précis | 1 µs / cran |
| Pas de durée — rapide | 100 µs / cran |
| Pas de fréquence — précis | 1 Hz / cran |
| Pas de fréquence — rapide | 10 Hz / cran |

L'encodeur ajuste directement le paramètre choisi, avec saturation aux bornes. Un changement de mode de précision ne doit pas arrondir la valeur courante : par exemple, 1537 µs + un cran rapide = 1637 µs.

### 3.2. Fréquence et durée

La fréquence et la durée à l'état haut sont deux réglages distincts. Une modification de fréquence conserve la durée configurée.

Lorsque la durée demandée dépasse la période PWM, **saturer la durée effective à la période** :

```text
periode_us = 1 000 000 / frequence_hz
duree_effective_us = min(duree_configuree_us, periode_us)
```

Dans la plage retenue, la limite est atteinte à **400 Hz et 2500 µs** : le signal est alors constamment HIGH (100 % de rapport cyclique), sans impulsions distinctes. La durée configurée reste 2500 µs.

## 4. Commandes

| Commande | Action | Résultat |
|---|---|---|
| Encodeur | Rotation | Modifier la durée ou la fréquence sélectionnée |
| Bouton encodeur | Appui court | Basculer précis / rapide |
| Bouton encodeur | Double clic (fenêtre 0,5 s) | Basculer réglage durée / fréquence |
| Bouton encodeur | Appui long (≥ 1,5 s) | Mise en veille manuelle |
| M1 | Appui court | Rappeler la durée mémorisée M1 |
| M1 | Appui long (≥ 1,5 s) | Enregistrer la durée actuelle en M1 |
| M2 | Appui court | Rappeler la durée mémorisée M2 |
| M2 | Appui long (≥ 1,5 s) | Enregistrer la durée actuelle en M2 |
| M1 ou M2, en Deep Sleep | Appui | Réveil **sans rappel** de la mémoire du bouton |

Un appui long commence à **1,5 s** ; la fenêtre de double clic est de **0,5 s**. La logique doit éviter qu'un double clic déclenche aussi l'action d'appui court.

### 4.1. Mémoires M1 et M2

- **M1 par défaut : 1000 µs**.
- **M2 par défaut : 1500 µs**.
- Elles mémorisent **uniquement des durées à l'état haut**, jamais la fréquence.
- Un rappel M1/M2 applique immédiatement la durée correspondante, sans changer la fréquence.
- Pas de sauvegarde en Flash : les valeurs sont conservées dans la RAM pendant l'activité et dans la RTC RAM pendant le Deep Sleep.

### 4.2. Mode au démarrage / réveil

- Revenir **systématiquement au réglage de la durée** (et non à la fréquence).
- **Mode précis/rapide initial : non définitivement tranché** ; mode précis proposé par défaut.

## 5. Afficheur OLED

- **SSD1306 128 × 64**, interface **I²C** (SDA GPIO6 / SCL GPIO7).
- Afficher :
  - Valeur principale : **durée à l'état haut en µs** ou **fréquence en Hz** selon le réglage actif.
  - Durées mémorisées **M1** et **M2** en µs.
  - Mode **précis** / **rapide**.
  - Niveau de batterie restant.
- Identifier clairement le paramètre sélectionné et rendre la valeur principale particulièrement lisible.
- Avant la veille : **effacer l'affichage**, puis envoyer **`DISPLAYOFF`**.
- L'OLED reste physiquement alimenté en 3,3 V pendant le Deep Sleep ; aucune coupure par MOSFET n'est actuellement prévue.

## 6. Batterie

- Batterie **LiPo 1S**, tension nominale 3,7 V (pleine charge typique 4,2 V).
- Mesure de tension via **pont diviseur résistif** sur **GPIO4 / ADC**.
- Dimensionner le diviseur pour rester dans les limites de l'ADC, avec faible consommation permanente.
- Afficher le niveau de batterie à l'écran.
- Restent à définir : valeurs des résistances, calibration, format d'affichage (pourcentage, tension ou icône), seuils éventuels de batterie faible.

## 7. Mise en veille

### 7.1. Déclenchement

- **Manuel :** appui long (≥ 1,5 s) sur le poussoir de l'encodeur.
- **Automatique :** après **5 minutes (300 s) sans interaction utilisateur**.
- Réinitialiser le compteur d'inactivité lors de :
  - toute rotation de l'encodeur ;
  - tout appui sur M1 ou M2 ;
  - tout appui sur le bouton de l'encodeur.
- La génération du PWM seule **ne compte pas** comme une activité.

### 7.2. Séquence d'entrée en Deep Sleep

1. Sauvegarder les paramètres et les informations temporelles nécessaires dans la **RTC RAM**.
2. Désactiver le régulateur 5 V (et donc l'alimentation servo).
3. Effacer l'écran OLED, puis envoyer `DISPLAYOFF`.
4. Configurer le réveil par **M1 / GPIO3** et **M2 / GPIO2**.
5. Entrer en Deep Sleep.

Les états des GPIO et les pull-up internes ne doivent pas être supposés conservés sans configuration adaptée ; utiliser des résistances externes ou des mécanismes de maintien si nécessaire.

### 7.3. Réveil

| Bouton | GPIO | Réveil prévu |
|---|---|---|
| M1 | GPIO3 | Oui |
| M2 | GPIO2 | Oui |
| Poussoir encodeur | GPIO9 | Non |

Le réveil par GPIO2/GPIO3 doit être validé en pratique, ainsi que la polarisation en Deep Sleep et le comportement de GPIO2 (strapping) lors du redémarrage.

**Règle validée : le bouton M1/M2 utilisé pour réveiller ne rappelle pas sa valeur mémorisée.**

## 8. Sauvegarde RTC et restauration

### 8.1. Données sauvegardées avant veille

- Durée courante à l'état haut, en µs.
- Fréquence PWM courante, en Hz.
- Mémoire M1, en µs.
- Mémoire M2, en µs.
- Référence temporelle permettant de connaître la durée de veille.
- Une signature / vérification de validité des données est recommandée.

Sur ESP32-C3, utiliser la mémoire RTC conservée en Deep Sleep (par exemple des variables `RTC_DATA_ATTR`) ; **pas d'écriture en Flash**.

### 8.2. Règle de restauration

| Situation | Paramètres à appliquer |
|---|---|
| Réveil après **moins de 3600 s** de sommeil, données valides | Restaurer durée, fréquence, M1, M2 |
| Réveil après **3600 s ou plus** | Charger les valeurs par défaut |
| Démarrage à froid | Charger les valeurs par défaut |
| Données RTC invalides | Charger les valeurs par défaut |

**Valeurs par défaut :** durée = **1500 µs**, fréquence = **50 Hz**, M1 = **1000 µs**, M2 = **1500 µs**.

La durée mesurée est celle **entre l'entrée en veille et le réveil**, pas le temps écoulé depuis la dernière interaction. Une horloge RTC interne peut dériver ; la mesure sert à comparer à un seuil approximatif d'une heure, sans exigence de chronométrie fine.

### 8.3. Séquence de réveil / démarrage

1. Identifier la cause du démarrage.
2. Valider les données en RTC RAM et évaluer le temps de sommeil.
3. Restaurer les données si sommeil < 3600 s ; sinon, initialiser aux valeurs par défaut.
4. Revenir **au réglage de la durée**.
5. Initialiser et configurer la sortie PWM dans un état maîtrisé.
6. Réinitialiser l'OLED et rétablir l'affichage.
7. Activer le régulateur 5 V **après** l'initialisation du PWM.
8. Réinitialiser le compteur d'inactivité.
9. Reprendre les commandes normales.

Le premier appui sur M1/M2 qui provoque le réveil ne doit pas être interprété comme un appui court demandant le rappel de la mémoire.

## 9. Constantes logicielles suggérées

```cpp
// PWM
constexpr uint16_t PWM_PULSE_MIN_US = 500;
constexpr uint16_t PWM_PULSE_MAX_US = 2500;
constexpr uint16_t PWM_PULSE_DEFAULT_US = 1500;
constexpr uint16_t PWM_FREQ_MIN_HZ = 50;
constexpr uint16_t PWM_FREQ_MAX_HZ = 400;
constexpr uint16_t PWM_FREQ_DEFAULT_HZ = 50;

// Pas d'encodeur
constexpr uint16_t PULSE_STEP_FINE_US = 1;
constexpr uint16_t PULSE_STEP_COARSE_US = 100;
constexpr uint16_t FREQ_STEP_FINE_HZ = 1;
constexpr uint16_t FREQ_STEP_COARSE_HZ = 10;

// Mémoires
constexpr uint16_t MEMORY_M1_DEFAULT_US = 1000;
constexpr uint16_t MEMORY_M2_DEFAULT_US = 1500;

// Interactions / veille
constexpr uint32_t LONG_PRESS_MS = 1500;
constexpr uint32_t DOUBLE_CLICK_MS = 500;
constexpr uint32_t AUTO_SLEEP_MS = 300000;
constexpr uint32_t RESTORE_TIMEOUT_S = 3600;

// GPIO (numéros ESP32-C3, pas indices Dx)
constexpr int PIN_M2 = 2;
constexpr int PIN_M1 = 3;
constexpr int PIN_BATTERY_ADC = 4;
constexpr int PIN_5V_EN = 5;
constexpr int PIN_OLED_SDA = 6;
constexpr int PIN_OLED_SCL = 7;
constexpr int PIN_PWM = 21;
constexpr int PIN_ENCODER_A = 20;
constexpr int PIN_ENCODER_SW = 9;
constexpr int PIN_ENCODER_B = 10;
```

## 10. Points ouverts / validations matérielles

1. **Mode initial précis/rapide** : précis proposé, pas encore explicitement validé.
2. **Batterie** : résistances du pont diviseur, calibration ADC, estimation de charge et représentation sur l'OLED.
3. **OLED** : mise en page précise et consommation réelle de `DISPLAYOFF`.
4. **Encodeur et boutons** : anti-rebond, traitement d'appui court / double clic / appui long.
5. **PWM** : choix du périphérique matériel et validation de la résolution à 1 µs, y compris à 400 Hz ; gestion du 100 % de duty cycle.
6. **Deep Sleep** : réveil effectif avec GPIO2/GPIO3, niveaux électriques et strapping lors de l'appui sur M2.
7. **RTC** : conservation/validation des données et fiabilité de l'estimation du temps de veille.
8. **Consommation** : mesurer le courant réel du système, OLED éteint logiquement, diviseur batterie et régulateur 5 V désactivé.
9. **Alimentation servo** : confirmer la polarité réelle de EN et le dimensionnement du régulateur selon les servos visés.

## 11. Sources techniques

- [Seeed Studio — XIAO ESP32-C3](https://wiki.seeedstudio.com/XIAO_ESP32C3_Getting_Started/)
- [Espressif — ESP32-C3 Sleep Modes](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-reference/system/sleep_modes.html)
- [Espressif — ESP32-C3 LEDC PWM](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-reference/peripherals/ledc.html)
- [Espressif — Hardware Design Guidelines](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c3/schematic-checklist.html)

---

## 12. WiFi AP, interface web et portail captif

### 12.1. Périmètre et compatibilité

Le WiFi ajoute une deuxième interface de commande aux fonctions physiques, sans les modifier. Aucun routeur, accès Internet, cloud, application mobile native ou modification de brochage n’est requis. L’interface physique doit rester opérationnelle même WiFi coupé, en panne ou sans client connecté.

**Choix validés :**

| Sujet | Décision |
|---|---|
| Activation WiFi | **Coupé** au démarrage et après réveil ; M1 + M2 maintenus 1 s l’activent ou le coupent ; icône d’état sur l’écran |
| Mode | **SoftAP (point d’accès) autonome** |
| Sécurité du réseau | **Réseau ouvert, sans mot de passe** |
| Veille automatique | **Après 5 min sans interaction, même avec des clients connectés** |
| Interface web | Même périmètre fonctionnel que les commandes physiques et l’écran |
| Portail captif | Tentative d’ouverture de la page lors de la connexion au WiFi |
| Connexion Internet | Aucune dépendance |

Le SSID exact, l’adresse IP de l’AP et le nombre maximal de clients seront choisis lors de l’implémentation ; un nom du type `ServoTester` est proposé sans être imposé.

### 12.2. Accès WiFi et portail captif

1. Au démarrage et au réveil, initialiser le SoftAP et son serveur DHCP local.
2. Mettre à disposition un serveur DNS local renvoyant l’adresse du testeur pour les noms demandés par les clients du portail captif.
3. Servir la page de commande par HTTP sur le réseau AP.
4. Prendre en charge autant que possible les requêtes de détection de portail captif des principaux systèmes (Android, iOS, Windows, etc.) ; utiliser, lorsque pertinent, les options DHCP de découverte prises en charge par la pile.
5. Proposer une URL/IP locale de repli accessible manuellement dans le navigateur.

**Limites :** les OS et navigateurs décident eux-mêmes d’afficher ou non le portail captif. L’ouverture automatique ne peut donc être garantie ; le DNS captif ne permet pas d’intercepter de façon transparente les sites HTTPS (ne pas tenter de contourner la validation TLS). Les appareils peuvent afficher « réseau sans Internet », ce qui est attendu.

### 12.3. Fonctions de la page web

Interface responsive, utilisable sur téléphone, tablette et ordinateur, avec ressources HTML/CSS/JavaScript hébergées **localement sur l’ESP32-C3**, sans CDN.

| Fonction | Exigence web |
|---|---|
| Valeur principale | Afficher la durée (µs) ou la fréquence (Hz) selon le mode sélectionné |
| Régler la durée | Commandes `+` / `−` et/ou saisie, limites 500–2500 µs |
| Régler la fréquence | Commandes `+` / `−` et/ou saisie, limites 50–400 Hz |
| Précis / rapide | Bascule avec pas de 1 / 100 µs ou 1 / 10 Hz |
| Choisir durée / fréquence | Contrôle équivalent au double clic physique |
| Mémoire M1 | Voir la valeur, la rappeler et enregistrer la durée courante |
| Mémoire M2 | Voir la valeur, la rappeler et enregistrer la durée courante |
| Batterie | Afficher le même état de batterie que l’OLED |
| Mise en veille | Commande explicite de Deep Sleep, équivalente à l’appui long |

Les boutons de rappel et d’enregistrement doivent être **distincts** sur la page : l’utilisateur n’a pas besoin d’imiter un appui long tactile. La page web doit indiquer clairement l’état de connexion ; lorsque l’appareil dort, le navigateur ne peut plus le commander.

### 12.4. Cohérence des états et communications

- Une **source de vérité unique** côté firmware contient durée configurée, fréquence, valeurs M1/M2, mode de réglage, mode précis/rapide, niveau de batterie et état d’alimentation.
- Les commandes du matériel et du web invoquent la **même logique métier** (contrôle de plage, saturation, mémorisation, génération PWM).
- Une action physique met à jour l’OLED et les navigateurs ; une action web met à jour le PWM, l’OLED et les autres navigateurs.
- Plusieurs clients peuvent se connecter ; en cas de commandes concurrentes, les modifications sont appliquées dans l’ordre de traitement par le firmware (**dernière commande traitée gagnante**). Des accusés de réception/états publiés évitent les affichages périmés.
- **WebSocket** recommandé pour diffuser les changements en temps réel ; une API HTTP peut être utilisée pour le chargement initial et les commandes. Aucun rafraîchissement de page ne doit être nécessaire pour observer les changements.
- Le PWM doit rester stable et être généré matériellement malgré les échanges réseau.

Une action web significative (changement de réglage, rappel/enregistrement mémoire, mise en veille) compte comme activité utilisateur. **Les connexions WiFi, messages de maintenance, pings, requêtes périodiques de synchronisation et simple présence d’une page ouverte ne réinitialisent pas les 5 minutes.** Il ne faut pas qu’un WebSocket actif empêche indéfiniment la veille.

### 12.5. Veille et réveil

- Mise en veille **après 300 s sans intervention physique ou commande web** même si un ou plusieurs clients WiFi sont connectés.
- La commande web « veille » lance la **même séquence d’arrêt** que la veille physique, en donnant au serveur le temps de répondre à la requête avant la coupure si possible.
- Avant le Deep Sleep : sauvegarde RTC des quatre paramètres et de la référence temporelle ; arrêt du 5 V ; effacement et `DISPLAYOFF` de l’OLED ; arrêt du serveur/radio WiFi ; armement du réveil M1/M2 ; Deep Sleep.
- Pendant le Deep Sleep, **pas de WiFi et pas d’accès web** ; un appareil distant **ne peut pas réveiller le testeur par le réseau**.
- Réveil uniquement par **M1 ou M2**, sans rappel de la valeur du bouton ; reprise des réglages si sommeil < 1 h, sinon valeurs par défaut ; mode **réglage de durée** ; WiFi coupé, à réactiver par M1 + M2.
- Les appareils clients peuvent devoir se reconnecter manuellement ou automatiquement après le réveil ; les anciennes sessions WebSocket sont invalides.

### 12.6. Sécurité et contraintes de ressources

Le WiFi est **volontairement ouvert et sans mot de passe** : toute personne à portée pouvant rejoindre le réseau peut **commander le servo, modifier les mémoires et déclencher la veille**. Ce risque est un choix explicite ; il doit être indiqué lors de la mise en service.

Dimensionner l’implémentation pour les ressources RAM/Flash/CPU de l’ESP32-C3. Éviter des ressources web lourdes et toute dépendance Internet. Surveiller la consommation plus élevée quand le SoftAP est actif et l’effet potentiel sur l’autonomie ; le Deep Sleep reste prioritaire.

### 12.7. Organisation logicielle cible

Un modèle d’état et de validation des commandes unique, partagé par l’interface physique et le web, pilote :

- le PWM matériel ;
- les boutons et l’encodeur ;
- les mémoires M1/M2 ;
- l’OLED et la batterie ;
- le Deep Sleep et la RTC RAM, y compris l’arrêt du WiFi ;
- le WiFi SoftAP et le DHCP ;
- le DNS et le portail captif ;
- le serveur HTTP et l’API de commandes.

## 13. Roadmap de développement

Le WiFi est construit comme une extension de l’interface physique, pas comme une réécriture de la logique PWM.

| Étape | Livrable | Critère de validation |
|---|---|---|
| 1 | Initialisation GPIO, PWM et régulateur 5 V | PWM 50 Hz / 1500 µs au démarrage ; 5 V activé après PWM |
| 2 | Encodeur et boutons | Appuis court, double (0,5 s), long (1 s) fiables ; pas et limites respectés |
| 3 | Mémoires et fréquence | M1/M2, 50–400 Hz, saturation de durée, pas précis/rapide |
| 4 | OLED et batterie | Durée/fréquence, M1, M2, précis/rapide, batterie, état WiFi visibles |
| 5 | Veille manuelle et automatique | 5 V coupé, OLED effacé et éteint, sommeil après 5 min |
| 6 | Réveil et restauration RTC | Réveil M1/M2 sans rappel ; < 1 h restaure ; ≥ 1 h réinitialise |
| 7 | SoftAP ouvert, DHCP, serveur HTTP, activation par M1 + M2 | Smartphone connecté sans Internet ; page locale accessible |
| 8 | DNS et portail captif | Détection et proposition de portail sur plusieurs OS ; URL de repli fonctionnelle |
| 9 | Page responsive complète | Toutes les fonctions physiques sont disponibles depuis la page |
| 10 | Synchronisation multi-clients | Web et OLED cohérents ; modifications physiques reflétées sans rechargement |
| 11 | Intégration alimentation / Deep Sleep | Les seules interactions réinitialisent la minuterie ; veille malgré clients connectés ; WiFi coupé au réveil |
| 12 | Essais de robustesse et consommation | PWM stable sous charge WiFi ; déconnexions/reconnexions ; RAM et autonomie contrôlées |
| **Jalon** | **Testeur physique + web opérationnel** | Tous les tests passés, WiFi coupé et actif |

## 14. Critères de recette globaux

- **Réglages :** 500–2500 µs, 50–400 Hz, pas 1/100 µs et 1/10 Hz, valeur configurée indépendante de la saturation effective.
- **Mémoires :** M1=1000 µs et M2=1500 µs au premier démarrage ; rappels/écritures corrects sans Flash.
- **Interface physique :** aucune confusion entre appui court, double et long ; réaction visible sur l’OLED.
- **Réveil :** M1/M2 réveillent sans rappeler leur mémoire ; dernier état restauré si < 3600 s, valeurs par défaut sinon.
- **Alimentation :** 5 V coupé pendant le sommeil ; OLED effacé/éteint ; délai inactivité 300 s.
- **Réseau :** réseau AP ouvert, aucune dépendance Internet, page réellement autonome.
- **Portail :** accès manuel toujours possible si affichage automatique du portail non proposé par le client.
- **Cohérence :** changements physiques/web visibles rapidement sur toutes les interfaces ; les requêtes de simple consultation n’empêchent pas le sommeil.
- **Robustesse :** testeur utilisable sans client WiFi ; les pertes de connexion n’affectent pas le PWM ; reconnexion possible après réveil.

## 15. Décisions encore ouvertes et vérifications indispensables

### Choix d’interface / implémentation non figés

1. **Précision initiale** : mode précis recommandé au démarrage/réveil, non formellement validé.
2. **Batterie** : résistances du diviseur, calibration, format de l’indicateur et seuils d’alerte.
3. **Interface** : mise en page OLED et web, éventuelle saisie directe, confirmations pour « enregistrer » et « veille ».
4. **WiFi** : SSID exact, adresse IP AP, limite du nombre de clients et comportement détaillé si connexion simultanée.
5. **Réalisation** : environnement (Arduino-ESP32 / ESP-IDF), bibliothèques et choix exact des endpoints réseau.

### Validations techniques (ne pas considérer comme acquises avant essais)

1. Vérifier le réveil simultané par GPIO2/GPIO3 avec boutons actifs LOW, la polarisation pendant Deep Sleep, et l’effet du strapping de GPIO2 au redémarrage.
2. Vérifier que l’horloge choisie pour calculer la durée de Deep Sleep reste exploitable après réveil, ainsi que la validité de la sauvegarde RTC (signature/version, éventuel CRC).
3. Valider les niveaux de sortie et l’ordre d’activation PWM/5 V, en particulier les signaux UART de GPIO21 au boot, puisqu’aucune protection PWM n’est prévue.
4. Vérifier la précision du PWM et le cas 100 % de duty cycle à 400 Hz / 2500 µs.
5. Mesurer le courant en activité WiFi coupé, en activité SoftAP actif, et en Deep Sleep (OLED alimenté, diviseur, régulateur éteint).
6. Tester le portail captif sur les plateformes visées ; ne pas promettre l’ouverture automatique sur chaque OS ou navigateur.

---

**État du projet :** spécifications fonctionnelles validées, y compris **WiFi coupé au démarrage et activé par M1 + M2, AP ouvert et veille après 5 minutes même avec clients connectés**. Le tableau de roadmap définit l’ordre de livraison et les tests. Les éléments de la section 15 restent ouverts ou nécessitent une validation sur matériel.
