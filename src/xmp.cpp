// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "xmp.h"

#include <QCoreApplication>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamReader>

#include <algorithm>
#include <cstring>

namespace {

const QString kXap = QStringLiteral("http://ns.adobe.com/xap/1.0/");
const QString kRdf = QStringLiteral("http://www.w3.org/1999/02/22-rdf-syntax-ns#");
const QString kMicrosoftPhoto = QStringLiteral("http://ns.microsoft.com/photo/1.0/");
const QString kTiff = QStringLiteral("http://ns.adobe.com/tiff/1.0/");

// ---------------------------------------------------------------- packets

// One place a property is recorded: an attribute of rdf:Description, or an element.
struct Found
{
    qsizetype start = -1, end = -1;           // all of it, from the space before an attribute
    qsizetype valueStart = -1, valueEnd = -1; // its value
    QString value;
    QString qualifiedName;
    bool emptyElement = false; // <xmp:Rating/>
};

// What an edit needs to know about a packet.
struct Scan
{
    bool ok = false;
    QList<Found> found;
    qsizetype descriptionEnd = -1; // the first rdf:Description's start tag
    bool descriptionEmpty = false; // ends with "/>"
    QString prefix;                // bound to the property's namespace there, if any
    QSet<QString> prefixes;        // every prefix in scope there
    qsizetype rdfEnd = -1;         // rdf:RDF's start tag
    QString rdfPrefix;
    bool rdfEmpty = false;
    bool anyProperty = false;      // for isEmpty()
};

// The reader's offset after a tag is just past its ">", but it reads ahead elsewhere, so
// a tag is found from its end: it starts at the last "<" before, as attribute values
// cannot hold one. Anything else means the offsets are not understood: nothing is edited.
qsizetype tagStart(const QString &text, qsizetype end)
{
    if (end <= 0 || end > text.size() || text.at(end - 1) != QLatin1Char('>'))
        return -1;
    return text.lastIndexOf(QLatin1Char('<'), end - 1);
}

Scan scan(const QString &text, const QString &uri, const QString &name)
{
    Scan s;
    QXmlStreamReader reader(text);
    QList<QXmlStreamNamespaceDeclarations> scopes;
    int descriptionDepth = 0; // inside an rdf:Description, its depth
    int open = -1;            // index in s.found of a property element not yet closed
    while (!reader.atEnd()) {
        const QXmlStreamReader::TokenType token = reader.readNext();
        const qsizetype end = reader.characterOffset();
        if (token == QXmlStreamReader::StartElement) {
            scopes.append(reader.namespaceDeclarations());
            const qsizetype start = tagStart(text, end);
            if (start < 0)
                return s;
            const QString tag = text.mid(start, end - start);
            const bool empty = tag.endsWith(QStringLiteral("/>"));
            const bool isDescription = reader.namespaceUri() == kRdf && reader.name() == QLatin1String("Description");
            if (descriptionDepth > 0)
                s.anyProperty = true; // a property written as an element
            const QXmlStreamAttributes attributes = reader.attributes();
            for (const QXmlStreamAttribute &attribute : attributes) {
                if (isDescription && !attribute.namespaceUri().isEmpty() && attribute.namespaceUri() != kRdf)
                    s.anyProperty = true;
                if (attribute.namespaceUri() != uri || attribute.name() != name)
                    continue;
                // Where it is in the tag: the reader gives the value, not its place.
                const QRegularExpression pattern(
                    QStringLiteral("\\s+%1\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)')")
                        .arg(QRegularExpression::escape(attribute.qualifiedName().toString())));
                const QRegularExpressionMatch match = pattern.match(tag);
                if (!match.hasMatch())
                    return s; // not understood: ok stays false
                const int group = match.capturedStart(1) >= 0 ? 1 : 2;
                Found found;
                found.start = start + match.capturedStart(0);
                found.end = start + match.capturedEnd(0);
                found.valueStart = start + match.capturedStart(group);
                found.valueEnd = start + match.capturedEnd(group);
                found.value = attribute.value().toString();
                found.qualifiedName = attribute.qualifiedName().toString();
                s.found.append(found);
            }
            if (reader.namespaceUri() == uri && reader.name() == name) {
                Found found;
                found.start = start;
                found.valueStart = end;
                found.qualifiedName = reader.qualifiedName().toString();
                found.emptyElement = empty;
                s.found.append(found);
                open = int(s.found.size()) - 1;
            }
            if (isDescription && s.descriptionEnd < 0) {
                s.descriptionEnd = end;
                s.descriptionEmpty = empty;
                for (qsizetype i = scopes.size() - 1; i >= 0; --i) {
                    for (const QXmlStreamNamespaceDeclaration &declaration : scopes.at(i)) {
                        const QString prefix = declaration.prefix().toString();
                        s.prefixes.insert(prefix);
                        if (s.prefix.isEmpty() && !prefix.isEmpty() && declaration.namespaceUri() == uri)
                            s.prefix = prefix;
                    }
                }
            }
            if (reader.namespaceUri() == kRdf && reader.name() == QLatin1String("RDF") && s.rdfEnd < 0) {
                s.rdfEnd = end;
                s.rdfPrefix = reader.prefix().toString();
                s.rdfEmpty = empty;
            }
            if (isDescription || descriptionDepth > 0)
                ++descriptionDepth;
        } else if (token == QXmlStreamReader::EndElement) {
            if (open >= 0 && reader.namespaceUri() == uri && reader.name() == name) {
                Found &found = s.found[open];
                found.end = end;
                if (found.emptyElement) {
                    found.valueEnd = found.valueStart;
                } else {
                    found.valueEnd = tagStart(text, end);
                    if (found.valueEnd < found.valueStart)
                        return s;
                }
                found.value = text.mid(found.valueStart, found.valueEnd - found.valueStart);
                open = -1;
            }
            if (descriptionDepth > 0)
                --descriptionDepth;
            if (!scopes.isEmpty())
                scopes.removeLast();
        }
    }
    s.ok = !reader.hasError() && open < 0;
    return s;
}

struct Edit
{
    qsizetype start, end;
    QString text;
};

QString applied(QString text, QList<Edit> edits)
{
    std::sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) { return a.start > b.start; });
    for (const Edit &edit : edits)
        text.replace(edit.start, edit.end - edit.start, edit.text);
    return text;
}

