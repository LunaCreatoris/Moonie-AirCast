# Installation

[[English version|Installation]]

## Obtenir l’APK

Chaque version, sur la [page des versions](https://github.com/LunaCreatoris/Moonie-AirCast/releases), propose un seul
APK pour tous les boîtiers pris en charge, `moonie-aircast-X.Y.Z.apk`, et sa somme SHA-256,
`moonie-aircast-X.Y.Z.apk.sha256`. Pour le vérifier, lancez `sha256sum --check moonie-aircast-X.Y.Z.apk.sha256`, ou
`shasum -a 256 --check` sous macOS. Le résultat doit se terminer par `OK`. Sinon, n’installez pas l’APK.

## Installer avec adb

Il vous faut un ordinateur sur le même réseau, avec [adb](https://developer.android.com/tools/adb). Les noms des menus
peuvent varier légèrement d’un boîtier à l’autre.

1. Sur le boîtier, ouvrez **Paramètres**, **Préférences de l’appareil**, **À propos**. Sélectionnez **Build** sept fois
   pour débloquer les options pour les développeurs.
2. Revenez à **Préférences de l’appareil**, ouvrez **Options pour les développeurs** et activez le débogage réseau.
   Sur certains boîtiers sous Android 11 ou plus, c’est **Débogage sans fil**. Notez l’adresse, comme `192.0.2.50`.
3. Avec **Débogage sans fil** seulement : choisissez d’associer l’appareil avec un code. Sur l’ordinateur, lancez
   `adb pair` avec l’adresse et le port affichés, puis saisissez le code. Ensuite, à la place de 5555 ci-dessous,
   utilisez le port affiché sur l’écran **Débogage sans fil**.
4. Installez l’application et autorisez-la à s’afficher par-dessus les autres applications :

```sh
adb connect 192.0.2.50:5555
adb install -r moonie-aircast-X.Y.Z.apk
adb shell appops set fr.lunacreatoris.moonie.aircast SYSTEM_ALERT_WINDOW allow
```

Si le boîtier demande d’autoriser le débogage depuis cet ordinateur, choisissez de toujours l’autoriser et confirmez.

## Installer sans adb

Copiez l’APK sur une clé USB, ou téléchargez-le sur le boîtier avec un navigateur. Ouvrez-le avec un gestionnaire de
fichiers sur le boîtier. Android vous demande d’autoriser cette application à installer des applications inconnues.
Autorisez-la, puis installez. Ce n’est pas encore testé sur un vrai boîtier.

## Autoriser la superposition

L’application doit pouvoir s’afficher par-dessus les autres. Sinon, elle ne passe pas au premier plan quand un appareil
commence la recopie, et vous devez l’ouvrir vous-même. La commande adb ci-dessus donne cette autorisation. Sans adb,
cherchez dans les **Paramètres** du boîtier, sous **Applications**, l’accès spécial pour s’afficher par-dessus d’autres
applications, et activez-le pour Moonie AirCast. Le chemin peut varier, et certains boîtiers n’ont pas cet écran :
utilisez alors adb. Pour vérifier, ouvrez **Réglages**, **Système**, **Diagnostic** dans l’application. La ligne
**Superposition** doit indiquer **Autorisée**.

## Faire la première recopie

1. Ouvrez Moonie AirCast depuis l’écran d’accueil du téléviseur. Il affiche **Prêt à recevoir**.
2. Sur votre iPhone, iPad ou Mac, ouvrez **Recopie de l’écran** et choisissez le téléviseur.
3. Le téléviseur affiche **Un appareil veut se connecter** et un code. Saisissez ce code sur votre appareil.

Votre écran apparaît sur le téléviseur. Votre appareil est appairé : la prochaine fois, il se connecte sans code.

## Installer une mise à jour

Si la recherche de mises à jour est activée et qu’une nouvelle version existe, l’écran d’accueil affiche
**Version X.Y.Z disponible**. Dans l’application, ouvrez **Réglages**, **À propos**, puis **Nouvelle version** : un QR
code mène à la page de la version. Téléchargez le nouvel APK et installez-le comme le premier. L’application garde ses
réglages et ses appareils appairés. Si Android refuse la mise à jour, voyez [[Dépannage|Depannage]].
