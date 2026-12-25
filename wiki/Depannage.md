# Dépannage

[[English version|Troubleshooting]]

Chaque problème ci-dessous donne le symptôme, la cause et la solution. Pour signaler un problème, ouvrez **Réglages**,
**Système**, **Diagnostic** dans l’application. Cet écran montre le boîtier, ses décodeurs et les journaux récents.

## Le téléviseur n’apparaît pas dans Recopie de l’écran

- **Cause** : votre appareil et le boîtier ne sont pas sur le même réseau local, ou l’application n’est pas lancée.
- **Solution** : connectez-les au même Wi-Fi ou au même routeur. Un Wi-Fi invité séparé du réseau principal ne
  fonctionne pas, les données mobiles non plus. Ouvrez Moonie AirCast : l’écran d’accueil doit afficher
  **Prêt à recevoir**. Dans **Diagnostic**, la ligne **Découverte** doit indiquer **Annoncé sur le réseau**.

## L’application ne passe pas au premier plan quand un appareil se connecte

- **Cause** : la superposition n’est pas autorisée, ou **Afficher à la connexion** est désactivé.
- **Solution** : autorisez la superposition, comme l’explique [[Installation|Installation-FR]]. Activez ensuite
  **Afficher à la connexion** sous **Récepteur**.

## Une vidéo protégée reste noire, ou l’application refuse de la lire

- **Cause** : les applications de streaming comme Netflix, Disney+ ou l’app Apple TV protègent leurs films et séries.
  Votre appareil les masque avant qu’ils n’arrivent sur le téléviseur, car Moonie AirCast n’est pas certifié par Apple.
  L’application n’y peut rien.
- **Solution** : utilisez l’application du service directement sur le boîtier. Si le service le permet, diffusez depuis
  votre téléphone vers cette application.

## Une vidéo reste noire dans un navigateur basé sur Chromium, sur un Mac

- **Cause** : cela semble venir de la façon dont le navigateur affiche la vidéo, et non de Moonie AirCast ni de la
  protection des vidéos.
- **Solution** : essayez de lire la vidéo dans un autre navigateur, comme Safari.

## Le téléviseur affiche Pas encore d’image

- **Cause** : un appareil est connecté, mais aucune image n’est arrivée.
- **Solution** : sélectionnez **Relancer**. Votre appareil se reconnecte et envoie une image neuve.

## Un deuxième appareil ne peut pas se connecter

- **Cause** : un autre appareil recopie déjà son écran. Par défaut, un nouvel appareil attend qu’il s’arrête.
- **Solution** : arrêtez la recopie en cours, ou activez **Nouvelle connexion prioritaire** sous **Récepteur**.

## Les bords de l’image sont coupés

- **Cause** : le téléviseur rogne les bords de l’image.
- **Solution** : augmentez **Bordure d’écran**, sous **Vidéo et audio**, jusqu’à voir le trait fin sur les quatre côtés.

## Le son et l’image sont décalés

- **Cause** : selon le téléviseur et le boîtier, le son et l’image ne mettent pas le même temps à être joués.
- **Solution** : réglez **Synchro A/V** dans le menu rapide, ou sous **Vidéo et audio**. Une valeur positive retarde le
  son. Une valeur négative retarde l’image.

## Android refuse d’installer la mise à jour

- **Cause** : l’application installée et le nouvel APK ne sont pas signés avec la même clé. C’est le cas, par exemple,
  avec un APK que vous avez compilé vous-même.
- **Solution** : désinstallez d’abord l’application, puis installez le nouvel APK. La désinstallation efface ses
  réglages et ses appareils appairés.
