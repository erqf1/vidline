#include "autostart.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QWidget>

#include "i18n.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
Background* g_bg = nullptr;
const QString kFlag = QStringLiteral("--hidden");

QString testHome() { return qEnvironmentVariable("VIDLINE_AUTOSTART_HOME"); }
bool testMode() { return !testHome().isEmpty(); }

QString exePath() {
    const QString appImage = qEnvironmentVariable("APPIMAGE");  // Linux-AppImage: die Datei selbst, nicht der entpackte Ordner
    return QDir::toNativeSeparators(!appImage.isEmpty() ? appImage : QCoreApplication::applicationFilePath());
}

bool useDesktopFile() {
#ifdef Q_OS_LINUX
    return true;
#else
    return testMode();
#endif
}

QString desktopFile() {
    QString base = testHome();
    if (base.isEmpty()) base = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (base.isEmpty()) base = QDir::homePath() + "/.config";
    return base + "/autostart/vidline.desktop";
}

#ifdef Q_OS_WIN
const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#endif
#ifdef Q_OS_MACOS
QString plistFile() { return QDir::homePath() + "/Library/LaunchAgents/win.mert.Vidline.plist"; }
#endif

QString quoted(const QString& s) {
    if (!s.contains(' ') && !s.contains('"')) return s;
    QString x = s;
    x.replace('\\', "\\\\").replace('"', "\\\"");
    return '"' + x + '"';
}

void writeEntry(bool on) {
    if (useDesktopFile()) {
        const QString f = desktopFile();
        if (!on) {
            QFile::remove(f);
            return;
        }
        QDir().mkpath(QFileInfo(f).absolutePath());
        QFile out(f);
        if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            out.write(QString("[Desktop Entry]\nType=Application\nName=Vidline\nExec=%1 %2\nTerminal=false\nNoDisplay=true\n"
                              "X-GNOME-Autostart-enabled=true\n")
                          .arg(quoted(exePath()), kFlag)
                          .toUtf8());
        return;
    }
#ifdef Q_OS_WIN
    QSettings run(kRunKey, QSettings::NativeFormat);
    if (on) run.setValue("Vidline", QString("\"%1\" %2").arg(exePath(), kFlag));
    else run.remove("Vidline");
#elif defined(Q_OS_MACOS)
    const QString f = plistFile();
    if (!on) {
        QFile::remove(f);
        return;
    }
    QDir().mkpath(QFileInfo(f).absolutePath());
    QFile out(f);
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QString exe = exePath().toHtmlEscaped();
        out.write(QString("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                          "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                          "<plist version=\"1.0\"><dict>\n"
                          "<key>Label</key><string>win.mert.Vidline</string>\n"
                          "<key>ProgramArguments</key><array><string>%1</string><string>%2</string></array>\n"
                          "<key>RunAtLoad</key><true/>\n"
                          "</dict></plist>\n")
                      .arg(exe, kFlag)
                      .toUtf8());
    }
#else
    Q_UNUSED(on);
#endif
}
}  // namespace

