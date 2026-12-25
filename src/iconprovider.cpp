// SPDX-License-Identifier: GPL-3.0-or-later
#include "iconprovider.hpp"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <atomic>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <ranges>

using namespace Qt::StringLiterals;

class IconResponse;

/// One icon request, shared by the provider (GUI thread) and the response QML holds
/// (its image thread), which QML may delete at any time once it has cancelled.
struct IconRequest {
    QString id;
    int extent = 0;
    QString fallback;  ///< the name for the generated tile if the icon file is unreadable, GUI thread only
    std::atomic_bool cancelled = false;

    /// Answers once, on the response's thread. Does nothing if QML already deleted it.
    void finish(const QImage& image);

    std::mutex mutex;
    IconResponse* response = nullptr;  ///< guarded by mutex, cleared when the response goes
};

class IconResponse : public QQuickImageResponse {
 public:
    explicit IconResponse(std::shared_ptr<IconRequest> request) : m_request(std::move(request)) {
        m_request->response = this;
    }
    ~IconResponse() override {
        const std::scoped_lock lock(m_request->mutex);
        m_request->response = nullptr;
    }

    QQuickTextureFactory* textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }

    /// The item that asked is gone, as happens to a whole page with every letter typed.
    void cancel() override { m_request->cancelled = true; }

    void deliver(const QImage& image) {
        m_image = image;
        emit finished();
    }

 private:
    std::shared_ptr<IconRequest> m_request;
    QImage m_image;
};

void IconRequest::finish(const QImage& image) {
    const std::scoped_lock lock(mutex);
    if (auto* target = std::exchange(response, nullptr)) {
        // posted while the lock keeps it alive, and Qt drops the call if it is deleted before
        QMetaObject::invokeMethod(target, [target, image] { target->deliver(image); }, Qt::QueuedConnection);
    }
}

IconProvider::IconProvider() {
    // QML keeps what is on screen; this only spares decoding again when scrolling back.
    m_decoded.setMaxCost(16 * 1024 * 1024);
    // Leave cores to the GUI: a page of icons is small work.
    m_pool.setMaxThreadCount(qBound(1, QThread::idealThreadCount() / 2, 4));
}

IconProvider::~IconProvider() {
    m_pool.clear();
    m_pool.waitForDone();
}

void IconProvider::setIndex(IconIndex index, bool flatpak) {
    (flatpak ? m_flatpak : m_index) = std::move(index);
    m_decoded.clear();
}

void IconProvider::setThemeIndex(QHash<QString, QString> index) {
    // A reload follows an install or removal, which may have brought icons to the theme.
    m_theme = std::move(index);
    m_decoded.clear();
}

bool IconProvider::setLocalIndex(QHash<QString, QString> index) {
    if (index == m_local) {
        return false;
    }
    m_local = std::move(index);
    return true;
}

void IconProvider::setAppImageIndex(IconIndex index) {
    // A newer file of the same app replaces its icon in place.
    const auto listed = [&](const QString& file) {
        return std::ranges::contains(m_appImages, file, &IconRef::path) || std::ranges::contains(index, file, &IconRef::path);
    };
    for (const auto& key : m_decoded.keys()) {
        if (listed(key.first)) {
            m_decoded.remove(key);
        }
    }
    m_appImages = std::move(index);
}

QQuickImageResponse* IconProvider::requestImageResponse(const QString& source, const QSize& requestedSize) {
    const auto id = source.section(u'?', 0, 0);
    // the indexes belong to the GUI thread
    auto request   = std::make_shared<IconRequest>(id, requestedSize.width() > 0 ? requestedSize.width() : 64, id);
    auto* response = new IconResponse(request);
    QMetaObject::invokeMethod(this, [this, request = std::move(request)] {
        m_queue << request;
        if (!std::exchange(m_draining, true)) {
            QMetaObject::invokeMethod(this, &IconProvider::drain, Qt::QueuedConnection);
        }
    }, Qt::QueuedConnection);
    return response;
}

void IconProvider::drain() {
    QElapsedTimer spent;
    spent.start();
    while (!m_queue.isEmpty() && spent.elapsed() < 4) {
        const auto request = m_queue.takeFirst();
        if (request->cancelled) {
            request->finish({});
        } else {
            resolve(request);
        }
    }
    m_draining = !m_queue.isEmpty();
    if (m_draining) {
        // Posted anew, so input and painting that arrived meanwhile go first.
        QMetaObject::invokeMethod(this, &IconProvider::drain, Qt::QueuedConnection);
    }
}

