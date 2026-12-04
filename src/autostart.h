#pragma once
// Mit dem System starten (1.19): Eintrag beim Anmelden (Windows: Run-Schlüssel, Linux: ~/.config/autostart,
// macOS: LaunchAgent), Start unsichtbar mit --hidden, Symbol im Infobereich. Solange die Einstellung an ist,
// gibt ein neuer Start (Doppelklick auf ein Video) seine Datei an das schon geladene Vidline weiter und endet sofort.
// Ist sie aus, bleibt alles wie vorher (jeder Start ein eigenes Fenster).
// Tests: VIDLINE_AUTOSTART_HOME=<ordner> -> Eintrag nur dort als .desktop-Datei, kein echtes Symbol in der Taskleiste.
#include <QObject>
#include <QStringList>
#include <functional>

class QLocalServer;
class QMenu;
class QSystemTrayIcon;
class QWidget;

namespace autostart {
bool isOn();                                // Einstellung „Mit dem System starten“
void setOn(bool on);                        // Einstellung + Eintrag beim Anmelden + Hintergrund
bool entryExists();
QString entryText();                        // Inhalt des Eintrags (nur im Testordner lesbar)
void ensureEntry();                         // Einstellung an, Eintrag fehlt (z. B. Programm verschoben): neu setzen
bool hiddenStart(const QStringList& args);  // gestartet mit --hidden
QString serverName();
// Läuft schon ein Vidline im Hintergrund? Dann bekommt es die Dateien (bzw. bleibt bei quiet still) – true = erledigt.
bool forwardToRunning(const QStringList& files, bool quiet);
}

// Hält Vidline im Hintergrund: Symbol im Infobereich, nimmt Dateien von neuen Starts an
class Background : public QObject {
    Q_OBJECT
public:
    Background(QWidget* window, std::function<void(const QString&)> open, bool hiddenStart);
    static Background* instance();
    void update();                     // nach Änderung der Einstellung
    void reveal();                     // Fenster nach vorn holen
    void quit();                       // wirklich beenden
    bool closeHides() const;           // Schließen nur verstecken?
    bool listening() const;
    bool hasTray() const { return tray_ != nullptr; }
    QStringList trayActions() const;
    bool revealed = false;             // für Tests

private:
    QWidget* win_;
    std::function<void(const QString&)> open_;
    QLocalServer* server_ = nullptr;
    QSystemTrayIcon* tray_ = nullptr;
    QMenu* menu_ = nullptr;
    bool quitting_ = false;
    bool hiddenNow_ = false;
};
