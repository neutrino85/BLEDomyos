# Domyos BLE ESP32-S3 Display

Ce projet connecte un **ESP32-S3 SuperMini** équipé d'un écran TFT ST7735 à un vélo d'appartement Domyos compatible FTMS et à un capteur de fréquence cardiaque BLE (type montre Amazfit ou Xiaomi). Il affiche les données de séance en temps réel, les enregistre dans InfluxDB et envoie un rapport de fin de séance via Ntfy.

## Quelques photos du projet

||||||
|:---:|:---:|:---:|:---:|:---:|
| ![face](./face.jpg) | ![Profile](./connexion.jpg) | ![Arrière](./switchusb.jpg) | ![Top](./top.jpg) | ![Batterie](./batt.jpg) |

## Matériel requis
- ESP32-S3 SuperMini
- Écran TFT SPI ST7735 (1.8" ou 1.77", résolution 128×160)
- Vélo d'appartement compatible FTMS (ex: Domyos EL100)
- Capteur de fréquence cardiaque BLE (ex: montre Amazfit ou Xiaomi)
- Batterie LiPo
- 2 résistances (valeurs identiques, entre 10kΩ et 100kΩ) pour le pont diviseur batterie

## Impression 3D
Le boitier se trouve sur Thingiverse : https://www.thingiverse.com/thing:4965564