namespace autostart {
bool isOn() { return QSettings().value("autostart", false).toBool(); }

bool entryExists() {
    if (useDesktopFile()) return QFile::exists(desktopFile());
#ifdef Q_OS_WIN
    return QSettings(kRunKey, QSettings::NativeFormat).contains("Vidline");
#elif defined(Q_OS_MACOS)
    return QFile::exists(plistFile());
#else
    return false;
#endif
}

QString entryText() {
    if (!useDesktopFile()) return QString();
    QFile f(desktopFile());
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

void setOn(bool on) {
    QSettings().setValue("autostart", on);
    writeEntry(on);
    if (g_bg) g_bg->update();
}

void ensureEntry() {
    if (isOn() && !entryExists()) writeEntry(true);
}

bool hiddenStart(const QStringList& args) { return args.contains(kFlag); }

QString serverName() {
    // eigener Name je Benutzer und Einstellungs-Ort: Tests (VIDLINE_SETTINGS) stören nie ein echtes Vidline
    const QByteArray h = QCryptographicHash::hash((QSettings().fileName() + '|' + QDir::homePath()).toUtf8(), QCryptographicHash::Sha1);
    return "WSoftware.Vidline." + QString::fromLatin1(h.toHex().left(16));
}

bool forwardToRunning(const QStringList& files, bool quiet) {
    QLocalSocket s;
    s.connectToServer(serverName());
    if (!s.waitForConnected(500)) return false;
    if (quiet) return true;  // beim Anmelden: läuft schon, nichts zeigen
#ifdef Q_OS_WIN
    AllowSetForegroundWindow(ASFW_ANY);  // sonst darf das laufende Vidline sein Fenster nicht nach vorn holen
#endif
    QByteArray msg;
    for (const QString& f : files) msg += QFileInfo(f).absoluteFilePath().toUtf8() + '\n';
    msg += '\n';
    s.write(msg);
    s.flush();
    if (!s.waitForReadyRead(3000)) return false;
    return s.readAll().startsWith("ok");
}
}  // namespace autostart

Background::Background(QWidget* window, std::function<void(const QString&)> open, bool hiddenStart)
    : QObject(window), win_(window), open_(std::move(open)), hiddenNow_(hiddenStart) {
    g_bg = this;
    update();
}

Background* Background::instance() { return g_bg; }

bool Background::closeHides() const { return autostart::isOn() && !quitting_; }

bool Background::listening() const { return server_ && server_->isListening(); }

QStringList Background::trayActions() const {
    QStringList out;
    if (menu_)
        for (QAction* a : menu_->actions())
            if (!a->isSeparator()) out << a->text();
    return out;
}

void Background::update() {
    const bool on = autostart::isOn() || hiddenNow_;
    if (on && !server_) {
        server_ = new QLocalServer(this);
        server_->setSocketOptions(QLocalServer::UserAccessOption);
        if (!server_->listen(autostart::serverName())) {
            QLocalServer::removeServer(autostart::serverName());  // Rest eines abgestürzten Vidline
            server_->listen(autostart::serverName());
        }
        connect(server_, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket* c = server_->nextPendingConnection()) {
                connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
                connect(c, &QLocalSocket::readyRead, c, [this, c] {
                    const QByteArray b = c->property("buf").toByteArray() + c->readAll();
                    if (b != "\n" && !b.endsWith("\n\n")) {
                        c->setProperty("buf", b);
                        return;
                    }
                    const QStringList files = QString::fromUtf8(b).split('\n', Qt::SkipEmptyParts);
                    c->write("ok\n");
                    c->flush();
                    reveal();
                    if (!files.isEmpty() && open_) open_(files.first());
                });
            }
        });
    } else if (!on && server_) {
        server_->close();
        delete server_;
        server_ = nullptr;
    }
    if (on && !tray_) {
        menu_ = new QMenu;
        menu_->addAction(T("bg_open"), this, &Background::reveal);
        menu_->addSeparator();
        menu_->addAction(T("bg_quit"), this, &Background::quit);
        tray_ = new QSystemTrayIcon(qApp->windowIcon(), this);
        tray_->setToolTip("Vidline");
        tray_->setContextMenu(menu_);
        connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
            if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) reveal();
        });
        if (!testMode()) tray_->show();  // im Test kein echtes Symbol in der Taskleiste
    } else if (!on && tray_) {
        delete tray_;
        tray_ = nullptr;
        delete menu_;
        menu_ = nullptr;
    }
}

void Background::reveal() {
    hiddenNow_ = false;
    revealed = true;
    if (win_->isMinimized()) win_->showNormal();
    win_->show();
    win_->raise();
    win_->activateWindow();
}

void Background::quit() {
    quitting_ = true;
    win_->close();
    QCoreApplication::quit();
}
