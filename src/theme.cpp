// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <cmath>

// Omarchy's default dark palette, used for any key a theme leaves out and
// when Omarchy isn't installed.
static const QHash<QString, QString> &fallbackColors() {
    static const QHash<QString, QString> colors{
        {"background", "#1a1b26"}, {"lighter_background", "#24283b"}, {"foreground", "#c0caf5"},
        {"muted", "#565f89"}, {"red", "#f7768e"}, {"green", "#9ece6a"}, {"yellow", "#e0af68"},
        {"blue", "#7aa2f7"}, {"magenta", "#bb9af7"}, {"cyan", "#7dcfff"}};
    return colors;
}

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners follow Hyprland's effective rounding, which themes and personal
    // overrides can both set, so ask hyprctl rather than reading its config.
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl
              : directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")
                  ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code != 0 || status != QProcess::NormalExit || !value.isDouble() || value.toInt(-1) < 0)
            return;
        if (value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
    });
    m_roundingPoll.setInterval(1000);
    connect(&m_roundingPoll, &QTimer::timeout, this, &Theme::refreshRounding);
    if (!m_hyprctl.isEmpty())
        m_roundingPoll.start();
    reload();
}

Theme::~Theme() {
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty() || m_roundingProcess.state() != QProcess::NotRunning)
        return;
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

QHash<QString, QString> Theme::readColors(const QString &path) {
    QHash<QString, QString> colors;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return colors;
    static const QRegularExpression line(R"re(^\s*([a-z_]+)\s*=\s*["']([^"']*)["'])re", QRegularExpression::MultilineOption);
    auto it = line.globalMatch(QString::fromUtf8(file.readAll()));
    while (it.hasNext()) {
        const auto match = it.next();
        colors.insert(match.captured(1), match.captured(2));
    }
    return colors;
}

QString Theme::readAccent(const QString &path) {
    static const QRegularExpression hex("^#[0-9a-fA-F]{6}$");
    const QString accent = readColors(path).value("accent");
    return hex.match(accent).hasMatch() ? accent : QStringLiteral("#FFD60A");
}

QColor Theme::color(const QString &key) const {
    const QColor value(m_colors.value(key));
    return value.isValid() ? value : QColor(fallbackColors().value(key));
}

QColor Theme::alpha(const QColor &color, qreal alpha) const {
    QColor result = color;
    result.setAlphaF(float(qBound(0.0, alpha, 1.0)));
    return result;
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QString Theme::accentForeground() const {
    const QColor c(m_accent);
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    const double luminance = .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    return luminance > .179 ? "black" : "white";
}

void Theme::reload() {
    refreshRounding();
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const QString colorsPath = m_directory + "/theme/colors.toml";
    const auto colors = readColors(colorsPath);
    const QString accent = readAccent(colorsPath);
    const bool light = colors.value("mode") == "light";

    // The background symlink points at the current wallpaper; videos and
    // missing files leave the glass over a gradient instead.
    QString wallpaper;
    const QFileInfo background(m_directory + "/background");
    const QString target = background.canonicalFilePath();
    static const QStringList images{"jpg", "jpeg", "png", "webp", "bmp", "gif"};
    if (!target.isEmpty() && images.contains(QFileInfo(target).suffix().toLower()))
        wallpaper = QUrl::fromLocalFile(target).toString();

    if (accent != m_accent || colors != m_colors || light != m_light || wallpaper != m_wallpaper) {
        m_accent = accent;
        m_colors = colors;
        m_light = light;
        m_wallpaper = wallpaper;
        emit changed();
    }
}
