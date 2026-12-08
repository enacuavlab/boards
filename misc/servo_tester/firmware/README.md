# Testeur de servomoteur XIAO ESP32-C3

Implémentation du cahier des charges `testeur_servomoteur_specs.md`.

## Compiler et charger

Avec PlatformIO installé :

```sh
pio run              # compiler
pio run -t upload    # compiler et charger
```

L'image est dans `.pio/build/seeed_xiao_esp32c3/firmware.bin`. Le firmware n'effectue aucune sauvegarde des réglages en Flash. Les ressources web sont compilées dans l'image, sans système de fichiers à téléverser.

## Utilisation

- Rotation : durée ou fréquence, avec saturation aux bornes. En rapide, atteindre le multiple suivant/précédent de 100 µs (durée) ou 10 Hz (fréquence) : 1537 µs → 1600 µs en montant, 1500 µs en descendant. La simple bascule précis/rapide ne modifie pas la valeur.
- Clic encodeur : précis / rapide (action différée pour reconnaître le double clic).
- Double clic dans les 500 ms : durée / fréquence.
- Appui encodeur de 1 s : veille.
- Clic M1/M2 : rappel ; appui de 1 s : mémorisation de la durée seule.
- M1 et M2 maintenus ensemble 1 s : WiFi activé / désactivé. Ce geste ne rappelle ni ne mémorise rien. Le WiFi est coupé au démarrage et après chaque réveil. L'icône WiFi en haut de l'écran est barrée quand il est coupé.
- Veille automatique après 300 s sans commande. Les consultations web et les clients connectés ne repoussent pas cette échéance.
- Réveil par M1 ou M2 ; le bouton maintenu au démarrage est ignoré jusqu'au relâchement. La veille attend le relâchement de M1 et M2 pour éviter un réveil immédiat.
- Après moins de 3600 s de sommeil, durée, fréquence et mémoires sont restaurées. Sinon, valeurs par défaut. Le démarrage remet toujours le réglage sur durée / rapide.

Activer le WiFi (M1 + M2 maintenus 1 s), rejoindre le réseau **ServoTester**, ouvert, puis accepter la notification « Se connecter au réseau », ou accéder à **http://4.3.2.1/** si elle n'apparaît pas. Quatre clients maximum. Toute personne connectée peut commander le servo, changer les mémoires et mettre l'appareil en veille. Aucune connexion Internet n'est nécessaire. Le portail ne garantit pas l'ouverture automatique et ne tente pas d'intercepter HTTPS.

Le bouton « Durée / fréquence » choisit le paramètre commun au knob et aux boutons +/−. Le knob affiche et commande la durée en µs ou la fréquence en Hz selon cette sélection. Les boutons − et + encadrent le knob et sont alignés en bas. Un clic au centre bascule précis / rapide ; la valeur et le mode sont affichés au centre. Tourner la couronne à la souris ou au doigt ; les flèches du clavier permettent aussi de le régler, et Début/Fin atteignent les bornes. Les pas sont de 1 µs par 4° en mode précis et 50 µs par 6,75° en rapide. Le premier cran rejoint le multiple suivant/précédent du pas, puis les crans suivants avancent de ce pas (par exemple 1537 → 1550 µs au knob rapide, ou 1500 µs en descendant). En rapide, la plage complète de 500 à 2500 µs correspond donc à 270° (¾ de tour). En fréquence, les pas sont de 1 Hz en précis et 10 Hz en rapide, avec 50–400 Hz sur 270° en rapide. Les flèches clavier utilisent les mêmes pas que le knob. Le repère suit l’angle du doigt à l’échelle 1:1, sans butée visuelle à 270° ni remise à zéro après un tour. La valeur est limitée à 500–2500 µs ou 50–400 Hz selon la sélection. Un changement de paramètre annule le geste et les valeurs en attente du paramètre précédent. La valeur locale suit le geste immédiatement. Les commandes sont envoyées pendant le geste, à 10 Hz maximum, avec au moins 100 ms après chaque réponse et une seule requête en cours ; les valeurs intermédiaires sont regroupées et la dernière est envoyée même après relâchement. En cas d’échec, les commandes restantes sont abandonnées sans rejeu automatique à la reconnexion.