## Fonctionnalités
- **Connexion BLE (FTMS)** : Récupération de la vitesse, distance, cadence et calories.
- **Capteur HR Xiaomi/Amazfit** : Scan et récupération de la fréquence cardiaque via les *Manufacturer Data* BLE.
- **Affichage TFT** :
  - Chronomètre automatique (ne tourne que lorsque l'on pédale).
  - Code couleur de la fréquence cardiaque (Blanc / Vert / Orange / Rouge selon les zones cardio).
  - Barre des tâches en bas : jauge batterie, état BLE, barres WiFi.
- **Portail de configuration Web** : À la première mise en route (ou si le WiFi est inconnu), l'ESP32 crée un point d'accès `Domyos-Config` (IP `192.168.4.1`). Tous les paramètres sont configurables depuis un navigateur, sans recompiler.
- **Envoi de données** :
  - **InfluxDB** : Enregistrement régulier toutes les 5 secondes (vitesse, cadence, distance, calories, FC, batterie) et reprise du chrono journalier si la séance n'est pas terminée
  - **Ntfy** : Notification push à la fin de la séance avec le récapitulatif complet (30s sans pédaler).
- **Surveillance batterie** : Pont diviseur de tension sur GPIO 13 (ADC) + GPIO 7 (masse commandée). Lecture toutes les 30 secondes, sans fuite de courant entre les mesures.
- **Rétroéclairage PWM** : Luminosité de l'écran réglable via le portail web et sauvegardée en flash (GPIO 8, canal PWM 0).
- **Arduino OTA** : Mises à jour du code sans fil (Over-The-Air) via le réseau Wi-Fi local.

## Brochage (ESP32-S3 SuperMini)

### Écran TFT ST7735
| Signal | GPIO |
|--------|------|
| MOSI   | 6    |
| SCLK   | 4    |
| CS     | 7    |
| DC     | 1    |
| RST    | 5    |
| BL (rétroéclairage PWM) | 8 |

### Batterie LiPo (pont diviseur)
| Rôle | GPIO |
|------|------|
| Lecture ADC (milieu du pont) | 3 |
| Masse commandée (bas du pont) | 2 |

Câblage : `+ Batterie` → `R1` → `GPIO 3` → `R2` → `GPIO 2`

> **Calibration** : Si vos deux résistances ne sont pas parfaitement identiques, mesurez les tensions de chaque côté du pont avec un multimètre et calculez le ratio réel :
> ```
> BAT_RATIO = (V_haut + V_bas) / V_bas
> ```
> Remplacez la valeur `2.0933` dans `readBatteryLevel()` par votre ratio.

## Dépendances (Bibliothèques Arduino)
Installez les bibliothèques suivantes via le gestionnaire de bibliothèques de l'IDE Arduino :
- `NimBLE-Arduino` (par h2zero) — Recommandé : version 1.4.x
- `TFT_eSPI` (par Bodmer)
- `ESP8266 Influxdb` (par Tobias Schürg) — *Compatible ESP32*
- `arduino-esp32` (par Espressif) — **Version 2.0.14 obligatoire**

> ⚠️ Le core arduino-esp32 **3.x** n'est pas compatible : il utilise une API `ledcAttach()` différente de la version 2.x utilisée ici (`ledcSetup` / `ledcAttachPin` / `ledcWrite`).

## Configuration de TFT_eSPI
Remplacez le fichier `User_Setup.h` de la bibliothèque TFT_eSPI (généralement dans `Documents/Arduino/libraries/TFT_eSPI/`) par le fichier `User_Setup.h` fourni dans ce dépôt.

Paramètres clés :
```cpp
#define ST7735_DRIVER
#define TFT_WIDTH  128
#define TFT_HEIGHT 160
#define ST7735_ROBOTLCD  // A adapter si l'affichage est blanc ou decalé

#define TFT_MOSI 6
#define TFT_SCLK 4
#define TFT_CS   7
#define TFT_DC   1
#define TFT_RST  5
```

## Portail de configuration Web
Tous les paramètres sont configurables sans recompilation via un navigateur web :

1. Au premier démarrage (ou si le WiFi sauvegardé est inaccessible), l'ESP32 crée le réseau **`Domyos-Config`**.
2. Connectez-vous à ce réseau depuis votre téléphone ou PC, puis ouvrez **`http://192.168.4.1`**.
3. Remplissez les champs et cliquez sur **Sauvegarder et Redémarrer**.

Paramètres disponibles :
| Section | Paramètre |
|---------|-----------|
| WiFi | SSID, Mot de passe |
| InfluxDB | URL du serveur, Nom de la base |
| Ntfy | URL du serveur, Topic, Token (optionnel) |
| Vélo | Adresse MAC Bluetooth du vélo |
| Écran | Luminosité du rétroéclairage (0-255) |

## Compilation et Flash
1. **Carte** : `ESP32S3 Dev Module`
2. **Schéma de partition** : `Minimal SPIFFS (1.9MB APP with OTA/OTA)` ou `8MB with spiffs`
3. Flashez une première fois en USB.
4. Les mises à jour suivantes peuvent se faire via l'OTA : dans l'IDE Arduino, sélectionnez le port réseau `S3-Sport-Display`.

## Dashboard Grafana
Un fichier `domyos_grafana_dashboard.json` est fourni dans ce dépôt. Pour l'importer :
1. Dans Grafana : **Dashboards → Import → Upload JSON file**.
2. Sélectionnez votre datasource InfluxDB (base `domyos`).

Le dashboard inclut :
- Statistiques en temps réel : vitesse, cadence, FC, distance, calories, batterie
- Graphes temporels : vitesse + cadence, zones cardio colorées, distance et calories cumulées, niveau de batterie
- Rafraîchissement automatique toutes les 5 secondes

![grafana](./Dashboards%20-%20Grafana.png)

## Astuces
- **Chauffe** : Réduire la fréquence CPU de 240 MHz à 80 MHz dans les réglages de carte de l'IDE peut aider si l'ESP32 devient trop chaud (*Tools → CPU Frequency*).
- **Écran blanc au démarrage** : Vérifiez que le rétroéclairage est bien câblé sur GPIO 8 et que `ledcAttachPin(8, 0)` est bien appelé dans le `setup()`.
- **Fil jaune de la batterie LiPo** : Il s'agit d'une thermistance NTC de sécurité. Ne le branchez pas sur l'ESP32, laissez-le isolé (bout de gaine thermorétractable).
