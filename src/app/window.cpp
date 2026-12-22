#include "app/window.hpp"

#include "app/browser.hpp"
#include "sys/process.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QGuiApplication>
#include <QFileInfo>
#include <QIcon>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QWebEngineDownloadRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>

#include <cstdlib>
#include <filesystem>
#include <optional>

namespace cpcoach {

namespace {

using namespace std::chrono_literals;

QString text(const char* utf8) { return QString::fromUtf8(utf8); }

// The page's own status line ("say"), when the page has one.
void say(QWebEnginePage& page, const QString& message, bool error = false) {
    const QString literal = QString::fromStdString(dumps(Json(message.toStdString())));
    page.runJavaScript(QStringLiteral("if (typeof window.say === 'function') window.say(%1, %2);").arg(literal, error ? "true" : "false"));
}

// Links that ask for a new window (problem statements, documentation) open in the user's browser.
class Page : public QWebEnginePage {
public:
    using QWebEnginePage::QWebEnginePage;

protected:
    QWebEnginePage* createWindow(WebWindowType) override {
        auto* popup = new QWebEnginePage(profile(), this);
        connect(popup, &QWebEnginePage::urlChanged, popup, [popup](const QUrl& url) {
            QDesktopServices::openUrl(url);
            popup->deleteLater();
        });
        return popup;
    }
};

class Window : public QMainWindow {
public:
    Window(const MonitorClient& monitor, QWebEngineProfile& profile, std::filesystem::path root)
        : monitor_(monitor), root_(std::move(root)), page_(new Page(&profile, this)) {
        auto* view = new QWebEngineView(this);
        view->setPage(page_);
        setCentralWidget(view);
        setWindowTitle(text("CP Coach — CP Tools"));
        resize(1280, 900);
        connect(&profile, &QWebEngineProfile::downloadRequested, this, &Window::save_download);
        // The page changes its own icon with its theme; the window and the launcher follow it.
        connect(page_, &QWebEnginePage::iconChanged, this, &Window::read_theme);
        connect(page_, &QWebEnginePage::loadFinished, this, &Window::read_theme);
        page_->load(QUrl(QString::fromStdString(monitor.url())));
    }

    // Comes to the front for a later launch, which passed on what the desktop gave it.
    void present(const Activation& activation) {
        if (const auto token = activation.find("XDG_ACTIVATION_TOKEN"); token != activation.end() && !token->second.empty())
            qputenv("XDG_ACTIVATION_TOKEN", QByteArray::fromStdString(token->second));  // Qt's Wayland plugin reads it when activating
        setWindowState(windowState() & ~Qt::WindowMinimized);
        show();
        raise();
        activateWindow();
        if (QGuiApplication::platformName() == "xcb") {
            // Window managers may refuse focus to a window that asks for it; wmctrl asks as a pager would.
            if (const std::string wmctrl = find_program("wmctrl"); !wmctrl.empty()) {
                try {
                    run_process({wmctrl, "-ia", "0x" + QString::number(winId(), 16).toStdString()}, {}, 2s);
                } catch (const std::exception&) {
                }
            }
        }
    }

protected:
    // Closing the window does not end a session: say so, and tell the monitor.
    void closeEvent(QCloseEvent* event) override {
        try {
            const Json session = monitor_.status(4s).value("current", Json());
            const bool restricted = session.is_object() && session.value("mode", "") != "practice-ai";
            if (restricted && !confirm("Sessão restrita em curso",
                                       "Fechar a janela? A monitorização de histórico, processos e rede continua em segundo plano até a sessão "
                                       "terminar. Volta a abrir o CP Coach para consultares ou terminares a sessão."))
                return event->ignore();
            if (session.is_object()) monitor_.background(4s);
        } catch (const std::exception&) {
            if (!confirm("Monitorização indisponível", "Não foi possível confirmar a ligação ao monitor. Fechar a janela mesmo assim?")) return event->ignore();
        }
        event->accept();
    }

private:
    bool confirm(const char* title, const char* question) {
        QMessageBox box(QMessageBox::Question, text(title), text(question), QMessageBox::NoButton, this);
        const QAbstractButton* close = box.addButton(text("Fechar"), QMessageBox::AcceptRole);
        box.setDefaultButton(box.addButton(text("Cancelar"), QMessageBox::RejectRole));
        box.exec();
        return box.clickedButton() == close;
    }