La page affiche les changements physiques et ceux des autres navigateurs par consultation HTTP toutes les 500 ms. Un léger effet CSS signale l’appui sur les boutons, sans indicateur d’attente ni message de confirmation. Un clic pendant une synchronisation attend sa fin avant d’être transmis. Après veille ou perte réseau, les commandes sont grisées et la page tente de retrouver l'appareil. Le WiFi ne permet pas de le réveiller.

## Configuration matérielle

Le brochage correspond au cahier des charges. OLED SSD1306 à l'adresse I²C **0x3C**, 128 × 64. Modifier l'adresse dans `src/main.cpp` si nécessaire. EN est actif HIGH par défaut (`include/config.h`). Installer le pull-down externe 100 kΩ sur EN pour le démarrage, et le pull-up externe 10 kΩ sur M2. Un pull-up externe sur M1 est également recommandé pour fiabiliser le réveil ; les résistances internes sont configurées par l'API de sommeil du C3.

Le rapport du diviseur batterie vaut 2,0 par défaut (deux résistances égales). Le modifier dans les `build_flags` de l'environnement si le montage diffère ; `0` désactive la mesure :

```ini
-D BATTERY_DIVIDER_RATIO=2.0f
-D BATTERY_CALIBRATION=1.0f
```

Le rapport vaut `(Rhaut + Rbas) / Rbas`. Choisir les résistances en respectant la plage ADC réelle, les tolérances et l'impédance d'acquisition. Comparer la tension mesurée à un multimètre puis ajuster `BATTERY_CALIBRATION`. OLED et web affichent la même tension filtrée, sans pourcentage arbitraire ni seuil d'arrêt non spécifié.

## Architecture et précision

`include/model.h` contient l'état partagé, les commandes et l'anti-rebond. `include/retention.h` contient validation RTC, somme de contrôle et calcul de forme d'onde. `src/pwm_output.cpp` et `include/pwm_period.h` assurent la transmission PWM continue et son encodage. `src/main.cpp` assure entrées, sortie, OLED, ADC, sommeil et serveurs. `include/web_page.h` contient la page autonome.

La boucle Arduino sérialise les commandes physiques et HTTP : dernière commande traitée gagnante. Aucune tâche FreeRTOS applicative supplémentaire ni verrou sur le modèle n'est nécessaire. L'encodeur utilise des interruptions courtes et un accumulateur protégé ; un cran correspond à deux transitions quadrature. Le facteur `EncoderTransitionsPerDetent` dans `include/config.h` permet de l'adapter si l'encodeur physique diffère. L'anti-rebond des boutons est de 25 ms.

Le PWM utilise un flux RMT continu à 1 MHz : durée haute entière en µs, période arrondie à la µs la plus proche. L'erreur de période est donc au maximum 0,5 µs, hors tolérance d'horloge. À 400 Hz / 2500 µs, la sortie reste HIGH. Chaque période complète occupe 24 symboles, soit une moitié de la mémoire RMT de 48 symboles. Une interruption recharge uniquement la moitié inactive ; le matériel génère les fronts sans interruption à leur échéance.

Une modification de durée ou de fréquence publie une période en attente sans arrêter, réinitialiser ou relancer le transmetteur. La période en cours et celles déjà préparées restent intactes. Le nouveau réglage apparaît uniquement à une frontière de période, après au plus deux anciennes périodes (40 ms à 50 Hz). Plusieurs changements avant le prochain remplissage sont regroupés : le dernier réglage est retenu. Les changements de fréquence suivent la même règle ; le cycle courant se termine à son ancienne fréquence.

Le remplissage RMT requiert que son interruption de priorité 3 soit servie en moins d'une période (2,5 ms au cas le plus rapide). Il faut valider cette marge sous charge WiFi sur la carte ; une désactivation prolongée des interruptions ou du cache Flash peut provoquer un sous-remplissage avec la configuration Arduino précompilée. Aucun accès Flash applicatif n'est effectué pendant l'activité. L'arrêt RMT est réservé à la mise en veille, après coupure du 5 V.

Le 5 V reste désactivé pendant l'initialisation du PWM et de l'écran. Avant sommeil : sauvegarde des quatre valeurs, coupure EN, effacement / DISPLAYOFF, arrêt radio, sortie PWM LOW, maintien EN LOW et réveil GPIO2/3 actif LOW. La référence `gettimeofday` est enregistrée juste avant le sommeil ; l'horloge système RTC conserve le temps pendant Deep Sleep. Signature, version, checksum, plages et durée sont contrôlées au réveil.

