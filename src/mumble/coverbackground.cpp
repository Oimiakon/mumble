#include "coverbackground.h"

#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QPixmap>
#include <QtMath>

#include <utility>

namespace {
constexpr int kFallbackGray = 0x33;
}

CoverBackground::CoverBackground(const QString &filePath)
{
    load(filePath);
}

bool CoverBackground::load(const QString &filePath)
{
    QImage image;
    // QImage auto-detects the real format from the bytes, so the IBRS
    // "menu.png" (JPEG payload) loads just fine.
    if (!image.load(filePath) || image.isNull()) {
        clear();
        return false;
    }
    setImage(image);
    return true;
}

bool CoverBackground::loadFromSkin(const QString &fileName)
{
    const QStringList paths = QDir::searchPaths(QStringLiteral("skin"));
    for (const QString &path : paths) {
        const QString candidate = QDir(path).filePath(fileName);
        if (QFileInfo::exists(candidate))
            return load(candidate);
    }
    return load(fileName);
}

void CoverBackground::setImage(const QImage &image)
{
    m_source = image;
    // Normalise to an opaque, fast-to-scale format. The IBRS log.png carries
    // an alpha channel but is fully opaque; converting keeps painting cheap
    // and guarantees the cached pixmap cannot leave holes in the widget.
    if (!m_source.isNull() && m_source.format() != QImage::Format_RGB32
        && m_source.format() != QImage::Format_ARGB32_Premultiplied) {
        m_source = m_source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    invalidate();
}

void CoverBackground::clear()
{
    m_source = QImage();
    invalidate();
}

void CoverBackground::invalidate()
{
    m_cache = QPixmap();
    m_cacheSize = QSize();
    m_cacheDpr = 0.0;
    // Keep m_cacheSerial monotonic so "did the cache change?" checks stay valid.
}

QSize CoverBackground::deviceSizeFor(const QSize &logicalSize, qreal devicePixelRatio)
{
    if (logicalSize.isEmpty())
        return QSize();
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatio);
    return QSize(qMax(1, qRound(logicalSize.width() * dpr)),
                 qMax(1, qRound(logicalSize.height() * dpr)));
}

qreal CoverBackground::coverScale(const QSizeF &sourceSize, const QSizeF &targetSize)
{
    if (sourceSize.width() <= 0.0 || sourceSize.height() <= 0.0
        || targetSize.width() <= 0.0 || targetSize.height() <= 0.0) {
        return 0.0;
    }
    return qMax(targetSize.width() / sourceSize.width(),
                targetSize.height() / sourceSize.height());
}

QRectF CoverBackground::visibleSourceRect(const QSizeF &sourceSize, const QSizeF &targetSize)
{
    const qreal scale = coverScale(sourceSize, targetSize);
    if (scale <= 0.0)
        return QRectF();

    const qreal visibleWidth = qMin(sourceSize.width(), targetSize.width() / scale);
    const qreal visibleHeight = qMin(sourceSize.height(), targetSize.height() / scale);

    return QRectF((sourceSize.width() - visibleWidth) / 2.0,
                  (sourceSize.height() - visibleHeight) / 2.0,
                  visibleWidth,
                  visibleHeight);
}

void CoverBackground::prepare(const QSize &targetSize, qreal devicePixelRatio)
{
    const QSize deviceSize = deviceSizeFor(targetSize, devicePixelRatio);
    if (deviceSize.isEmpty())
        return;
    ensureCache(deviceSize, qMax<qreal>(1.0, devicePixelRatio));
}

void CoverBackground::ensureCache(const QSize &deviceSize, qreal devicePixelRatio) const
{
    if (m_source.isNull())
        return;
    if (!m_cache.isNull() && m_cacheSize == deviceSize && qFuzzyCompare(m_cacheDpr, devicePixelRatio))
        return;
    rebuild(deviceSize, devicePixelRatio);
}

void CoverBackground::rebuild(const QSize &deviceSize, qreal devicePixelRatio) const
{
    if (m_source.isNull() || deviceSize.isEmpty())
        return;

    // Scale the source so that it covers the target, then crop the centre.
    // Computing the cover-sized intermediate keeps the aspect ratio exact; the
    // final copy is exactly the device size, so painting is a 1:1 blit.
    const qreal scale = coverScale(QSizeF(m_source.size()), QSizeF(deviceSize));
    const QSize coverSize(qMax(deviceSize.width(), qRound(m_source.width() * scale)),
                          qMax(deviceSize.height(), qRound(m_source.height() * scale)));

    const QImage cover = m_source.scaled(coverSize, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);

    const QRect crop((cover.width() - deviceSize.width()) / 2,
                     (cover.height() - deviceSize.height()) / 2,
                     deviceSize.width(), deviceSize.height());

    QImage canvas = crop.isValid() ? cover.copy(crop) : cover;
    if (canvas.size() != deviceSize) {
        // Defensive: rounding can never really get here, but make sure the
        // cached pixmap has exactly the requested size.
        canvas = canvas.scaled(deviceSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    if (canvas.format() != QImage::Format_RGB32)
        canvas = canvas.convertToFormat(QImage::Format_RGB32);

    m_cache = QPixmap::fromImage(std::move(canvas));
    m_cache.setDevicePixelRatio(devicePixelRatio);
    m_cacheSize = deviceSize;
    m_cacheDpr = devicePixelRatio;
    ++m_cacheSerial;
}

QImage CoverBackground::renderedImage(const QSize &targetSize, qreal devicePixelRatio) const
{
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatio);
    ensureCache(deviceSizeFor(targetSize, dpr), dpr);
    return m_cache.isNull() ? QImage() : m_cache.toImage();
}

void CoverBackground::paint(QPainter &painter, const QRect &targetRect, qreal devicePixelRatio) const
{
    if (targetRect.isEmpty())
        return;

    const qreal dpr = qMax<qreal>(1.0, devicePixelRatio);

    if (m_source.isNull()) {
        // No image: paint the IBRS base colour so the widget is never left
        // uninitialised (which is what causes grey/white flashes).
        painter.fillRect(targetRect, QColor(kFallbackGray, kFallbackGray, kFallbackGray));
        return;
    }

    ensureCache(deviceSizeFor(targetRect.size(), dpr), dpr);

    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    // m_cache carries its devicePixelRatio, so it is drawn 1:1 in logical
    // coordinates. drawPixmap(QRect, QPixmap) also copes with the <=1px
    // rounding difference between logical size * dpr and the cache size.
    painter.drawPixmap(targetRect, m_cache);
    painter.restore();
}
