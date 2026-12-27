# binswer

[English](README.md)

**Experimentell.** binswer ist ein schlanker Browser mit GTK und WebKitGTK für CachyOS.

## Windows

Der experimentelle Windows-11-x64-Build verwendet WebView2. Die [Windows-Anleitung](windows/README.md) beschreibt den Start und den Build. Unter CachyOS verwendet binswer GTK und WebKitGTK.

## Installation auf CachyOS

Installiere bei Bedarf die Build-Abhängigkeiten.

```sh
sudo pacman -S --needed base-devel gtk4 webkitgtk-6.0 glib2
sh ./install.sh
```

GTK ab 4.22 wird benötigt. Führe das Skript als normaler Benutzer aus. Es installiert das Programm unter `~/.local/bin` und trägt **binswer** mit Enten-Icon ins App-Menü ein. Über `BINSWER_BIN_DIR` kannst du ein anderes absolutes Programmverzeichnis wählen. Menüeintrag und Icon folgen dem XDG-Datenverzeichnis.

Du kannst binswer auch direkt im Projektordner bauen und starten.

```sh
sh ./install.sh --build-only
./build/binswer
```

## Funktionen

- Dunkle Startseite mit B2k-Logo und DuckDuckGo-Suchfeld. Die Adressleiste nimmt auch Suchbegriffe an.
- Verschiebbare Tabs. Strg+T öffnet einen Tab, Strg+W schließt ihn, Strg+Tab wechselt zum nächsten, Strg+Umschalt+T holt ihn zurück und Strg+L fokussiert die Adressleiste.
- Inaktive Tabs werden nach etwa drei Minuten entladen und beim Auswählen neu geladen. Tabs mit laufendem Audio oder Zugriff auf Kamera oder Mikrofon bleiben geladen.
- Abschaltbarer Werbe- und Trackerblocker. Lade die offene Seite neu, um eine Änderung anzuwenden.
- Englisch ist voreingestellt. **Deutsch** lässt sich in der Werkzeugleiste direkt auswählen. Die Auswahl wird lokal gespeichert.
- WebKitGTK-Sandbox, Zertifikatsprüfung und Rückfrage vor Kamera- oder Mikrofonzugriff. Browserdaten sind flüchtig. binswer sendet keine Telemetrie.

## Messwerte

| Geladene Tabs | Startzeit | RAM (PSS) | CPU im Leerlauf |
| ---: | ---: | ---: | ---: |
| 1 | 396,2 ms | 290,1 MiB | 0,029 % |
| 5 | 647,5 ms | 565,7 MiB | 0,033 % |

Gemessen auf CachyOS mit GTK 4.24.2 und WebKitGTK 2.54.6 in einer getrennten KWin-Sitzung mit OpenGL. Der Test lud lokale HTML-Seiten. Die Startzeit reicht vom Prozessstart bis zum vollständigen Laden aller Tabs. Startzeit und anteiliger Arbeitsspeicher (PSS) sind Mediane aus drei Läufen. Nach fünf Sekunden Wartezeit wurde die CPU im Leerlauf 60 Sekunden lang gemessen. Die Prozentangabe bezieht sich auf einen logischen CPU-Kern. Für den isolierten Benchmark war die Desktop-Barrierefreiheitsbrücke deaktiviert.

## Bekannte Einschränkungen

- Der Blocker verwendet eine kleine eingebaute Liste von Drittanbieter-Domains. Werbung von der besuchten Website selbst und leere Werbeflächen können sichtbar bleiben.
- Entladene Tabs öffnen ihre Seite erneut. Ungesendete Formulardaten und anderer Seitenzustand können dabei verloren gehen.
- Anmeldecookies und Tabs gelten für die laufende Sitzung. Die Spracheinstellung bleibt nach einem Neustart erhalten.
- Die Kamera- und Mikrofonabfragen wurden mit simulierten Geräten getestet. Echte Geräte und Medien-Codecs hängen vom lokalen System ab.

## Lizenz

[MIT](LICENSE), Copyright 2026 binbesser2000.