Le serveur HTTP synchrone privilégie une empreinte réduite. Les requêtes anormalement lentes peuvent retarder les commandes physiques jusqu'au timeout de la bibliothèque ; elles n'interrompent pas la génération matérielle du signal. Une panne de création du SoftAP laisse les commandes physiques opérationnelles.

## API locale

- `GET /api/state` : état JSON, tension (`null` si non configurée), alimentation, veille et révision. Aucune activité utilisateur enregistrée.
- `POST /api/command`, corps `application/x-www-form-urlencoded` : `action` et `value`.
- Actions : `pulse`, `frequency`, `step` (valeur −1 ou +1), `precision`, `selection`, `recall1`, `recall2`, `store1`, `store2`, `sleep`.
- Les durées/fréquences sont saturées aux bornes ; les commandes inconnues ou valeurs mal formées sont rejetées. La réponse fournit l'état après traitement. Une veille déjà demandée refuse les nouvelles commandes avec HTTP 409.

La veille web ménage au moins 250 ms pour envoyer son accusé avant l'arrêt. Les routes de détection de portail sont redirigées vers la page locale. Le DNS (`include/captive_dns.h`) ne répond qu'aux noms de détection de portail d'Android, iOS/macOS, Windows, Firefox et NetworkManager, et à `servotester` ; les autres noms reçoivent REFUSED, pour qu'un ordinateur relié aussi à Internet (Ethernet) garde sa résolution normale. L'adresse 4.3.2.1 n'est pas privée : Android ignore sa détection et affiche « pas d'Internet » quand le nom de détection pointe vers une adresse privée.

## Vérifications

Tests de logique sur la machine hôte :

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Iinclude test/model_test.cpp -o /tmp/servo-model-test
/tmp/servo-model-test

g++ -std=c++11 -Wall -Wextra -Werror -Itest/fakes -Iinclude test/pwm_output_test.cpp src/pwm_output.cpp -o /tmp/servo-pwm-test
/tmp/servo-pwm-test

g++ -std=c++11 -Wall -Wextra -Werror -Iinclude test/captive_dns_test.cpp -o /tmp/servo-dns-test
/tmp/servo-dns-test

node test/web_knob_test.cjs
```

Les tests couvrent pas non arrondis, limites, indépendance fréquence/mémoires, rebonds, clic simple/double sans action parasite, appui long, bouton tenu au réveil, débordement de `millis`, données RTC corrompues ou hors plage, démarrage à froid, seuil strict d'une heure et toutes les combinaisons durée/fréquence autorisées pour le calcul RMT, avec vérification de chaque segment encodé (durées positives, durée haute exacte, période complète et absence de fronts parasites).

Le test du transport utilise un pilote RMT simulé : une seule transmission est démarrée, les mises à jour ne touchent pas les périodes déjà en tampon, les changements de fréquence et de/vers 100 % passent par des périodes complètes, et seul le sommeil arrête le périphérique. Il ne simule pas les délais réels des interruptions.

À valider sur carte avant recette :

1. Oscilloscope : 50 Hz / 1500 µs au démarrage, pas de 1 µs, 400 Hz / 2500 µs constamment HIGH, changements de durée pendant les phases HIGH et LOW sans impulsion anticipée ni tronquée, transitions de fréquence et de/vers 100 %, et fonctionnement sous charge réseau.
2. Ordre PWM / EN, polarité réelle du régulateur, EN maintenu LOW en sommeil ; GPIO21 peut émettre de l'UART au boot.
3. Réveil par GPIO2 et GPIO3, strapping M2 et encodeur tenu au reset, absence de rappel après réveil.
4. Sommeil court puis ≥ 1 h, et retour aux défauts après coupure d'alimentation.
5. Veille à 5 min avec plusieurs pages ouvertes, commandes physiques/web simultanées, retour après reconnexion.
6. Batterie calibrée, OLED absent, autonomie et consommation en veille.
7. Portail captif Android, iOS et Windows ; accès manuel de repli.

Les compilations et tests hôte ne remplacent pas ces essais matériels. Aucun flashage ni essai électrique n'est effectué automatiquement.