void IconProvider::resolve(const Request& request) {
    const auto& id = request->id;
    // The CachyOS kernels and their modules carry no icon; give them the Kernel Manager logo
    // instead of a letter tile.
    if ((id == "linux-cachyos"_L1 || id.startsWith("linux-cachyos-"_L1))
        && fromFile(request, u":/qt/qml/CachyOS/PackageInstaller/icons/cachyos-kernel.png"_s, id)) {
        return;
    }

    // Flatpak apps have their own catalogue; an installed one also exports its icon to the theme.
    if (id.startsWith("flatpak/"_L1)) {
        const auto app = id.mid(8);
        const auto ref = m_flatpak.value(app);
        // "org.mozilla.firefox": the last part names the app
        const auto tile = app.section(u'.', -1);
        if (!fromFile(request, ref.path, tile) && !fromFile(request, themed(ref, app), tile)) {
            generate(request, tile);
        }
        return;
    }

    if (id.startsWith("python/"_L1)) {
        generate(request, id.mid(7));
        return;
    }

    if (id.startsWith("appimage/"_L1)) {
        const auto app  = id.mid(9);
        const auto tile = app.section(u'.', -1);
        const auto ref  = m_appImages.value(app);
        if (!fromFile(request, ref.path, tile) && !fromFile(request, themed(ref, app), tile)) {
            generate(request, tile);
        }
        return;
    }

    // "gimp-help-de" and "firefox-esr-bin" have no icon of their own: walk up the
    // name ("gimp-help", "gimp") so related packages share the application's icon.
    for (QString name = id; !name.isEmpty(); name.truncate(qMax<qsizetype>(name.lastIndexOf(u'-'), 0))) {
        const auto ref = m_index.value(name);
        if (fromFile(request, ref.path, id) || fromFile(request, themed(ref, name), id) || fromFile(request, m_local.value(name), id)) {
            return;
        }
    }
    // "python312" is Python, and so is "python-foo" in a theme that only knows the language
    for (QString name = id; !name.isEmpty(); name.truncate(qMax<qsizetype>(name.lastIndexOf(u'-'), 0))) {
        const auto plain = packagekind::withoutVersion(name);
        if ((!plain.isEmpty()
                && (fromFile(request, m_index.value(plain).path, id) || fromFile(request, themed(m_index.value(plain), plain), id)))
            || fromFile(request, m_theme.value("text-x-"_L1 + (plain.isEmpty() ? name : plain)), id)) {
            return;
        }
    }
    if (m_hints.picture && fromFile(request, m_hints.picture(id), id)) {
        return;
    }
    generate(request, id, m_hints.kind ? m_hints.kind(id) : packagekind::Kind::Unknown);
}

bool IconProvider::fromFile(const Request& request, const QString& path, const QString& fallback) {
    // Arch's AppStream icons are JPEG XL, which Qt reads only with a plugin
    static const auto formats = QImageReader::supportedImageFormats();
    if (path.isEmpty() || !formats.contains(path.sliced(path.lastIndexOf(u'.') + 1).toLower().toLatin1())) {
        return false;
    }
    const Key key{path, request->extent};
    if (const auto* cached = m_decoded.object(key)) {
        request->finish(*cached);
        return true;
    }
    if (!QFileInfo::exists(path)) {
        return false;
    }

    request->fallback = fallback;
    auto& waiting     = m_waiting[key];
    waiting << request;
    if (waiting.size() > 1) {
        return true;  // already being decoded
    }
    m_pool.start([this, key] {
        QImageReader reader(key.first);
        reader.setScaledSize(QSize(key.second, key.second));
        QMetaObject::invokeMethod(this, [this, key, image = reader.read()] { decoded(key, image); }, Qt::QueuedConnection);
    });
    return true;
}

void IconProvider::decoded(const Key& key, const QImage& image) {
    if (!image.isNull()) {
        m_decoded.insert(key, new QImage(image), qMax<qsizetype>(image.sizeInBytes(), 1));
    }
    for (const auto& request : m_waiting.take(key)) {
        if (image.isNull()) {
            generate(request, request->fallback);
        } else {
            request->finish(image);
        }
    }
}

