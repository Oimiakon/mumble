// -----------------------------------------------------------------------------
//  CoverBackground
//
//  Aspect-fill ("cover") background painter for Qt widgets.
//
//  Semantics
//  ---------
//  The source image is scaled by
//        s = max(targetWidth / sourceWidth, targetHeight / sourceHeight)
//  so that it always covers the whole target rectangle, keeping the aspect
//  ratio. The scaled image is centred and the overflowing parts are clipped.
//  This is exactly CSS `background-size: cover` / Android CENTER_CROP.
//
//  Window grows  -> image grows, still fills, crops more.
//  Window shrinks-> image shrinks, still fills, crops less.
//
//  No-flicker design
//  -----------------
//  * The scaled/cropped pixmap is cached per (device size, devicePixelRatio).
//  * `prepare()` is called from resizeEvent(), so the cache for the *new* size
//    already exists before the first paint of the resized widget. The first
//    frame after resize / maximize / restore is therefore correct - no stale
//    or blank frame.
//  * `paint()` re-checks the cache and rebuilds synchronously if needed, so
//    even a paint that arrives before resizeEvent can never show an old frame.
//  * The pixmap is opaque (Format_RGB32); callers mark the target viewport with
//    WA_OpaquePaintEvent so Qt never erases it to the palette first.
//  * There is no timer, no animation and no asynchronous scaling.
//
//  Independence
//  ------------
//  Every widget owns its own CoverBackground instance with its own cache, so
//  menu.png (channel tree / user list) and log.png (chat) never share state
//  and never influence each other's scaling.
// -----------------------------------------------------------------------------

#pragma once

#include <QImage>
#include <QPixmap>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QString>

class QPainter;

class CoverBackground
{
public:
    CoverBackground() = default;
    explicit CoverBackground(const QString &filePath);

    // Loads an image file. The format is detected from the file contents (the
    // IBRS menu.png is actually a JPEG, log.png is a real PNG - both work).
    bool load(const QString &filePath);

    // Looks the file up in Qt's "skin" search path (QDir::addSearchPath), the
    // same mechanism Mumble uses for url(skin:...) in its QSS files.
    bool loadFromSkin(const QString &fileName);

    void setImage(const QImage &image);
    void clear();

    bool isNull() const { return m_source.isNull(); }
    QSize sourceSize() const { return m_source.size(); }

    // Builds the cache for a new target size. Cheap when nothing changed.
    void prepare(const QSize &targetSize, qreal devicePixelRatio = 1.0);

    // Paints the cached cover pixmap. Rebuilds synchronously if the cache does
    // not match the requested target/dpr yet.
    void paint(QPainter &painter, const QRect &targetRect, qreal devicePixelRatio = 1.0) const;

    void invalidate();

    // Geometry helpers (public for tests and for the capture report).
    static qreal coverScale(const QSizeF &sourceSize, const QSizeF &targetSize);
    static QRectF visibleSourceRect(const QSizeF &sourceSize, const QSizeF &targetSize);

    QSize cachedDeviceSize() const { return m_cacheSize; }
    qreal cachedDevicePixelRatio() const { return m_cacheDpr; }
    quint64 cacheSerial() const { return m_cacheSerial; }

    // Device-pixel copy of the cached cover image (used by tests/reports).
    QImage renderedImage(const QSize &targetSize, qreal devicePixelRatio = 1.0) const;

private:
    void ensureCache(const QSize &deviceSize, qreal devicePixelRatio) const;
    void rebuild(const QSize &deviceSize, qreal devicePixelRatio) const;
    static QSize deviceSizeFor(const QSize &logicalSize, qreal devicePixelRatio);

    QImage m_source;

    mutable QPixmap m_cache;
    mutable QSize m_cacheSize;
    mutable qreal m_cacheDpr = 0.0;
    mutable quint64 m_cacheSerial = 0;
};
