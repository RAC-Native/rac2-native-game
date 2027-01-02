// Our pages' words in English, French, German, Spanish, Italian (UTF-8; rc_menu.cpp's glyphs() makes them the font's).
#pragma once

#include <runtime/kernel/languages.h>
#include <runtime/recomp/rc_menu.h>

namespace rac2::rc {
namespace {

int language() {
    const int loaded = text_language_loaded();
    return loaded >= 2 && loaded <= 5 ? loaded - 1 : 0;
}

using Words = const char* [5];
constexpr Words labels[] = {
    {"Exit to desktop", "Retour au bureau", "Zum Desktop", "Salir al escritorio", "Torna al desktop"},
    {"Mouse settings", "Régler la vue à la souris", "Kamera mit der Maus steuern", "Ajustar vista con ratón", "Regola la visuale col mouse"},
    {"Style and aim", "Style et visée", "Stil und Zielen", "Estilo y puntería", "Stile e mira"},
    {"Return to title", "Retour au titre", "Zum Titelbild", "Volver al título", "Torna al titolo"},
    {"Game options", "Options de jeu", "Spieloptionen", "Opciones de juego", "Opzioni di gioco"},
    {"Quality and detail", "Qualité et détails", "Qualität und Details", "Calidad y detalle", "Qualità e dettagli"},
    {"Window and resolution", "Fenêtre et résolution", "Fenster und Auflösung", "Ventana y resolución", "Finestra e risoluzione"},
    {"Pad, aim and buttons", "Manette et visée", "Controller und Tasten", "Mando y botones", "Gamepad, mira e tasti"},
    {"Open a save", "Charger une partie", "Spielstand öffnen", "Abrir partida", "Apri un salvataggio"},
    {"Save progress", "Sauvegarder la partie", "Spielstand sichern", "Guardar progreso", "Salva i progressi"},
    {"Audio and Language", "Audio et langue", "Audio und Sprache", "Audio e idioma", "Audio e lingua"},
    {"Sound and subtitles", "Son et sous-titres", "Ton und Untertitel", "Sonido y subtítulos", "Suono e sottotitoli"},
    {"Adjust sound, languages and subtitles.", "Règle le son, les langues et les sous-titres.", "Ton, Sprache und Untertitel einstellen.", "Ajusta sonido, idiomas y subtítulos.", "Regola audio, lingue e sottotitoli."},
    {"Music volume", "Volume musique", "Musiklautstärke", "Volumen de música", "Volume musica"},
    {"Effects volume", "Volume effets", "Effektlautstärke", "Volumen de efectos", "Volume effetti"},
    {"Quick Select pause", "Pause sélection rapide", "Schnellwahlpause", "Pausa de selección rápida", "Pausa scelta rapida"},
    {"Pause while choosing a weapon.", "Mets le jeu en pause pendant le choix.", "Spiel bei der Waffenwahl pausieren.", "Pausa al elegir arma.", "Metti in pausa mentre scegli un'arma."},
    {"Help text", "Aide écrite", "Hilfetexte", "Texto de ayuda", "Testi di aiuto"},
    {"Spoken help", "Aide vocale", "Sprachhilfe", "Ayuda de voz", "Aiuto vocale"},
    {"Show gameplay tips.", "Affiche les conseils.", "Tipps im Spiel anzeigen.", "Muestra consejos de juego.", "Mostra i suggerimenti di gioco."},
    {"Play spoken tips.", "Lis les conseils à voix haute.", "Tipps vorlesen.", "Reproduce los consejos de voz.", "Riproduci i suggerimenti vocali."},
    {"Horizontal axis", "Axe horizontal", "Horizontale Achse", "Eje horizontal", "Asse orizzontale"},
    {"Vertical axis", "Axe vertical", "Vertikale Achse", "Eje vertical", "Asse verticale"},
    {"Rotation speed", "Vitesse de rotation", "Drehgeschwindigkeit", "Velocidad de giro", "Velocità rotazione"},
    {"Inverted", "Inversé", "Invertiert", "Invertido", "Invertito"},
    {"Normal", "Normal", "Normal", "Normal", "Normale"},
    {"Axes and rotation speed", "Axes et vitesse de rotation", "Achsen und Drehgeschwindigkeit", "Ejes y velocidad de giro", "Assi e velocità di rotazione"},
    {"Subtitles", "Sous-titres", "Untertitel", "Subtítulos", "Sottotitoli"},
    {"Subtitles in the movies", "Sous-titres des vidéos", "Untertitel in den Filmen", "Subtítulos de los vídeos", "Sottotitoli nei filmati"},
    {"Sound", "Son", "Ton", "Sonido", "Audio"},
    {"Mono", "Mono", "Mono", "Mono", "Mono"},
    {"Stereo", "Stéréo", "Stereo", "Estéreo", "Stereo"},
    {"Audio Mix", "Mixage", "Mischung", "Mezcla", "Mix audio"},
    {"High Precision", "Haute précision", "Hohe Präzision", "Alta precisión", "Alta precisione"},
    {"Speakers", "Enceintes", "Lautsprecher", "Altavoces", "Altoparlanti"},
    {"Output mode", "Mode de sortie", "Ausgabemodus", "Modo de salida", "Modalità di uscita"},
    {"Camera", "Caméra", "Kamera", "Cámara", "Telecamera"},
    {"Slow", "Lente", "Langsam", "Lenta", "Lenta"},
    {"Slot", "Emplacement", "Platz", "Ranura", "Slot"},
    {"Bolts", "Boulons", "Bolts", "Guitones", "Bolt"},
    {"Choose a slot to save.", "Choisis un emplacement.", "Speicherplatz wählen.", "Elige una ranura para guardar.", "Scegli uno slot per salvare."},
    {"Choose a game to load.", "Choisis une partie.", "Spielstand wählen.", "Elige una partida.", "Scegli una partita da caricare."},
    {"No gadgets yet.", "Aucun gadget pour le moment.", "Noch keine Gadgets.", "Aún no tienes artilugios.", "Non hai ancora gadget."},
    {"Empty", "Vide", "Leer", "Vacío", "Vuoto"},
    {"Pause", "Pause", "Pause", "Pausa", "Pausa"},
    {"Main menu", "Menu principal", "Hauptmenü", "Menú principal", "Menu principale"},
    {"Select a category.", "Choisis une catégorie.", "Kategorie wählen.", "Elige una categoría.", "Scegli una categoria."},
    {"Use L1 and R1 to switch control styles.", "L1 et R1 changent le style de jeu.", "Mit L1 und R1 den Steuerungsstil wechseln.", "Cambia de estilo con L1 y R1.", "Usa L1 e R1 per cambiare stile di controllo."},
    {"Pick a controller.", "Choisis une manette.", "Controller wählen.", "Elige un mando.", "Scegli il controller da usare."},
    {"Switch vibration on or off.", "Active ou coupe les vibrations.", "Vibration ein- oder ausschalten.", "Activa o desactiva la vibración.", "Attiva o disattiva la vibrazione."},
    {"HD Fonts", "Polices HD", "HD-Schrift", "Letras HD", "Caratteri HD"},
    {"HD Icons", "Icônes HD", "HD-Symbole", "Iconos HD", "Icone HD"},
    {"HD Menus", "Menus HD", "HD-Menüs", "Menús HD", "Menu HD"},
    {"Confirm reset?", "Confirmer ?", "Zurücksetzen?", "¿Confirmar?", "Confermi?"},
    {"Cross again to reset. Triangle cancels.", "Croix pour réinitialiser. Triangle annule.", "Kreuz zum Zurücksetzen. Dreieck bricht ab.", "Equis para restablecer. Triángulo cancela.", "Di nuovo Croce per ripristinare. Triangolo annulla."},
    {"Display", "Affichage", "Anzeige", "Pantalla", "Schermo"},
    {"Graphics", "Graphismes", "Grafik", "Gráficos", "Grafica"},
    {"Controls", "Commandes", "Steuerung", "Controles", "Controlli"},
    {"Language", "Langue", "Sprache", "Idioma", "Lingua"},
    {"Gameplay", "Jeu", "Spiel", "Juego", "Gioco"},
    {"Exit to Desktop", "Quitter le jeu", "Zum Desktop", "Salir al escritorio", "Esci al desktop"},
    {"Rumble strength", "Force des vibrations", "Vibrationsstärke", "Fuerza de vibración", "Forza vibrazione"},
    {"Weak", "Faible", "Schwach", "Baja", "Bassa"},
    {"Strong", "Forte", "Stark", "Alta", "Alta"},
    {"Controller", "Manette", "Controller", "Mando", "Controller"},
    {"Style", "Style", "Stil", "Estilo", "Stile"},
    {"Buttons", "Touches", "Tasten", "Botones", "Tasti"},
    {"Mouse", "Souris", "Maus", "Ratón", "Mouse"},
    {"Feedback", "Vibrations", "Vibration", "Vibración", "Vibrazione"},
    {"Monitor", "Moniteur", "Monitor", "Monitor", "Monitor"},
    {"Window Size", "Taille de la fenêtre", "Fenstergröße", "Tamaño de ventana", "Dimensioni finestra"},
    {"Frame Rate Cap", "Limite d'images/s", "Bildratenlimit", "Límite de FPS", "Limite FPS"},
    {"Render Resolution", "Résolution interne", "Renderauflösung", "Resolución interna", "Risoluzione interna"},
    {"Aspect Ratio", "Format d'image", "Seitenverhältnis", "Relación de aspecto", "Formato schermo"},
    {"Fit to Screen", "Ajustement", "Bildanpassung", "Ajuste de imagen", "Adatta allo schermo"},
    {"Field of View", "Champ de vision", "Sichtfeld", "Campo de visión", "Campo visivo"},
    {"Anti-aliasing", "Anticrénelage", "Kantenglättung", "Suavizado", "Antialiasing"},
    {"Texture Detail", "Textures", "Texturdetails", "Texturas", "Dettaglio texture"},
    {"World Renderer", "Rendu du décor", "Weltdarstellung", "Dibujo del mundo", "Disegno del mondo"},
    {"Level of Detail", "Niveau de détail", "Detailstufe", "Nivel de detalle", "Livello di dettaglio"},
    {"Vibration", "Vibrations", "Vibration", "Vibración", "Vibrazione"},
    {"Game Speed", "Vitesse du jeu", "Spieltempo", "Velocidad del juego", "Velocità di gioco"},
    {"GPU (next start)", "GPU (au démarrage)", "GPU (Neustart)", "GPU (al reiniciar)", "GPU (al riavvio)"},
    {"Video Driver", "Pilote vidéo", "Grafiktreiber", "Controlador de vídeo", "Driver video"},
    {"Video Driver (next start)", "Pilote (au démarrage)", "Treiber (Neustart)", "Vídeo (al reiniciar)", "Driver (al riavvio)"},
    {"Preset", "Profil", "Voreinstellung", "Perfil", "Profilo"},
    {"Ambient Occlusion", "Occlusion ambiante", "Umgebungsverdeckung", "Oclusión ambiental", "Occlusione ambientale"},
    {"AO Intensity", "Force de l'effet", "Stärke des Effekts", "Intensidad del efecto", "Intensità effetto"},
    {"Dynamic Shadows", "Ombres dynamiques", "Dynamische Schatten", "Sombras dinámicas", "Ombre dinamiche"},
    {"Surface Detail", "Détail des surfaces", "Oberflächendetails", "Detalle de superficies", "Dettagli superfici"},
    {"Placed Lights", "Lumières ajoutées", "Zusatzlichter", "Luces añadidas", "Luci aggiunte"},
    {"Needs Native", "Rendu natif requis", "Nativ erforderlich", "Requiere Nativo", "Richiede Nativo"},
    {"Needs Vulkan", "Vulkan requis", "Vulkan erforderlich", "Requiere Vulkan", "Richiede Vulkan"},
    {"Sun Rays", "Rayons du soleil", "Sonnenstrahlen", "Rayos de sol", "Raggi del sole"},
    {"Text", "Texte", "Text", "Texto", "Testi"},
    {"Text (next load)", "Texte (au chargement)", "Text (beim Laden)", "Texto (al cargar)", "Testi (al caricamento)"},
    {"Voice", "Voix", "Sprachausgabe", "Voces", "Voci"},
    {"Corrected Texts", "Textes corrigés", "Korrigierte Texte", "Textos corregidos", "Testi corretti"},
    {"Skip Cutscenes", "Passer les scènes", "Videos überspringen", "Omitir escenas", "Salta filmati"},
    {"Intro Movies", "Vidéos d'intro", "Intro-Filme", "Vídeos de intro", "Filmati iniziali"},
    {"Skip", "Passer", "Überspringen", "Saltar", "Salta"},
    {"Fades", "Fondus", "Blenden", "Fundidos", "Dissolvenze"},
    {"Buy All Ammo", "Plein de munitions", "Alle Munition kaufen", "Comprar toda la munición", "Compra tutte le munizioni"},
    {"Quick Select Rings", "Roues de sélection", "Schnellwahlringe", "Anillos de selección", "Anelli scelta rapida"},
    {"Tap Triangle", "Appui Triangle", "Dreieck kurz", "Toque Triángulo", "Tocco Triangolo"},
    {"Fireboots", "Bottes de feu", "Feuerstiefel", "Botas de fuego", "Stivali di fuoco"},
    {"LaserMines", "Mines laser", "Laserminen", "Minas láser", "Mine laser"},
    {"Recovered", "Récupérées", "Wiederentdeckt", "Recuperadas", "Recuperate"},
    {"Pause on Focus Loss", "Pause si inactif", "Pause ohne Fokus", "Pausa sin foco", "Pausa senza focus"},
    {"Fix: Museum Exit", "Correctif : sortie du musée", "Fix: Museumsausgang", "Arreglo: salida del museo", "Fix: uscita dal museo"},
    {"Fix: Sinking Objects", "Correctif : objets flottants", "Fix: sinkende Objekte", "Arreglo: objetos flotantes", "Fix: oggetti sospesi"},
    {"Fix: Outfit Message", "Correctif : message tenue", "Fix: Outfit-Meldung", "Arreglo: aviso de traje", "Fix: avviso costume"},
    {"Fix: Camera Shots", "Correctif : plans caméra", "Fix: Kameraszenen", "Arreglo: planos de cámara", "Fix: inquadrature"},
    {"Fix: Aranos Wrench", "Correctif : clé d'Aranos", "Fix: Aranos-Schlüssel", "Arreglo: llave de Aranos", "Fix: chiave di Aranos"},
    {"Fix: Silent Lines", "Correctif : répliques muettes", "Fix: stumme Sätze", "Arreglo: frases mudas", "Fix: battute mute"},
    {"Close the Game", "Fermer le jeu", "Spiel schließen", "Cerrar el juego", "Chiudi il gioco"},
    {"Yes", "Oui", "Ja", "Sí", "Sì"},
    {"Yes (Cross)", "Oui (Croix)", "Ja (Kreuz)", "Sí (Equis)", "Sì (Croce)"},
    {"No", "Non", "Nein", "No", "No"},
    {"Device", "Périphérique", "Eingabegerät", "Dispositivo", "Dispositivo"},
    {"Gamepad", "Manette", "Gamepad", "Mando", "Gamepad"},
    {"Keyboard / Mouse", "Clavier / Souris", "Tastatur / Maus", "Teclado / Ratón", "Tastiera / Mouse"},
    {"Invert Look", "Inverser la vue", "Blick umkehren", "Invertir vista", "Inverti visuale"},
    {"Mouse Look", "Vue à la souris", "Mausblick", "Vista con ratón", "Visuale con mouse"},
    {"Mouse Mode", "Mode souris", "Mausmodus", "Modo del ratón", "Modalità mouse"},
    {"Mouse in Menus", "Souris dans les menus", "Maus in Menüs", "Ratón en menús", "Mouse nei menu"},
    {"Direct", "Direct", "Direkt", "Directo", "Diretto"},
    {"Mouse Sensitivity", "Sensibilité souris", "Mausempfindlichkeit", "Sensibilidad", "Sensibilità mouse"},
    {"Aim Sensitivity", "Sensibilité de visée", "Zielempfindlichkeit", "Sensibilidad al apuntar", "Sensibilità mira"},
    {"Key Movement", "Touches de mouvement", "Bewegungstasten", "Teclas de movimiento", "Tasti movimento"},
    {"Key Camera", "Touches de caméra", "Kameratasten", "Teclas de cámara", "Tasti telecamera"},
    {"Reset to Defaults", "Réinitialiser", "Zurücksetzen", "Restablecer", "Ripristina"},
    {"Left Stick", "Stick gauche", "Linker Stick", "Stick izquierdo", "Levetta sinistra"},
    {"Right Stick", "Stick droit", "Rechter Stick", "Stick derecho", "Levetta destra"},
    {"Next Weapon", "Arme suivante", "Nächste Waffe", "Arma siguiente", "Arma successiva"},
    {"Previous Weapon", "Arme précédente", "Vorige Waffe", "Arma anterior", "Arma precedente"},
    {"Lock-On (L2 + R2)", "Verrouillage (L2 + R2)", "Zielerfassung (L2 + R2)", "Fijar blanco (L2 + R2)", "Aggancio (L2 + R2)"},
    {"Cross", "Croix", "Kreuz", "Equis", "Croce"},
    {"Circle", "Rond", "Kreis", "Círculo", "Cerchio"},
    {"Square", "Carré", "Quadrat", "Cuadrado", "Quadrato"},
    {"Triangle", "Triangle", "Dreieck", "Triángulo", "Triangolo"},
    {"D-pad", "Croix directionnelle", "Steuerkreuz", "Cruceta", "Tasti direzionali"},
    {"Off", "Non", "Aus", "No", "No"},
    {"On", "Oui", "An", "Sí", "Sì"},
    {"Low", "Bas", "Niedrig", "Bajo", "Basso"},
    {"Medium", "Moyen", "Mittel", "Medio", "Medio"},
    {"High", "Haut", "Hoch", "Alto", "Alto"},
    {"Maximum", "Maximum", "Maximum", "Máximo", "Massimo"},
    {"Custom", "Personnel", "Eigene", "Personalizado", "Personale"},
    {"Window", "Fenêtre", "Fenster", "Ventana", "Finestra"},
    {"Fullscreen", "Plein écran", "Vollbild", "Pantalla completa", "Schermo intero"},
    {"Automatic", "Automatique", "Automatisch", "Automático", "Automatico"},
    {"Fit Screen", "Adapter", "Anpassen", "Ajustar", "Adatta"},
    {"Fill Screen", "Remplir", "Ausfüllen", "Rellenar", "Riempi"},
    {"Black Bars", "Bandes noires", "Schwarze Balken", "Barras negras", "Bande nere"},
    {"Stretch", "Étirer", "Strecken", "Estirar", "Estendi"},
    {"Unlimited", "Sans limite", "Unbegrenzt", "Sin límite", "Illimitato"},
    {"Enhanced", "Amélioré", "Erweitert", "Mejorado", "Migliorata"},
    {"Full", "Complet", "Voll", "Completo", "Completo"},
    {"Classic", "Classique", "Klassisch", "Clásico", "Classico"},
    {"Native", "Natif", "Nativ", "Nativo", "Nativo"},
    {"Always", "Toujours", "Immer", "Siempre", "Sempre"},
    {"Fast", "Rapide", "Schnell", "Rápido", "Rapido"},
    {"Same as Text", "Comme le texte", "Wie Text", "Igual que el texto", "Come i testi"},
    {"English", "Anglais", "Englisch", "Inglés", "Inglese"},
    {"French", "Français", "Französisch", "Francés", "Francese"},
    {"German", "Allemand", "Deutsch", "Alemán", "Tedesco"},
    {"Spanish", "Espagnol", "Spanisch", "Español", "Spagnolo"},
    {"Italian", "Italien", "Italienisch", "Italiano", "Italiano"},
    {"Japanese", "Japonais", "Japanisch", "Japonés", "Giapponese"},
    {"Press a button", "Appuie sur une touche", "Taste drücken", "Pulsa un botón", "Premi un tasto"},
    {"Press a key", "Appuie sur une touche", "Taste drücken", "Pulsa una tecla", "Premi un tasto"},
    {"Move a stick or the D-pad", "Bouge le stick ou la croix", "Stick oder Steuerkreuz", "Stick o cruceta", "Levetta o tasti direzionali"},
    {"Defaults restored", "Réglages rétablis", "Zurückgesetzt", "Restablecido", "Valori ripristinati"},
    {"Not changed", "Aucun changement", "Unverändert", "Sin cambios", "Nessuna modifica"},
    {"Original", "D'origine", "Original", "Original", "Originale"},
    {"Left Click", "Clic gauche", "Linksklick", "Clic izquierdo", "Clic sinistro"},
    {"Right Click", "Clic droit", "Rechtsklick", "Clic derecho", "Clic destro"},
    {"Middle Click", "Clic central", "Mittelklick", "Clic central", "Clic centrale"},
    {"Arrow Keys", "Flèches", "Pfeiltasten", "Flechas", "Frecce"},
    {"Enter", "Entrée", "Eingabe", "Intro", "Invio"},
    {"Space", "Espace", "Leertaste", "Espacio", "Spazio"},
    {"Default", "Par défaut", "Standard", "Por defecto", "Predefinito"},
    {"Swapped with ", "Échange avec ", "Getauscht mit ", "Cambio con ", "Scambio con "},
    {" (not connected)", " (déconnectée)", " (getrennt)", " (desconectado)", " (scollegato)"},
    {"Up", "Haut", "Oben", "Arriba", "Su"},
    {"Down", "Bas", "Unten", "Abajo", "Giù"},
    {"Left", "Gauche", "Links", "Izquierda", "Sinistra"},
    {"Right", "Droite", "Rechts", "Derecha", "Destra"},
    {"Press ", "Appuie sur ", "Drücke ", "Pulsa ", "Premi "},
    {" or move the mouse", " ou bouge la souris", " oder Maus bewegen", " o mueve el ratón", " o muovi il mouse"},
};

// First six match GraphicsMenu::attach order.
enum HintId { Assign = 6, Adjust, NextLoad, Restart, Detect, Reset, ChooseDevice, Enhance, Strength };
constexpr Words hints[] = {
    {"Screen, image size and frame rate.", "Écran, taille et fréquence d'image.", "Bildschirm, Bildgröße und Bildrate.", "Pantalla, tamaño y FPS.", "Schermo, dimensioni e frequenza."},
    {"Choose original or enhanced graphics.", "Graphismes d'origine ou améliorés.", "Originale oder erweiterte Grafik.", "Gráficos originales o mejorados.", "Grafica originale o migliorata."},
    {"Controller, style, buttons and mouse.", "Manette, style, touches et souris.", "Controller, Stil, Tasten und Maus.", "Mando, estilo, botones y ratón.", "Controller, stile, tasti e mouse."},
    {"Adjust sound, languages and subtitles.", "Règle le son, les langues et les sous-titres.", "Ton, Sprache und Untertitel einstellen.", "Ajusta sonido, idiomas y subtítulos.", "Regola audio, lingue e sottotitoli."},
    {"Scenes, quick select and game speed.", "Scènes, sélection rapide et vitesse.", "Videos, Schnellwahl und Spieltempo.", "Escenas, selección rápida y velocidad.", "Filmati, scelta rapida e velocità."},
    {"Unsaved progress will be lost.", "Progression non sauvegardée perdue.", "Ungespeicherte Daten gehen verloren.", "Perderás el progreso sin guardar.", "Perderai i progressi non salvati."},
    {"Cross to assign a new input.", "Croix pour changer de touche.", "Kreuz für neue Belegung.", "Equis para cambiar la asignación.", "Croce per assegnare un nuovo tasto."},
    {"Left / right to change the value.", "Gauche / droite pour modifier.", "Mit Links / Rechts ändern.", "Izquierda / derecha para cambiar.", "Sinistra / destra cambia il valore."},
    {"Text changes at the next load.", "Texte au prochain chargement.", "Text beim nächsten Laden.", "Texto en la próxima carga.", "Testi dal prossimo caricamento."},
    {"Changes apply on restart.", "Au prochain démarrage.", "Wirksam nach dem Neustart.", "Se aplica al reiniciar.", "Si applica al riavvio."},
    {"Cross to detect a controller.", "Croix pour détecter la manette.", "Kreuz zur Controllerwahl.", "Equis para detectar el mando.", "Croce per rilevare il controller."},
    {"Press Cross twice to reset this device.", "Deux fois Croix pour réinitialiser.", "Zweimal Kreuz zum Zurücksetzen.", "Pulsa Equis dos veces para restablecer.", "Premi due volte Croce per ripristinare questo dispositivo."},
    {"Choose which bindings to edit.", "Choisis les commandes à modifier.", "Belegung zum Bearbeiten wählen.", "Elige los controles que vas a editar.", "Scegli i comandi da configurare."},
    {"Enable enhancements to see presets.", "Active les effets pour voir les profils.", "Erweitert zeigt die Profile an.", "Activa las mejoras para ver perfiles.", "Attiva le migliorie per i profili."},
    {"Left / right for vibration strength.", "Gauche / droite règle les vibrations.", "Links / Rechts für Vibrationsstärke.", "Izquierda / derecha ajusta vibración.", "Sinistra / destra regola la vibrazione."},
};

struct Hint { const char* key; Words text; };
constexpr Hint details[] = {
    {"HD Fonts", {"Use scalable text in menus, HUD and subtitles.", "Texte net dans les menus, le HUD et les sous-titres.", "Skalierbare Schrift in Menüs, HUD und Untertiteln.", "Texto escalable en menús, HUD y subtítulos.", "Testo scalabile nei menu, nell'HUD e nei sottotitoli."}},
    {"HD Icons", {"Use detailed PlayStation button icons.", "Afficher les touches PlayStation en HD.", "PlayStation-Tastensymbole in HD anzeigen.", "Mostrar los botones de PlayStation en HD.", "Mostra i tasti PlayStation in alta definizione."}},
    {"HD Menus", {"Switch between full-screen and classic menus.", "Menus plein écran ou classiques.", "Vollbildmenüs oder klassische Menüs.", "Menús a pantalla completa o clásicos.", "Passa dai menu a schermo intero a quelli classici."}},
    {"Style", {"Use L1 and R1 to switch control styles.", "L1 et R1 changent le style de jeu.", "Mit L1 und R1 den Steuerungsstil wechseln.", "Cambia de estilo con L1 y R1.", "Usa L1 e R1 per cambiare stile di controllo."}},
    {"Buttons", {"Assign keys, mouse and gamepad buttons.", "Associe les touches et les boutons.", "Tasten und Gamepad neu belegen.", "Asigna teclas y botones.", "Assegna i tasti di tastiera, mouse e controller."}},
    {"Mouse", {"Adjust aim and movement sensitivity.", "Règle la sensibilité et la visée.", "Empfindlichkeit und Zielverhalten einstellen.", "Ajusta la sensibilidad y la puntería.", "Regola la sensibilità di mira e movimento."}},
    {"Feedback", {"Set controller feedback.", "Règle les vibrations.", "Controller-Vibration einstellen.", "Ajusta la vibración del mando.", "Regola la vibrazione del controller."}},
    {"Display", {"Window or full screen.", "Fenêtre ou plein écran.", "Fenster oder Vollbild.", "Ventana o pantalla completa.", "Finestra o schermo intero."}},
    {"Monitor", {"Choose a screen for the game.", "Choisis un écran pour le jeu.", "Bildschirm für das Spiel wählen.", "Elige la pantalla de juego.", "Scegli lo schermo di gioco."}},
    {"Window Size", {"Set the size in windowed mode.", "Taille en mode fenêtre.", "Größe im Fenstermodus.", "Tamaño en modo ventana.", "Dimensioni in modalità finestra."}},
    {"V-Sync", {"Sync frames to the display.", "Synchronise les images avec l'écran.", "Bilder mit dem Monitor abgleichen.", "Sincroniza imagen y pantalla.", "Sincronizza immagini e schermo."}},
    {"Frame Rate Cap", {"Limit frames per second.", "Limite les images par seconde.", "Bilder pro Sekunde begrenzen.", "Limita las imágenes por segundo.", "Limita i fotogrammi al secondo."}},
    {"Render Resolution", {"Adjust the 3D image resolution.", "Résolution de l'image 3D.", "Auflösung der 3D-Grafik.", "Resolución de la imagen 3D.", "Risoluzione della scena 3D."}},
    {"Aspect Ratio", {"Set the width of the game view.", "Largeur de la vue du jeu.", "Breite der Spielansicht.", "Ancho de la vista del juego.", "Larghezza della visuale di gioco."}},
    {"Fit to Screen", {"Stretch the image or keep its shape.", "Étirer ou garder les proportions.", "Strecken oder Format erhalten.", "Estirar o mantener la proporción.", "Estendi o mantieni le proporzioni."}},
    {"Field of View", {"Adjust how much you can see.", "Règle le champ de vision.", "Größe des Sichtfelds.", "Ajusta el campo de visión.", "Regola il campo visivo."}},
    {"Anti-aliasing", {"Smooth jagged edges.", "Lisse les contours.", "Glättet gezackte Kanten.", "Suaviza los bordes.", "Smussa i bordi frastagliati."}},
    {"HUD", {"Set the width of the HUD.", "Largeur de l'interface.", "Breite der Anzeigen.", "Ancho de la interfaz.", "Larghezza degli indicatori."}},
    {"Texture Detail", {"Choose texture quality.", "Qualité des textures.", "Qualität der Texturen.", "Calidad de las texturas.", "Qualità delle texture."}},
    {"World Renderer", {"Choose how the levels are drawn.", "Choisit le rendu des niveaux.", "Wie die Level gezeichnet werden.", "Cómo se dibujan los niveles.", "Come vengono disegnati i livelli."}},
    {"Level of Detail", {"Adjust distant detail.", "Détails au loin.", "Details in der Ferne.", "Detalle a distancia.", "Dettagli in lontananza."}},
    {"Game Speed", {"Adjust simulation speed.", "Vitesse de simulation.", "Geschwindigkeit des Spiels.", "Velocidad de simulación.", "Velocità della simulazione."}},
    {"Preset", {"Choose a graphics profile.", "Choisis un profil graphique.", "Grafikprofil wählen.", "Elige un perfil gráfico.", "Scegli un profilo grafico."}},
    {"Ambient Occlusion", {"Add shading in corners.", "Ombres dans les angles.", "Schatten in den Ecken.", "Sombras en las esquinas.", "Ombre negli angoli."}},
    {"AO Intensity", {"Adjust the strength of the shadows.", "Intensité des ombres.", "Stärke der Schatten.", "Intensidad de las sombras.", "Intensità delle ombre."}},
    {"Audio Mix", {"PS2 mix, or one without clipping.", "Mixage PS2, ou sans saturation.", "PS2-Mischung oder ohne Übersteuern.", "Mezcla de PS2 o sin saturación.", "Mix PS2, oppure senza distorsioni."}},
    {"Speakers", {"Choose stereo or surround output.", "Sortie stéréo ou surround.", "Stereo- oder Surround-Ausgabe.", "Salida estéreo o envolvente.", "Uscita stereo o surround."}},
    {"Dynamic Shadows", {"Cast shadows from the sun.", "Ombres portées du soleil.", "Schatten durch die Sonne.", "Sombras que proyecta el sol.", "Ombre create dal sole."}},
    {"Surface Detail", {"Show marked materials on surfaces.", "Afficher les matériaux indiqués.", "Markierte Materialien anzeigen.", "Mostrar materiales marcados.", "Mostra i materiali indicati."}},
    {"Placed Lights", {"Show added lights and glowing textures.", "Lumières et textures lumineuses.", "Zusatzlichter und Leuchtflächen.", "Luces y texturas luminosas.", "Luci aggiunte e texture luminose."}},
    {"Sun Rays", {"Show rays of light around the sun.", "Rayons autour du soleil.", "Lichtstrahlen um die Sonne.", "Rayos de luz alrededor del sol.", "Raggi di luce attorno al sole."}},
    {"Voice", {"Choose the dialogue language.", "Langue des dialogues.", "Sprache der Dialoge.", "Idioma de los diálogos.", "Lingua dei dialoghi."}},
    {"Corrected Texts", {"Use the European disc's corrections.", "Corrections du disque européen.", "Korrekturen der europäischen Disc.", "Correcciones del disco europeo.", "Correzioni del disco europeo."}},
    {"Skip Cutscenes", {"Choose when scenes can be skipped.", "Quand passer les scènes.", "Wann Videos übersprungen werden.", "Cuándo omitir escenas.", "Quando puoi saltare i filmati."}},
    {"Intro Movies", {"Play or skip the movies before the title.", "Lire ou passer les vidéos avant le titre.", "Filme vor dem Titel zeigen oder überspringen.", "Ver o saltar los vídeos antes del título.", "Guarda o salta i filmati prima del titolo."}},
    {"Fades", {"Adjust the speed of transitions.", "Vitesse des transitions.", "Tempo der Blenden.", "Velocidad de transición.", "Velocità delle transizioni."}},
    {"Buy All Ammo", {"Refill all ammo at the vendor.", "Plein de munitions au vendeur.", "Alle Munition beim Händler kaufen.", "Recarga todo en la tienda.", "Ricarica tutto dal venditore."}},
    {"Quick Select Rings", {"Choose one or three rings.", "Une ou trois roues.", "Ein oder drei Ringe.", "Uno o tres anillos.", "Uno o tre anelli."}},
    {"Tap Triangle", {"A short press takes one of the last 2 or 3 items.", "Un appui court prend un des 2 ou 3 derniers objets.", "Kurz drücken: eines der letzten 2 oder 3 Objekte.", "Un toque toma uno de los 2 o 3 últimos objetos.", "Un tocco prende uno degli ultimi 2 o 3 oggetti."}},
    {"Fireboots", {"Fire leaves a trail. Close a circle.", "Tirer trace le feu. Fermez le cercle.", "Feuern zieht eine Spur. Kreis schließen.", "Dispara y cierra un círculo de fuego.", "Spara per la scia e chiudi un cerchio."}},
    {"LaserMines", {"An unfinished weapon, in the quick select.", "Une arme inachevée, dans la sélection rapide.", "Eine unfertige Waffe in der Schnellwahl.", "Un arma inacabada en la selección rápida.", "Un'arma mai finita, nella scelta rapida."}},
    {"Pause on Focus Loss", {"Hold the game while its window is not in use.", "Jeu en pause si la fenêtre est inactive.", "Hält das Spiel an, wenn das Fenster inaktiv ist.", "Detiene el juego si la ventana no está activa.", "Ferma il gioco se la finestra non è attiva."}},
    {"Fix: Museum Exit", {"Back to the planet you came from, not to Boldan.", "Retour à la planète de départ, pas à Boldan.", "Zurück zum Ausgangsplaneten statt nach Boldan.", "Vuelve al planeta de origen, no a Boldan.", "Torna al pianeta di partenza, non a Boldan."}},
    {"Fix: Sinking Objects", {"Floating things no longer sink over time.", "Ils ne descendent plus avec le temps.", "Schwebendes sinkt nicht mehr mit der Zeit.", "Ya no descienden con el tiempo.", "Non scendono più col passare del tempo."}},
    {"Fix: Outfit Message", {"Shown once, not with every skill point.", "Une seule fois, pas à chaque point.", "Nur einmal, nicht bei jedem Punkt.", "Una sola vez, no con cada punto.", "Una volta sola, non a ogni punto abilità."}},
    {"Fix: Camera Shots", {"Ratchet stays still during a camera shot.", "Ratchet reste immobile pendant le plan.", "Ratchet bleibt dabei stehen.", "Ratchet se queda quieto en los planos.", "Ratchet resta fermo durante la ripresa."}},
    {"Fix: Aranos Wrench", {"Challenge Mode: Aranos gives the last wrench.", "Mode Défi : Aranos donne la dernière clé.", "Challenge: Aranos gibt den letzten Schlüssel.", "Modo Desafío: Aranos da la última llave.", "Modalità Sfida: Aranos dà l'ultima chiave."}},
    {"Fix: Silent Lines", {"A few lines that were silent are heard.", "Quelques répliques muettes sont rétablies.", "Einige stumme Sätze sind zu hören.", "Se oyen algunas frases que faltaban.", "Si sentono alcune battute che mancavano."}},
    {"Invert Look", {"Reverse vertical input.", "Inverse la vue verticale.", "Vertikale Eingabe umkehren.", "Invierte el eje vertical.", "Inverti il movimento verticale."}},
    {"Mouse Look", {"Move the camera with the mouse.", "Caméra à la souris.", "Kamera mit der Maus bewegen.", "Mueve la cámara con el ratón.", "Muovi la telecamera con il mouse."}},
    {"Mouse Mode", {"Direct motion or stick emulation.", "Mouvement direct ou stick.", "Direkt oder Stick simulieren.", "Directo o emulación de stick.", "Movimento diretto o levetta."}},
    {"Mouse Sensitivity", {"Adjust the mouse speed.", "Vitesse de la souris.", "Tempo der Maus.", "Velocidad del ratón.", "Velocità del mouse."}},
    {"Aim Sensitivity", {"Speed of the Direct mouse while aiming in Modern.", "Vitesse de la souris en visée (style Moderne).", "Maustempo beim Zielen im modernen Stil.", "Velocidad del ratón al apuntar (Moderno).", "Velocità del mouse durante la mira (Moderna)."}},
    {"Mouse in Menus", {"Use the mouse in the menus.", "Utilise la souris dans les menus.", "Menüs mit der Maus bedienen.", "Usa el ratón en los menús.", "Usa il mouse nei menu."}},
    {"Key Movement", {"Movement speed with keys.", "Vitesse de marche au clavier.", "Tempo mit Bewegungstasten.", "Velocidad con las teclas.", "Velocità di movimento con i tasti."}},
    {"Key Camera", {"Camera speed with keys.", "Vitesse de caméra au clavier.", "Tempo mit Kameratasten.", "Velocidad de cámara con teclas.", "Velocità telecamera con i tasti."}},
};

std::string tr(const std::string& s) {
    if (s == "PC Controls") return tr("Controls");
    if (s == "Language") return tr("Audio and Language");
    if (s == "Advanced") return tr("Gameplay");
    for (auto& row : labels)
        if (row[0] == s) return row[language()];
    if (s.starts_with("Swapped with ")) return tr("Swapped with ") + tr(s.substr(13));
    if (s.ends_with(" (not connected)")) return s.substr(0, s.size() - 16) + tr(" (not connected)");
    if (s.starts_with("Press ")) {
        const auto end = s.find(" or move the mouse");
        return tr("Press ") + tr(s.substr(6, end - 6)) + (end == std::string::npos ? "" : tr(" or move the mouse"));
    }
    // a binding's inputs ("Left Click, E"): each its own word
    if (const auto comma = s.find(", "); comma != std::string::npos) return tr(s.substr(0, comma)) + ", " + tr(s.substr(comma + 2));
    return s;
}

std::string section_name(Section section) {
    constexpr const char* names[] = {"Controller", "Style", "Camera", "Buttons", "Mouse", "Feedback"};
    return names[static_cast<int>(section)];
}

const char* page_help(int p) { return hints[p][language()]; }

void localize(PauseRow& line) {
    if (!line.help.empty()) return; // Engine style rows already use the selected language.
    const std::string& key = line.name;
    int hint = Adjust;
    if (!line.source) hint = Detect;
    else if (key == "Device") hint = ChooseDevice;
    else if (key == "Reset to Defaults") hint = Reset;
    else if (key == "Controller") hint = Detect;
    else if (key == "Vibration") hint = Strength;
    else if (key == "Graphics") hint = line.value == "Original" ? Enhance : 1;
    else if (key == "Close the Game") hint = 5;
    else if (key.starts_with("Text ") || key == "Text") hint = NextLoad;
    else if (key.starts_with("GPU") || key.starts_with("Video Driver")) hint = Restart;
    else if (line.source->section && !key.starts_with("Mouse") && !key.starts_with("Key") && key != "Invert Look") hint = Assign;
    line.help = page_help(hint);
    for (auto& detail : details)
        if (key == detail.key) line.help = detail.text[language()];
    if (key == "Vibration") {
        if (line.value == "Low") line.value = "Weak";
        if (line.value == "High") line.value = "Strong";
        line.name = tr("Rumble strength");
    } else line.name = tr(key);
    line.value = tr(line.value);
    if (!line.note.empty()) line.help = tr(line.note);
    if (!line.source && line.index == int(Section::Camera)) line.help = tr("Axes and rotation speed");
    if (!line.source && line.index == 0) line.help = tr("Pick a controller.");
}

}  // namespace
}  // namespace rac2::rc