QString IconProvider::themed(const IconRef& ref, const QString& name) const {
    if (const auto stock = m_theme.constFind(ref.stock); !ref.stock.isEmpty() && stock != m_theme.cend()) {
        return *stock;
    }
    return m_theme.value(name);
}

void IconProvider::generate(const Request& request, const QString& name, packagekind::Kind kind) {
    m_pool.start([request, name, kind] { request->finish(generated(name, request->extent, kind)); });
}

namespace {

/// The look of a kind: line art on a 24x24 grid, and a hue that all of that kind share.
struct Drawing {
    int hue = 0;
    QPainterPath path;
};

std::optional<Drawing> drawingOf(packagekind::Kind kind) {
    using packagekind::Kind;
    Drawing drawing;
    auto& path      = drawing.path;
    const auto line = [&path](std::initializer_list<QPointF> points) { path.addPolygon(QPolygonF(QList<QPointF>(points))); };
    switch (kind) {
    case Kind::CommandLine:  // a prompt
        drawing.hue = 215;
        path.addRoundedRect(QRectF(3, 4.5, 18, 15), 2.5, 2.5);
        line({{7, 9.5}, {10, 12}, {7, 14.5}});
        line({{12.5, 15}, {17, 15}});
        break;
    case Kind::Driver:  // a chip
        drawing.hue = 150;
        path.addRoundedRect(QRectF(6.5, 6.5, 11, 11), 1.5, 1.5);
        path.addRect(QRectF(10, 10, 4, 4));
        for (const qreal at : {9.0, 12.0, 15.0}) {
            line({{at, 3.5}, {at, 6.5}});
            line({{at, 17.5}, {at, 20.5}});
            line({{3.5, at}, {6.5, at}});
            line({{17.5, at}, {20.5, at}});
        }
        break;
    case Kind::Font:  // a serif T
        drawing.hue = 335;
        line({{5, 8}, {5, 5}, {19, 5}, {19, 8}});
        line({{12, 5}, {12, 19}});
        line({{9, 19}, {15, 19}});
        break;
    case Kind::Library:  // books on a shelf
        drawing.hue = 30;
        path.addRect(QRectF(4.5, 5, 4, 14));
        path.addRect(QRectF(8.5, 7.5, 4, 11.5));
        line({{13.2, 8}, {16.8, 7}, {19.9, 18}, {16.3, 19}, {13.2, 8}});
        break;
    case Kind::Plugin:  // a plug
        drawing.hue = 270;
        line({{9, 3.5}, {9, 8}});
        line({{15, 3.5}, {15, 8}});
        line({{6, 8}, {18, 8}});
        path.moveTo(7, 8);
        path.lineTo(7, 11);
        path.arcTo(QRectF(7, 6, 10, 10), 180, 180);
        path.lineTo(17, 8);
        line({{12, 16}, {12, 20.5}});
        break;
    case Kind::Unknown:
        return std::nullopt;
    }
    return drawing;
}

}  // namespace

QImage IconProvider::generated(const QString& name, int extent, packagekind::Kind kind) {
    const auto drawing = drawingOf(kind);
    QImage image(extent, extent, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    const auto hue = drawing ? drawing->hue : static_cast<int>(qHash(name) % 360);
    QLinearGradient gradient(0, 0, extent, extent);
    gradient.setColorAt(0, QColor::fromHsl(hue, 150, 120));
    gradient.setColorAt(1, QColor::fromHsl((hue + 40) % 360, 160, 85));

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, extent, extent), extent * 0.24, extent * 0.24);
    painter.fillPath(path, gradient);

    if (drawing) {
        const auto scale = extent * 0.6 / 24;
        painter.translate(extent * 0.2, extent * 0.2);
        painter.scale(scale, scale);
        painter.setPen(QPen(QColor(255, 255, 255, 235), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(drawing->path);
        return image;
    }

    auto font = painter.font();
    font.setPixelSize(static_cast<int>(extent * 0.5));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(QColor(255, 255, 255, 235));
    painter.drawText(image.rect(), Qt::AlignCenter, name.left(1).toUpper());
    return image;
}