// From the end of the whitespace before `position`.
qsizetype spaceBefore(const QString &text, qsizetype position)
{
    while (position > 0 && text.at(position - 1).isSpace())
        --position;
    return position;
}

// Sets (or, with no value, removes) every occurrence of a property. If there is none,
// `add` puts it on the first rdf:Description as an attribute. None if not understood.
std::optional<QString> setProperty(const QString &text, const QString &uri, const QString &name,
                                   const QString &preferredPrefix, const std::optional<QString> &value,
                                   bool add)
{
    const Scan s = scan(text, uri, name);
    if (!s.ok)
        return std::nullopt;
    QList<Edit> edits;
    for (const Found &found : s.found) {
        if (!value) {
            const bool element = text.at(found.start) == QLatin1Char('<');
            edits.append({element ? spaceBefore(text, found.start) : found.start, found.end, QString()});
        } else if (found.emptyElement) {
            edits.append({found.start, found.end,
                          QStringLiteral("<%1>%2</%1>").arg(found.qualifiedName, *value)});
        } else {
            edits.append({found.valueStart, found.valueEnd, *value});
        }
    }
    if (s.found.isEmpty() && value && add) {
        QString prefix = s.prefix;
        QString declaration;
        if (prefix.isEmpty()) {
            prefix = preferredPrefix;
            for (int i = 1; s.prefixes.contains(prefix); ++i)
                prefix = preferredPrefix + QString::number(i);
            declaration = QStringLiteral(" xmlns:%1=\"%2\"").arg(prefix, uri);
        }
        const QString attribute = QStringLiteral(" %1:%2=\"%3\"").arg(prefix, name, *value);
        if (s.descriptionEnd >= 0) {
            const qsizetype at = s.descriptionEnd - (s.descriptionEmpty ? 2 : 1);
            edits.append({at, at, declaration + attribute});
        } else if (s.rdfEnd >= 0 && !s.rdfEmpty && !s.rdfPrefix.isEmpty()) {
            // An rdf:RDF without any description: add one.
            edits.append({s.rdfEnd, s.rdfEnd,
                          QStringLiteral("\n  <%1:Description %1:about=\"\"%2%3/>")
                              .arg(s.rdfPrefix, declaration, attribute)});
        } else {
            return std::nullopt;
        }
    }
    const QString result = applied(text, edits);
    // Read back: the edit must have done exactly what was asked, and nothing that looks
    // like the property elsewhere (inside another value) may have been touched instead.
    const Scan check = scan(result, uri, name);
    if (!check.ok)
        return std::nullopt;
    if (value) {
        if ((add || !s.found.isEmpty()) && check.found.size() != qMax(qsizetype(1), s.found.size()))
            return std::nullopt;
        for (const Found &found : check.found) {
            if (found.value.trimmed() != *value)
                return std::nullopt;
        }
    } else if (!check.found.isEmpty()) {
        return std::nullopt;
    }
    return result;
}