    void read_theme() {
        page_->runJavaScript(QStringLiteral("document.documentElement.classList.contains('light')"), [this](const QVariant& light) {
            if (light.typeId() == QMetaType::Bool) apply_theme(light.toBool());
        });
    }

    void apply_theme(bool light) {
        if (light_ && *light_ == light) return;
        light_ = light;
        const std::filesystem::path icon = root_ / (light ? "cp-coach-light.png" : "cp-coach.png");
        if (std::error_code error; std::filesystem::exists(icon, error)) QApplication::setWindowIcon(QIcon(QString::fromStdString(icon.string())));
        // The dock and the app grid show the installed icon, not the window's. Desktops may keep
        // showing the old one until the next login.
        const std::filesystem::path icons = QDir::home().filePath(".local/share/icons/hicolor").toStdString();
        if (!sync_launcher_icon(root_, icons, light)) return;
        if (const std::string cache = find_program("gtk-update-icon-cache"); !cache.empty()) {
            try {
                run_process({cache, "-f", "-t", icons.string()}, {}, 5s);
            } catch (const std::exception&) {
            }
        }
    }

    // Exports are downloads of blob: addresses made by the page; ask where to put them.
    void save_download(QWebEngineDownloadRequest* download) {
        QString folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (folder.isEmpty() || !QDir(folder).exists()) folder = QDir::homePath();
        const QString name = QString::fromStdString(download_name(download->suggestedFileName().toStdString()));
        const QString chosen = QFileDialog::getSaveFileName(this, text("Guardar como"), QDir(folder).filePath(name));
        if (chosen.isEmpty()) {
            download->cancel();
            return say(*page_, text("Exportação cancelada."));
        }
        const QFileInfo destination(chosen);
        download->setDownloadDirectory(destination.absolutePath());
        download->setDownloadFileName(destination.fileName());
        connect(download, &QWebEngineDownloadRequest::isFinishedChanged, this, [this, download, saved = destination.fileName()] {
            if (download->state() == QWebEngineDownloadRequest::DownloadCompleted)
                say(*page_, text("Guardado: ") + saved);
            else if (download->state() == QWebEngineDownloadRequest::DownloadInterrupted)
                say(*page_, text("Erro ao exportar: ") + download->interruptReasonString(), true);
        });
        download->accept();
    }

    const MonitorClient& monitor_;
    std::filesystem::path root_;
    Page* page_;
    std::optional<bool> light_;
};

}  // namespace

bool is_display_probe(int argc, char** argv) { return argc == 2 && std::string_view(argv[1]) == kProbeArgument; }

int probe_display(int argc, char** argv) {
    const QGuiApplication application(argc, argv);
    return 0;
}

int run_window(int argc, char** argv, const MonitorClient& monitor, WindowInstance* instance, const std::filesystem::path& root) {
    // Qt ends the process when it cannot reach a display, so a copy of this program tries first
    // and the caller can fall back to a browser.
    if (run_process({"/proc/self/exe", kProbeArgument}).exit_code != 0) throw WindowUnavailable("sem ambiente gráfico");

    QCoreApplication::setApplicationName("cp-coach");  // also the window class the desktop entry names
    QGuiApplication::setDesktopFileName("cp-coach");
    QApplication application(argc, argv);
    QApplication::setWindowIcon(QIcon(QString::fromStdString((root / "cp-coach.png").string())));

    // The page keeps its data in the app folder through the monitor; this is only the web engine's own storage.
    const QString storage = QDir::home().filePath(".local/share/cp-coach/webengine");
    QDir().mkpath(storage);
    QFile::setPermissions(storage, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QWebEngineProfile profile(QStringLiteral("cp-coach"));
    profile.setPersistentStoragePath(storage);
    profile.setCachePath(storage + "/cache");
    profile.settings()->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, true);

    int result = 0;
    {
        Window window(monitor, profile, root);  // gone before the profile its page uses
        if (instance) {
            instance->on_activate([&window](const Activation& activation) {
                QMetaObject::invokeMethod(&window, [&window, activation] { window.present(activation); }, Qt::QueuedConnection);
            });
        }
        window.show();
        result = QApplication::exec();
        if (instance) instance->on_activate(nullptr);
    }
    return result;
}

}  // namespace cpcoach
