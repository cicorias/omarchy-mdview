#include "diagrams.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInterceptor>

namespace {

// Device pixels per diagram pixel: sharp on a HiDPI screen and when zoomed in.
constexpr qreal drawScale = 3.0;
// Drawn diagrams kept; a long session of edits would otherwise keep them all.
constexpr int keptDiagrams = 256;
// How long the page gets to start before diagrams are given up on.
constexpr int startTimeoutMs = 30000;

// The page may load only its own files and the images it makes: a diagram in
// a Markdown file can't reach the network or the disk.
class Offline : public QWebEngineUrlRequestInterceptor {
public:
    using QWebEngineUrlRequestInterceptor::QWebEngineUrlRequestInterceptor;
    void interceptRequest(QWebEngineUrlRequestInfo &info) override {
        const QString scheme = info.requestUrl().scheme();
        if (scheme != QLatin1String("qrc") && scheme != QLatin1String("data"))
            info.block(true);
    }
};

QString hex(const QColor &color) {
    return color.name(QColor::HexRgb);
}

QColor mix(const QColor &a, const QColor &b, qreal amount) {
    return QColor::fromRgbF(a.redF() * amount + b.redF() * (1 - amount), a.greenF() * amount + b.greenF() * (1 - amount),
                            a.blueF() * amount + b.blueF() * (1 - amount));
}

// Mermaid's configuration for this look: its "base" theme, which derives
// every color it needs from a few, given the theme's.
QString config(const Diagrams::Look &look) {
    const bool dark = look.background.lightnessF() < 0.5;
    const QColor secondary = mix(look.accent, look.background, 0.22);
    const QJsonObject variables{
        {"darkMode", dark},
        {"background", hex(look.background)},
        {"fontFamily", look.fontFamily.isEmpty() ? QStringLiteral("sans-serif") : look.fontFamily + ", sans-serif"},
        {"fontSize", "16px"},
        {"primaryColor", hex(look.surface)},
        {"primaryTextColor", hex(look.foreground)},
        {"primaryBorderColor", hex(look.border)},
        {"secondaryColor", hex(secondary)},
        {"secondaryTextColor", hex(look.foreground)},
        {"secondaryBorderColor", hex(look.border)},
        {"tertiaryColor", hex(mix(look.foreground, look.background, 0.04))},
        {"tertiaryTextColor", hex(look.foreground)},
        {"tertiaryBorderColor", hex(look.border)},
        {"lineColor", hex(look.muted)},
        {"textColor", hex(look.foreground)},
        {"mainBkg", hex(look.surface)},
        {"nodeBorder", hex(look.border)},
        {"clusterBkg", hex(mix(look.foreground, look.background, 0.04))},
        {"clusterBorder", hex(look.border)},
        {"titleColor", hex(look.foreground)},
        {"edgeLabelBackground", hex(look.background)},
        {"noteBkgColor", hex(secondary)},
        {"noteTextColor", hex(look.foreground)},
        {"noteBorderColor", hex(look.accent)},
        {"actorBkg", hex(look.surface)},
        {"actorBorder", hex(look.border)},
        {"actorTextColor", hex(look.foreground)},
        {"actorLineColor", hex(look.muted)},
        {"signalColor", hex(look.foreground)},
        {"signalTextColor", hex(look.foreground)},
        {"labelBoxBkgColor", hex(look.surface)},
        {"labelTextColor", hex(look.foreground)},
        {"loopTextColor", hex(look.foreground)},
        {"activationBkgColor", hex(secondary)},
        {"sequenceNumberColor", hex(look.background)},
    };
    // Labels as SVG text, not HTML: a canvas won't draw HTML inside an SVG.
    const QJsonObject plainLabels{{"htmlLabels", false}, {"useMaxWidth", false}};
    const QJsonObject config{
        {"startOnLoad", false},
        {"securityLevel", "strict"},
        {"theme", "base"},
        {"themeVariables", variables},
        {"htmlLabels", false},
        {"flowchart", plainLabels},
        {"sequence", QJsonObject{{"useMaxWidth", false}}},
        {"class", plainLabels},
        {"state", plainLabels},
        {"er", QJsonObject{{"useMaxWidth", false}}},
        {"gantt", QJsonObject{{"useMaxWidth", false}}},
        {"suppressErrorRendering", true},
    };
    return QString::fromUtf8(QJsonDocument(config).toJson(QJsonDocument::Compact));
}

} // namespace