const QByteArray kByteOrderMark("\xEF\xBB\xBF");

// Only UTF-8 is edited: it is what files and sidecars use, and it decodes without loss.
// A byte order mark that starts a sidecar is set aside: the XML reader refuses it there.
std::optional<QString> decoded(const QByteArray &packet)
{
    const QByteArray body = packet.startsWith(kByteOrderMark) ? packet.mid(kByteOrderMark.size()) : packet;
    const QString text = QString::fromUtf8(body);
    if (text.toUtf8() != body)
        return std::nullopt;
    return text;
}

// The packet as bytes, as long as it was before where its padding allows: then the
// file around it keeps its size and can be written in place.
QByteArray encoded(const QString &text, const QByteArray &original)
{
    const qsizetype originalSize = original.size();
    QByteArray bytes = text.toUtf8();
    if (original.startsWith(kByteOrderMark))
        bytes.prepend(kByteOrderMark);
    const qsizetype delta = bytes.size() - originalSize;
    const qsizetype trailer = bytes.lastIndexOf("<?xpacket end=");
    if (delta == 0 || trailer < 0)
        return bytes;
    qsizetype padding = trailer;
    while (padding > 0 && (bytes.at(padding - 1) == ' ' || bytes.at(padding - 1) == '\n'
                           || bytes.at(padding - 1) == '\r' || bytes.at(padding - 1) == '\t'))
        --padding;
    if (delta > 0) {
        if (trailer - padding > delta) // keeps at least one character of padding
            bytes.remove(trailer - delta, delta);
    } else {
        bytes.insert(trailer, QByteArray(-delta, ' '));
    }
    return bytes;
}

std::optional<int> parseRating(const QString &value)
{
    bool ok = false;
    const double number = value.trimmed().toDouble(&ok);
    if (!ok)
        return std::nullopt;
    if (number < 0)
        return Xmp::kRejected;
    return qBound(0, qRound(number), 5);
}

// Windows keeps a percentage: 1, 25, 50, 75 and 99 for one to five stars.
int percentOf(int stars)
{
    static const int percents[] = {0, 1, 25, 50, 75, 99};
    return percents[qBound(0, stars, 5)];
}

int starsOf(int percent)
{
    if (percent <= 0)
        return 0;
    if (percent < 13)
        return 1;
    if (percent < 38)
        return 2;
    if (percent < 63)
        return 3;
    if (percent < 88)
        return 4;
    return 5;
}

QByteArray newPacket(const QString &body)
{
    // An embedded packet has room to grow, so that a later edit keeps the file's size.
    QByteArray padding;
    for (int i = 0; i < 20; ++i)
        padding += QByteArray(99, ' ') + '\n';
    return QByteArrayLiteral("<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n")
           + body.toUtf8() + '\n' + padding + QByteArrayLiteral("<?xpacket end=\"w\"?>");
}

