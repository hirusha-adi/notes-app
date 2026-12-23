#include "Images.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLockFile>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QUrl>

namespace Images {
namespace {

bool insideWorkspace(const QString &root, const QString &canonicalPath) {
    if (root.isEmpty() || canonicalPath.isEmpty())
        return false;
    const QString relative = QDir(root).relativeFilePath(canonicalPath);
    return QDir::isRelativePath(relative) && relative != ".." && !relative.startsWith("../");
}

// Restrict decoding to still raster formats. In particular an SVG or PDF from
// an untrusted workspace should never invoke another renderer or load resources.
QByteArray rasterFormat(QIODevice &source) {
    static const QList<QByteArray> accepted = {"png", "jpeg", "gif", "bmp", "webp", "tiff", "avif"};
    const auto format = QImageReader::imageFormat(&source).toLower();
    return accepted.contains(format) ? format : QByteArray();
}

bool reasonableSize(QSize size) {
    return !size.isEmpty() && qint64(size.width()) * size.height() <= 64'000'000;
}

QString digest(QFile &file) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.seek(0) || !hash.addData(&file) || file.error() != QFile::NoError)
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

QString safeStem(QString stem) {
    static const QRegularExpression reserved(R"([<>:"/\\|?*\x00-\x1F\x7F])");
    stem = stem.trimmed().replace(reserved, "_");
    // Leave room for the digest, extension and a possible collision suffix. Do
    // not split a surrogate pair when shortening a long Unicode name.
    while (stem.toUtf8().size() > 165)
        stem.chop(stem.back().isLowSurrogate() ? 2 : 1);
    return stem.isEmpty() ? QStringLiteral("image") : stem;
}

Result publish(QTemporaryFile &staged, const QDir &images, const QDir &parent, QString stem,
               const QString &extension) {
    if (!staged.flush())
        return {{}, staged.errorString()};
    const QString hash = digest(staged);
    if (hash.isEmpty())
        return {{}, "Could not hash the imported image."};
    const QString prefix = hash + '-';
    if (stem.startsWith(prefix, Qt::CaseInsensitive))
        stem.remove(0, prefix.size());
    stem = safeStem(stem);
    const auto reference = [&](const QString &path) -> Result {
        const auto relative = parent.relativeFilePath(path);
        const QString url = QString::fromLatin1(QUrl::toPercentEncoding(relative, "/"));
        return {serialize({stem, url}), {}};
    };

    // Only serialize concurrent imports of the same bytes. Never trust a hash
    // prefix alone; users can change the contents of a workspace independently.
    QLockFile lock(images.filePath("." + hash + ".lock"));
    if (!lock.tryLock(5000))
        return {{}, "Could not lock the image for import. Try again."};
    const auto matches = images.entryList({prefix + "*"}, QDir::Files | QDir::NoSymLinks);
    for (const auto &name : matches) {
        QFile existing(images.filePath(name));
        if (existing.size() == staged.size() && existing.open(QIODevice::ReadOnly) &&
            digest(existing) == hash)
            return reference(existing.fileName());
    }

    // Publish a complete file in one rename. Never overwrite an existing file,
    // even one whose name no longer matches its content.
    const QString base = images.filePath(prefix + stem);
    QString path = base + '.' + extension;
    for (int n = 2; QFileInfo::exists(path) || QFileInfo(path).isSymLink(); ++n)
        path = base + '-' + QString::number(n) + '.' + extension;
    if (!staged.rename(path))
        return {{}, staged.errorString()};
    staged.setAutoRemove(false);
    return reference(path);
}

template <typename Writer>
Result store(const QString &root, const QString &note, const QString &stem, const QString &extension,
             Writer write) {
    const QString workspace = QFileInfo(root).canonicalFilePath();
    const QString parent = QFileInfo(note).absoluteDir().canonicalPath();
    if (!insideWorkspace(workspace, parent))
        return {{}, "The note must be inside the open workspace."};
    QDir images(QDir(workspace).filePath("_images"));
    const QFileInfo directory(images.path());
    if (directory.isSymLink() || directory.isJunction() || !images.mkpath(".") ||
        !insideWorkspace(workspace, images.canonicalPath()))
        return {{}, "Cannot create a local _images folder in this workspace."};

    QTemporaryFile staged(images.filePath(".import-XXXXXX"));
    if (!staged.open())
        return {{}, staged.errorString()};
    if (!write(staged))
        return {{}, "Could not write the image to the workspace."};
    return publish(staged, images, QDir(parent), stem, extension);
}

} // namespace

Result importFile(const QString &root, const QString &note, const QString &path) {
    const QFileInfo info(path);
    QFile source(path);
    if (!info.isFile() || !source.open(QIODevice::ReadOnly))
        return {{}, "Cannot open " + info.fileName() + '.'};
    const auto format = rasterFormat(source);
    if (format.isEmpty())
        return {{}, "Unsupported image format for " + info.fileName() + '.'};
    QImageReader reader(&source, format);
    reader.setAutoDetectImageFormat(false);
    if (!reasonableSize(reader.size()) || !source.seek(0))
        return {{}, "Invalid image or larger than 64 megapixels."};

    QString extension = info.suffix();
    const QString detected = QString::fromLatin1(format);
    if (extension.toLower() != detected && !(format == "jpeg" && extension.toLower() == "jpg") &&
        !(format == "tiff" && extension.toLower() == "tif"))
        extension = detected;

    return store(root, note, info.completeBaseName(), extension, [&](QFile &staged) {
        QByteArray chunk(128 * 1024, Qt::Uninitialized);
        while (true) {
            const qint64 count = source.read(chunk.data(), chunk.size());
            if (count <= 0)
                return count == 0 && source.error() == QFile::NoError;
            if (staged.write(chunk.constData(), count) != count)
                return false;
        }
    });
}