Diagrams::Diagrams(QObject *parent) : QObject(parent) {
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(startTimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        failAll(tr("Diagrams can't be drawn: the Mermaid renderer didn't start."));
    });
}

Diagrams::~Diagrams() {
    // The page goes before the profile it was made with.
    delete m_page;
    delete m_profile;
    delete m_interceptor;
}

Markdown::Diagram Diagrams::diagram(const QString &source, const Look &look) {
    const QString settings = config(look);
    const QString key = settings + QChar(0) + source;
    if (const auto it = m_done.constFind(key); it != m_done.constEnd())
        return *it;
    if (!m_waiting.contains(key)) {
        m_waiting.insert(key);
        m_queued.append({m_nextId++, key, source, settings});
        start();
        drawQueued();
    }
    return {};
}

void Diagrams::start() {
    if (m_page)
        return;
    m_interceptor = new Offline;
    // Off the record: nothing it does is written to disk.
    m_profile = new QWebEngineProfile;
    m_profile->setUrlRequestInterceptor(m_interceptor);
    m_page = new QWebEnginePage(m_profile);
    QWebEngineSettings *settings = m_page->settings();
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
    settings->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false);
    settings->setAttribute(QWebEngineSettings::PluginsEnabled, false);
    // Text measures and colors as if the diagram were on screen.
    m_page->setBackgroundColor(Qt::transparent);

    connect(m_page, &QWebEnginePage::loadFinished, this, [this](bool ok) {
        m_timeout.stop();
        if (!ok) {
            failAll(tr("Diagrams can't be drawn: the Mermaid renderer didn't load."));
            return;
        }
        m_loaded = true;
        drawQueued();
    });
    // The page titles itself "done N" each time it finishes a diagram.
    connect(m_page, &QWebEnginePage::titleChanged, this, [this](const QString &title) {
        if (m_loaded && title.startsWith(QLatin1String("done ")))
            take();
    });
    connect(m_page, &QWebEnginePage::renderProcessTerminated, this, [this] {
        // Start over on the next diagram; the ones being drawn are lost.
        m_page->deleteLater();
        m_page = nullptr;
        m_profile->deleteLater();
        m_profile = nullptr;
        m_loaded = false;
        failAll(tr("Diagrams can't be drawn: the Mermaid renderer stopped."));
    });
    m_timeout.start();
    m_page->load(QUrl("qrc:/mermaid/draw.html"));
}

void Diagrams::drawQueued() {
    if (!m_loaded || !m_page)
        return;
    for (const Job &job : std::as_const(m_queued)) {
        m_drawing.insert(job.id, job.key);
        const QString source = QString::fromUtf8(QJsonDocument(QJsonObject{{"s", job.source}}).toJson(QJsonDocument::Compact));
        // Joined, not arg()'d: a diagram's own text may hold a %1.
        m_page->runJavaScript(QStringLiteral("draw(") + QString::number(job.id) + QStringLiteral(", ") + source
                              + QStringLiteral(".s, ") + job.config + QStringLiteral(", ")
                              + QString::number(drawScale) + QStringLiteral(")"));
    }
    m_queued.clear();
}

void Diagrams::take() {
    if (!m_page)
        return;
    m_page->runJavaScript(QStringLiteral("take()"), [this](const QVariant &value) {
        bool any = false;
        for (const QVariant &entry : value.toList()) {
            const QVariantMap result = entry.toMap();
            const QString key = m_drawing.take(result.value("id").toInt());
            if (key.isEmpty())
                continue;
            m_waiting.remove(key);
            Markdown::Diagram diagram;
            const QString png = result.value("png").toString();
            if (!png.isEmpty()) {
                diagram.image.loadFromData(QByteArray::fromBase64(png.section(',', 1).toLatin1()), "PNG");
                diagram.scale = drawScale;
            }
            diagram.error = result.value("error").toString();
            if (diagram.image.isNull() && diagram.error.isEmpty())
                diagram.error = tr("The diagram could not be drawn.");
            if (m_done.size() >= keptDiagrams)
                m_done.clear();
            m_done.insert(key, diagram);
            any = true;
        }
        if (any)
            emit ready();
    });
}

void Diagrams::failAll(const QString &error) {
    Markdown::Diagram failed;
    failed.error = error;
    for (const QString &key : std::as_const(m_waiting))
        m_done.insert(key, failed);
    const bool any = !m_waiting.isEmpty();
    m_waiting.clear();
    m_queued.clear();
    m_drawing.clear();
    if (any)
        emit ready();
}