QString document(int rating)
{
    return QStringLiteral("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
                          " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
                          "  <rdf:Description rdf:about=\"\"\n"
                          "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
                          "   xmp:Rating=\"%1\"/>\n"
                          " </rdf:RDF>\n"
                          "</x:xmpmeta>")
        .arg(rating);
}

// ---------------------------------------------------------------- JPEG

const QByteArray kXmpHeader("http://ns.adobe.com/xap/1.0/\0", 29);
const QByteArray kExifHeader("Exif\0\0", 6);
constexpr qsizetype kMaximumSegment = 65535; // the length field, which counts itself

struct Segment
{
    qsizetype start;     // the 0xFF of its marker
    uchar marker;
    qsizetype dataStart; // after the length
    qsizetype end;       // one past its last byte
};

int byteAt(const QByteArray &bytes, qsizetype i)
{
    return uchar(bytes.at(i));
}

// The segments before the picture data. `scan` is where the picture data starts, or -1
// if the bytes end (or stop making sense) before it.
QList<Segment> segments(const QByteArray &jpeg, qsizetype *scanStart)
{
    QList<Segment> list;
    *scanStart = -1;
    if (!Xmp::Jpeg::isJpeg(jpeg))
        return list;
    qsizetype pos = 2;
    while (pos + 1 < jpeg.size()) {
        if (byteAt(jpeg, pos) != 0xFF)
            return list;
        while (pos + 1 < jpeg.size() && byteAt(jpeg, pos + 1) == 0xFF)
            ++pos; // fill bytes
        if (pos + 1 >= jpeg.size())
            return list;
        const uchar marker = uchar(byteAt(jpeg, pos + 1));
        if (marker == 0xDA) {
            *scanStart = pos;
            return list;
        }
        if (marker == 0xD9)
            return list;
        if ((marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) {
            pos += 2;
            continue;
        }
        if (pos + 4 > jpeg.size())
            return list;
        const int length = (byteAt(jpeg, pos + 2) << 8) | byteAt(jpeg, pos + 3);
        if (length < 2 || pos + 2 + length > jpeg.size())
            return list;
        list.append({pos, marker, pos + 4, pos + 2 + length});
        pos += 2 + length;
    }
    return list;
}

bool startsWith(const QByteArray &jpeg, const Segment &segment, const QByteArray &header)
{
    return segment.end - segment.dataStart >= header.size()
           && std::memcmp(jpeg.constData() + segment.dataStart, header.constData(), size_t(header.size())) == 0;
}

QByteArray segmentBytes(uchar marker, const QByteArray &data)
{
    const qsizetype length = data.size() + 2;
    QByteArray bytes;
    bytes.reserve(length + 2);
    bytes.append(char(0xFF)).append(char(marker));
    bytes.append(char((length >> 8) & 0xFF)).append(char(length & 0xFF));
    return bytes + data;
}

// True if a multi-picture index (MPF, which phones use for depth maps and previews) comes
// before `position`. It finds the pictures after this one by their distance from it, so
// nothing between them may change length.
bool indexesPicturesBefore(const QByteArray &jpeg, const QList<Segment> &list, qsizetype position)
{
    static const QByteArray mpf("MPF\0", 4);
    for (const Segment &segment : list) {
        if (segment.start < position && segment.marker == 0xE2 && startsWith(jpeg, segment, mpf))
            return true;
    }
    return false;
}

// Where a new segment goes: after the EXIF block, else after a JFIF block that comes
// first, else straight after the start of the file.
qsizetype insertionPoint(const QByteArray &jpeg, const QList<Segment> &list, bool afterExif)
{
    if (afterExif) {
        for (const Segment &segment : list) {
            if (segment.marker == 0xE1 && startsWith(jpeg, segment, kExifHeader))
                return segment.end;
        }
    }
    if (!list.isEmpty() && list.first().marker == 0xE0)
        return list.first().end;
    return 2;
}

// The TIFF structure inside an EXIF block.
struct Exif
{
    int segment = -1;      // index in the segment list
    qsizetype tiff = -1;   // where the TIFF header starts
    qsizetype end = -1;    // where the block ends
    bool bigEndian = false;
    qsizetype ifd0 = -1;   // absolute position of the first directory
    int count = 0;         // its entries
};

int read16(const QByteArray &b, qsizetype at, bool big)
{
    return big ? (byteAt(b, at) << 8) | byteAt(b, at + 1) : byteAt(b, at) | (byteAt(b, at + 1) << 8);
}

quint32 read32(const QByteArray &b, qsizetype at, bool big)
{
    const quint32 a0 = byteAt(b, at), a1 = byteAt(b, at + 1), a2 = byteAt(b, at + 2), a3 = byteAt(b, at + 3);
    return big ? (a0 << 24) | (a1 << 16) | (a2 << 8) | a3 : a0 | (a1 << 8) | (a2 << 16) | (a3 << 24);
}

void write16(QByteArray &b, qsizetype at, int value, bool big)
{
    b[at] = char(big ? (value >> 8) & 0xFF : value & 0xFF);
    b[at + 1] = char(big ? value & 0xFF : (value >> 8) & 0xFF);
}

void write32(QByteArray &b, qsizetype at, quint32 value, bool big)
{
    for (int i = 0; i < 4; ++i)
        b[at + i] = char((value >> (big ? 24 - 8 * i : 8 * i)) & 0xFF);
}

Exif findExif(const QByteArray &jpeg, const QList<Segment> &list)
{
    Exif exif;
    for (int i = 0; i < list.size(); ++i) {
        const Segment &segment = list.at(i);
        if (segment.marker != 0xE1 || !startsWith(jpeg, segment, kExifHeader))
            continue;
        const qsizetype tiff = segment.dataStart + kExifHeader.size();
        if (tiff + 8 > segment.end)
            return exif;
        const QByteArray order = jpeg.mid(tiff, 2);
        if (order != "MM" && order != "II")
            return exif;
        const bool big = order == "MM";
        if (read16(jpeg, tiff + 2, big) != 42)
            return exif;
        const quint32 offset = read32(jpeg, tiff + 4, big);
        if (offset < 8 || tiff + qsizetype(offset) + 2 > segment.end)
            return exif;
        const qsizetype ifd0 = tiff + qsizetype(offset);
        const int count = read16(jpeg, ifd0, big);
        if (ifd0 + 2 + 12 * qsizetype(count) + 4 > segment.end)
            return exif;
        exif.segment = i;
        exif.tiff = tiff;
        exif.end = segment.end;
        exif.bigEndian = big;
        exif.ifd0 = ifd0;
        exif.count = count;
        return exif;
    }
    return exif;
}

// The position of the first directory's entry for `tag`, or -1.
qsizetype entryOf(const QByteArray &jpeg, const Exif &exif, int tag)
{
    for (int i = 0; i < exif.count; ++i) {
        const qsizetype entry = exif.ifd0 + 2 + 12 * qsizetype(i);
        if (read16(jpeg, entry, exif.bigEndian) == tag)
            return entry;
    }
    return -1;
}

constexpr int kShort = 3;
constexpr int kOrientationTag = 0x0112;
constexpr int kRatingTag = 0x4746;
constexpr int kRatingPercentTag = 0x4749;

std::optional<int> shortValue(const QByteArray &jpeg, const Exif &exif, int tag)
{
    const qsizetype entry = entryOf(jpeg, exif, tag);
    if (entry < 0 || read16(jpeg, entry + 2, exif.bigEndian) != kShort || read32(jpeg, entry + 4, exif.bigEndian) < 1)
        return std::nullopt;
    return read16(jpeg, entry + 8, exif.bigEndian); // a SHORT sits at the start of the field
}

// An entry for one SHORT: tag, type, count 1, the value at the start of the field.
void setShortEntry(QByteArray &bytes, qsizetype entry, int tag, int value, bool big)
{
    write16(bytes, entry, tag, big);
    write16(bytes, entry + 2, kShort, big);
    write32(bytes, entry + 4, 1, big);
    write32(bytes, entry + 8, 0, big);
    write16(bytes, entry + 8, value, big);
}

// ---------------------------------------------------------------- orientation

// How each EXIF orientation turns the stored picture into the one shown, as the 2 × 2
// part of a QTransform (m11, m12, m21, m22).
struct Matrix
{
    int m11, m12, m21, m22;
    bool operator==(const Matrix &o) const { return m11 == o.m11 && m12 == o.m12 && m21 == o.m21 && m22 == o.m22; }
};

constexpr Matrix kOrientations[9] = {
    {1, 0, 0, 1},   // (unused)
    {1, 0, 0, 1},   // 1: as stored
    {-1, 0, 0, 1},  // 2: mirrored left to right
    {-1, 0, 0, -1}, // 3: turned 180°
    {1, 0, 0, -1},  // 4: mirrored top to bottom
    {0, 1, 1, 0},   // 5: mirrored, then turned counterclockwise (transposed)
    {0, 1, -1, 0},  // 6: turned clockwise
    {0, -1, -1, 0}, // 7: mirrored, then turned clockwise (transversed)
    {0, -1, 1, 0},  // 8: turned counterclockwise
};

// First a, then b, as QTransform multiplies.
Matrix times(const Matrix &a, const Matrix &b)
{
    return {a.m11 * b.m11 + a.m12 * b.m21, a.m11 * b.m12 + a.m12 * b.m22,
            a.m21 * b.m11 + a.m22 * b.m21, a.m21 * b.m12 + a.m22 * b.m22};
}

} // namespace