Result importImage(const QString &root, const QString &note, const QImage &image) {
    if (!reasonableSize(image.size()))
        return {{}, "Invalid clipboard image or larger than 64 megapixels."};
    return store(root, note, "clipboard", "png",
                 [&](QFile &staged) { return image.save(&staged, "PNG"); });
}

std::optional<Reference> parse(const QString &line) {
    const QStringView text = QStringView(line).trimmed();
    if (!text.startsWith(u"![") || !text.endsWith(u')') || text.size() > 16384)
        return std::nullopt;

    // Record unescaped pipes while removing Markdown escapes from the alt text.
    Reference ref;
    qsizetype lastPipe = -1, previousPipe = -1;
    qsizetype i = 2;
    for (; i < text.size() && text[i] != ']'; ++i) {
        if (text[i] == '|') {
            previousPipe = lastPipe;
            lastPipe = ref.alt.size();
        }
        if (text[i] == '\\' && i + 1 < text.size() && QStringView(u"\\[]|").contains(text[i + 1]))
            ++i;
        ref.alt += text[i];
    }
    if (i + 2 >= text.size() || text[i + 1] != '(')
        return std::nullopt;

    auto target = text.sliced(i + 2, text.size() - i - 3).trimmed();
    if (target.startsWith(u'<') && target.endsWith(u'>'))
        target = target.sliced(1, target.size() - 2);
    if (target.isEmpty() || target.contains(u"](") || target.contains(u'\n'))
        return std::nullopt;
    ref.url = target.toString();

    if (lastPipe >= 0) {
        const auto alignment = QStringView(ref.alt).sliced(lastPipe + 1);
        if (alignment == u"right" || alignment == u"center" || alignment == u"left") {
            if (alignment == u"right")
                ref.alignment = Qt::AlignRight;
            else if (alignment == u"center")
                ref.alignment = Qt::AlignHCenter;
            ref.alt.truncate(lastPipe);
            lastPipe = previousPipe;
        }
    }
    if (lastPipe >= 0) {
        bool ok = false;
        const int width = QStringView(ref.alt).sliced(lastPipe + 1).toInt(&ok);
        if (ok && width >= 0 && width <= 65535) {
            ref.width = width;
            ref.alt.truncate(lastPipe);
        }
    }
    return ref;
}

QString serialize(const Reference &ref) {
    QString text = "![";
    for (const QChar ch : ref.alt) {
        if (QStringView(u"\\[]|").contains(ch))
            text += '\\';
        text += ch;
    }
    if (ref.width > 0 || ref.alignment != Qt::AlignLeft) {
        text += '|' + QString::number(qBound(0, ref.width, 65535));
        if (ref.alignment.testFlag(Qt::AlignHCenter))
            text += "|center";
        else if (ref.alignment.testFlag(Qt::AlignRight))
            text += "|right";
        else
            text += "|left";
    }
    return text + "](" + ref.url + ')';
}

QString resolve(const QString &root, const QString &note, const QString &url) {
    const QString path = QUrl::fromPercentEncoding(url.toUtf8());
    if (path.isEmpty() || path.contains(QChar::Null) || path.contains(':') || path.contains('\\') ||
        !QDir::isRelativePath(path))
        return {};

    const QString workspace = QFileInfo(root).canonicalFilePath();
    const QString parent = QFileInfo(note).absoluteDir().canonicalPath();
    if (!insideWorkspace(workspace, parent))
        return {};
    const QString destination = QDir::cleanPath(QDir(parent).filePath(path));
    if (!insideWorkspace(workspace, destination))
        return {};
    const QFileInfo file(destination);
    const QString canonical = file.canonicalFilePath();
    return insideWorkspace(workspace, canonical) && file.isFile() ? canonical : QString();
}

QImage preview(const QString &path, int maxWidth, int maxHeight) {
    if (maxWidth <= 0 || maxHeight <= 0 || path.isEmpty() || !QFileInfo(path).isFile())
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto format = rasterFormat(file);
    if (format.isEmpty())
        return {};

    QImageReader reader(&file, format);
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!reasonableSize(size))
        return {};

    // Ask capable codecs (notably JPEG) to downsample before allocating a full
    // bitmap. A 90 or 270 degree EXIF transform happens after that scaling.
    const QSize bounds(qMin(maxWidth, 4096), qMin(maxHeight, 4096));
    QSize decodeBounds = bounds;
    if (reader.transformation().testFlag(QImageIOHandler::TransformationRotate90))
        decodeBounds.transpose();
    if (size.width() > decodeBounds.width() || size.height() > decodeBounds.height())
        reader.setScaledSize(size.scaled(decodeBounds, Qt::KeepAspectRatio).expandedTo({1, 1}));

    QImage image = reader.read();
    if (image.width() > bounds.width() || image.height() > bounds.height())
        image = image.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

} // namespace Images