namespace Xmp {

std::optional<int> rating(const QByteArray &packet)
{
    const std::optional<QString> text = decoded(packet);
    if (!text || packet.isEmpty())
        return std::nullopt;
    const Scan stars = scan(*text, kXap, QStringLiteral("Rating"));
    if (stars.ok) {
        for (const Found &found : stars.found) {
            if (const auto value = parseRating(found.value))
                return value;
        }
    }
    const Scan percent = scan(*text, kMicrosoftPhoto, QStringLiteral("Rating"));
    if (percent.ok) {
        for (const Found &found : percent.found) {
            bool ok = false;
            const int value = found.value.trimmed().toInt(&ok);
            if (ok)
                return starsOf(value);
        }
    }
    return std::nullopt;
}

std::optional<QByteArray> withRating(const QByteArray &packet, int stars)
{
    stars = qBound(kRejected, stars, 5);
    if (packet.isEmpty())
        return stars == 0 ? QByteArray() : newPacket(document(stars));
    const std::optional<QString> text = decoded(packet);
    if (!text)
        return std::nullopt;
    const std::optional<QString> value =
        stars == 0 ? std::nullopt : std::optional<QString>(QString::number(stars));
    std::optional<QString> edited = setProperty(*text, kXap, QStringLiteral("Rating"), QStringLiteral("xmp"), value, true);
    if (!edited)
        return std::nullopt;
    // Windows has no "rejected"; its own field is only kept in step, never added.
    const std::optional<QString> percent =
        stars > 0 ? std::optional<QString>(QString::number(percentOf(stars))) : std::nullopt;
    edited = setProperty(*edited, kMicrosoftPhoto, QStringLiteral("Rating"), QStringLiteral("MicrosoftPhoto"), percent, false);
    if (!edited)
        return std::nullopt;
    return encoded(*edited, packet);
}

std::optional<QByteArray> withOrientation(const QByteArray &packet, int orientation)
{
    if (packet.isEmpty())
        return packet;
    const std::optional<QString> text = decoded(packet);
    if (!text)
        return std::nullopt;
    const std::optional<QString> edited = setProperty(*text, kTiff, QStringLiteral("Orientation"), QStringLiteral("tiff"),
                                                      QString::number(orientation), false);
    if (!edited)
        return std::nullopt;
    return encoded(*edited, packet);
}

bool isEmpty(const QByteArray &packet)
{
    const std::optional<QString> text = decoded(packet);
    if (!text)
        return false;
    const Scan s = scan(*text, QString(), QString());
    return s.ok && !s.anyProperty;
}

QByteArray sidecar(int stars)
{
    return QByteArrayLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n") + document(stars).toUtf8() + '\n';
}

QString describe(int stars)
{
    if (stars == kRejected)
        return QCoreApplication::translate("Xmp", "rejected");
    if (stars <= 0)
        return {};
    stars = qMin(stars, 5);
    return QString(stars, QChar(0x2605)) + QString(5 - stars, QChar(0x2606));
}

namespace Jpeg {

bool isJpeg(const QByteArray &bytes)
{
    return bytes.size() >= 3 && byteAt(bytes, 0) == 0xFF && byteAt(bytes, 1) == 0xD8 && byteAt(bytes, 2) == 0xFF;
}

qsizetype imageDataStart(const QByteArray &jpeg)
{
    qsizetype start = -1;
    segments(jpeg, &start);
    return start;
}

bool samePicture(const QByteArray &a, const QByteArray &b)
{
    const qsizetype sa = imageDataStart(a), sb = imageDataStart(b);
    return sa >= 0 && sb >= 0 && a.size() - sa == b.size() - sb
           && std::memcmp(a.constData() + sa, b.constData() + sb, size_t(a.size() - sa)) == 0;
}

QByteArray packet(const QByteArray &jpeg)
{
    qsizetype start = -1;
    const QList<Segment> list = segments(jpeg, &start);
    for (const Segment &segment : list) {
        if (segment.marker == 0xE1 && startsWith(jpeg, segment, kXmpHeader))
            return jpeg.mid(segment.dataStart + kXmpHeader.size(), segment.end - segment.dataStart - kXmpHeader.size());
    }
    return {};
}

QByteArray withPacket(const QByteArray &jpeg, const QByteArray &packet)
{
    qsizetype start = -1;
    const QList<Segment> list = segments(jpeg, &start);
    if (start < 0 || kXmpHeader.size() + packet.size() + 2 > kMaximumSegment)
        return {};
    const QByteArray segment = segmentBytes(0xE1, kXmpHeader + packet);
    for (const Segment &existing : list) {
        if (existing.marker == 0xE1 && startsWith(jpeg, existing, kXmpHeader)) {
            if (segment.size() != existing.end - existing.start && indexesPicturesBefore(jpeg, list, existing.start))
                return {};
            QByteArray out = jpeg;
            return out.replace(existing.start, existing.end - existing.start, segment);
        }
    }
    const qsizetype at = insertionPoint(jpeg, list, true);
    if (indexesPicturesBefore(jpeg, list, at))
        return {};
    QByteArray out = jpeg;
    return out.insert(at, segment);
}

int orientation(const QByteArray &jpeg)
{
    qsizetype start = -1;
    const QList<Segment> list = segments(jpeg, &start);
    const Exif exif = findExif(jpeg, list);
    if (exif.segment < 0)
        return 0;
    const std::optional<int> value = shortValue(jpeg, exif, kOrientationTag);
    return value && *value >= 1 && *value <= 8 ? *value : 0;
}

QByteArray withOrientation(const QByteArray &jpeg, int value)
{
    if (value < 1 || value > 8)
        return {};
    qsizetype start = -1;
    const QList<Segment> list = segments(jpeg, &start);
    if (start < 0)
        return {};
    const Exif exif = findExif(jpeg, list);
    if (exif.segment < 0) {
        // No EXIF block that can be read: add a small one. A damaged one is left alone.
        for (const Segment &segment : list) {
            if (segment.marker == 0xE1 && startsWith(jpeg, segment, kExifHeader))
                return {};
        }
        QByteArray tiff("MM\0\x2A\0\0\0\x08", 8);
        tiff.append(QByteArray(2 + 12 + 4, '\0'));
        write16(tiff, 8, 1, true);
        setShortEntry(tiff, 10, kOrientationTag, value, true);
        const qsizetype at = insertionPoint(jpeg, list, false);
        if (indexesPicturesBefore(jpeg, list, at))
            return {};
        QByteArray out = jpeg;
        return out.insert(at, segmentBytes(0xE1, kExifHeader + tiff));
    }
    QByteArray out = jpeg;
    const qsizetype entry = entryOf(jpeg, exif, kOrientationTag);
    if (entry >= 0) {
        setShortEntry(out, entry, kOrientationTag, value, exif.bigEndian);
        return out;
    }
    // Add the tag: a copy of the first directory with it goes at the end of the block,
    // and the header points there. Nothing else moves, so every offset stays right.
    const Segment &segment = list.at(exif.segment);
    if (indexesPicturesBefore(jpeg, list, segment.start))
        return {};
    QList<QByteArray> entries;
    for (int i = 0; i < exif.count; ++i)
        entries.append(jpeg.mid(exif.ifd0 + 2 + 12 * qsizetype(i), 12));
    QByteArray added(12, '\0');
    setShortEntry(added, 0, kOrientationTag, value, exif.bigEndian);
    qsizetype at = 0;
    while (at < entries.size() && read16(entries.at(at), 0, exif.bigEndian) < kOrientationTag)
        ++at;
    entries.insert(at, added);
    QByteArray directory(2, '\0');
    write16(directory, 0, int(entries.size()), exif.bigEndian);
    for (const QByteArray &e : std::as_const(entries))
        directory += e;
    directory += jpeg.mid(exif.ifd0 + 2 + 12 * qsizetype(exif.count), 4); // the next directory
    QByteArray data = jpeg.mid(segment.dataStart, segment.end - segment.dataStart);
    if ((segment.end - exif.tiff) % 2)
        data.append('\0'); // a directory starts on an even offset
    const qsizetype offset = segment.end - exif.tiff + (data.size() - (segment.end - segment.dataStart));
    data += directory;
    if (data.size() + 2 > kMaximumSegment)
        return {};
    write32(data, exif.tiff - segment.dataStart + 4, quint32(offset), exif.bigEndian);
    return out.replace(segment.start, segment.end - segment.start, segmentBytes(0xE1, data));
}

std::optional<int> exifRating(const QByteArray &jpeg)
{
    qsizetype start = -1;
    const QList<Segment> list = segments(jpeg, &start);
    const Exif exif = findExif(jpeg, list);
    if (exif.segment < 0)
        return std::nullopt;
    const std::optional<int> value = shortValue(jpeg, exif, kRatingTag);
    if (!value)
        return std::nullopt;
    return qBound(0, *value, 5);
}

QByteArray withExifRating(const QByteArray &jpeg, int stars)
{
    qsizetype start = -1;
    const QList<Segment> list = segments(jpeg, &start);
    const Exif exif = findExif(jpeg, list);
    if (exif.segment < 0)
        return jpeg;
    QByteArray out = jpeg;
    const int kept = qBound(0, stars, 5); // EXIF has no "rejected"
    for (const auto &[tag, value] : {std::pair{kRatingTag, kept}, std::pair{kRatingPercentTag, percentOf(kept)}}) {
        if (shortValue(jpeg, exif, tag))
            write16(out, entryOf(jpeg, exif, tag) + 8, value, exif.bigEndian);
    }
    return out;
}

} // namespace Jpeg

int turned(int orientation, int turns)
{
    if (orientation < 1 || orientation > 8)
        orientation = 1;
    Matrix m = kOrientations[orientation];
    const Matrix clockwise = kOrientations[6], counterclockwise = kOrientations[8];
    for (int i = 0; i < qAbs(turns) % 4; ++i)
        m = times(m, turns > 0 ? clockwise : counterclockwise);
    for (int o = 1; o <= 8; ++o) {
        if (kOrientations[o] == m)
            return o;
    }
    return orientation; // not reached: the eight form a group
}

} // namespace Xmp
