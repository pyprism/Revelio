// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "extraformats.h"
#include "fileops.h"
#include "imagefilter.h"
#include "imageview.h"
#include "mainwindow.h"
#include "ratings.h"
#include "xmp.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>
#include <QLabel>
#include <QListWidget>

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTransform>

#include <thread>

#ifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif

// The rating, the orientation and the sidecars, down to the bytes: these change people's
// own files, so every case that could lose or damage something is checked here.
class RatingsTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    // Four colored blocks, wider than tall, so that every turn and mirror looks different.
    static QImage quadrants()
    {
        QImage image(64, 32, QImage::Format_RGB32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x)
                image.setPixelColor(x, y, y < 16 ? (x < 32 ? Qt::red : Qt::green) : (x < 32 ? Qt::blue : Qt::yellow));
        return image;
    }

    static QByteArray jpegOf(const QImage &image)
    {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, "jpg");
        writer.setQuality(100);
        writer.write(image);
        return bytes;
    }

    static QImage decoded(const QByteArray &jpeg)
    {
        QBuffer buffer;
        buffer.setData(jpeg);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "jpg");
        reader.setAutoTransform(true);
        return reader.read();
    }

    // The color nearest to each quadrant's center, as a short code.
    static QString layout(const QImage &image)
    {
        auto at = [&image](double fx, double fy) {
            const QColor c = image.pixelColor(int(image.width() * fx), int(image.height() * fy));
            const QList<QPair<QChar, QColor>> named{{'R', Qt::red}, {'G', Qt::green}, {'B', Qt::blue}, {'Y', Qt::yellow}};
            QChar best;
            int distance = INT_MAX;
            for (const auto &[letter, color] : named) {
                const int d = qAbs(c.red() - color.red()) + qAbs(c.green() - color.green()) + qAbs(c.blue() - color.blue());
                if (d < distance) {
                    distance = d;
                    best = letter;
                }
            }
            return best;
        };
        return QString(at(0.25, 0.25)) + at(0.75, 0.25) + at(0.25, 0.75) + at(0.75, 0.75)
               + QStringLiteral(" %1x%2").arg(image.width()).arg(image.height());
    }

    // An EXIF block with a first directory of SHORT entries, in either byte order.
    static QByteArray withExif(const QByteArray &jpeg, bool big, const QList<QPair<int, int>> &shorts)
    {
        auto put16 = [big](QByteArray &b, int v) {
            b.append(char(big ? (v >> 8) & 0xFF : v & 0xFF)).append(char(big ? v & 0xFF : (v >> 8) & 0xFF));
        };
        auto put32 = [big](QByteArray &b, quint32 v) {
            for (int i = 0; i < 4; ++i)
                b.append(char((v >> (big ? 24 - 8 * i : 8 * i)) & 0xFF));
        };
        QByteArray tiff(big ? "MM" : "II");
        put16(tiff, 42);
        put32(tiff, 8);
        put16(tiff, int(shorts.size()));
        for (const auto &[tag, value] : shorts) {
            put16(tiff, tag);
            put16(tiff, 3);
            put32(tiff, 1);
            put16(tiff, value);
            put16(tiff, 0);
        }
        put32(tiff, 0);
        const QByteArray data = QByteArray("Exif\0\0", 6) + tiff;
        QByteArray segment("\xFF\xE1", 2);
        segment.append(char(((data.size() + 2) >> 8) & 0xFF)).append(char((data.size() + 2) & 0xFF));
        QByteArray out = jpeg;
        return out.insert(2, segment + data);
    }

    static QByteArray lightroomPacket()
    {
        return QByteArrayLiteral(
                   "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
                   "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Adobe XMP Core 7.0\">\n"
                   " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
                   "  <rdf:Description rdf:about=\"\"\n"
                   "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
                   "    xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n"
                   "   xmp:CreatorTool=\"Lightroom\"\n"
                   "   xmp:Rating=\"2\">\n"
                   "   <dc:subject>\n"
                   "    <rdf:Bag>\n"
                   "     <rdf:li>holiday &amp; sea</rdf:li>\n"
                   "    </rdf:Bag>\n"
                   "   </dc:subject>\n"
                   "  </rdf:Description>\n"
                   " </rdf:RDF>\n"
                   "</x:xmpmeta>\n")
               + QByteArray(400, ' ') + QByteArrayLiteral("\n<?xpacket end=\"w\"?>");
    }

    static void writeFile(const QString &path, const QByteArray &bytes)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
    }

    // A file as programs that follow its orientation tag show it.
    static QImage upright(const QString &path)
    {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        return reader.read();
    }

    static void trigger(MainWindow &window, const char *id)
    {
        QAction *action = window.findChild<QAction *>(id);
        QVERIFY2(action, id);
        action->trigger();
    }

    static ImageView *view(MainWindow &window) { return window.findChild<ImageView *>(); }

    static QString status(MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>(QStringLiteral("status"))->text();
    }

    // Answers the next dialog of this kind as soon as it shows.
    template <typename Dialog, typename Handler>
    void answer(Handler handle)
    {
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [timer, handle] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<Dialog *>(widget);
                if (dialog && dialog->isVisible()) {
                    timer->stop();
                    timer->deleteLater();
                    handle(dialog);
                    return;
                }
            }
        });
        timer->start(20);
    }

    static QString infoLine(MainWindow &window)
    {
        return window.findChild<QLabel *>(QStringLiteral("fileInfo"))->text();
    }

    static int stored(const QString &jpeg)
    {
        QFile file(jpeg);
        return file.open(QIODevice::ReadOnly) ? Xmp::rating(Xmp::Jpeg::packet(file.readAll())).value_or(0) : -99;
    }

    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioRatingsTests"));
        QSettings().clear();
    }

    void cleanupTestCase() { QSettings().clear(); }

    // ---------------------------------------------------------------- packets

    void readsRatingsInEveryForm()
    {
        QCOMPARE(Xmp::rating(lightroomPacket()), std::optional<int>(2));
        QCOMPARE(Xmp::rating("<x:xmpmeta xmlns:x='adobe:ns:meta/'><rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                             "<rdf:Description xmlns:xap='http://ns.adobe.com/xap/1.0/'><xap:Rating>4</xap:Rating>"
                             "</rdf:Description></rdf:RDF></x:xmpmeta>"),
                 std::optional<int>(4));
        // Prefixes do not matter, the namespace does.
        QCOMPARE(Xmp::rating("<r:RDF xmlns:r='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                             "<r:Description xmlns:q='http://ns.adobe.com/xap/1.0/' q:Rating='3.0'/></r:RDF>"),
                 std::optional<int>(3));
        QCOMPARE(Xmp::rating("<r:RDF xmlns:r='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                             "<r:Description xmlns:xmp='http://example.com/other/' xmp:Rating='3'/></r:RDF>"),
                 std::nullopt);
        QCOMPARE(Xmp::rating("<r:RDF xmlns:r='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                             "<r:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/' xmp:Rating='-1'/></r:RDF>"),
                 std::optional<int>(Xmp::kRejected));
        // Windows' percentage, when there is no XMP rating.
        QCOMPARE(Xmp::rating("<r:RDF xmlns:r='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                             "<r:Description xmlns:MicrosoftPhoto='http://ns.microsoft.com/photo/1.0/'>"
                             "<MicrosoftPhoto:Rating>75</MicrosoftPhoto:Rating></r:Description></r:RDF>"),
                 std::optional<int>(4));
        QCOMPARE(Xmp::rating("not xml at all <"), std::nullopt);
        QCOMPARE(Xmp::rating(QByteArray()), std::nullopt);
    }

    void changesOnlyTheRatingAndKeepsTheLength()
    {
        const QByteArray before = lightroomPacket();
        const auto after = Xmp::withRating(before, 5);
        QVERIFY(after);
        QCOMPARE(after->size(), before.size()); // the padding gave way
        QCOMPARE(Xmp::rating(*after), std::optional<int>(5));
        QVERIFY(after->contains("xmp:Rating=\"5\""));
        QVERIFY(after->contains("<rdf:li>holiday &amp; sea</rdf:li>"));
        QVERIFY(after->contains("xmp:CreatorTool=\"Lightroom\""));
        // Rejected, then removed: other properties stay.
        const auto rejected = Xmp::withRating(*after, Xmp::kRejected);
        QVERIFY(rejected);
        QCOMPARE(Xmp::rating(*rejected), std::optional<int>(-1));
        const auto removed = Xmp::withRating(*rejected, 0);
        QVERIFY(removed);
        QCOMPARE(removed->size(), before.size());
        QCOMPARE(Xmp::rating(*removed), std::nullopt);
        QVERIFY(!removed->contains("Rating"));
        QVERIFY(removed->contains("xmp:CreatorTool=\"Lightroom\""));
        QVERIFY(!Xmp::isEmpty(*removed));
    }

    void addsARatingWhereThereIsNone()
    {
        // Namespace declared elsewhere under another prefix: that prefix is used.
        const QByteArray declared(
            "<x:xmpmeta xmlns:x='adobe:ns:meta/' xmlns:xap='http://ns.adobe.com/xap/1.0/'>"
            "<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
            "<rdf:Description rdf:about='' xap:CreatorTool='x'></rdf:Description></rdf:RDF></x:xmpmeta>");
        const auto a = Xmp::withRating(declared, 3);
        QVERIFY(a);
        QVERIFY(a->contains("xap:Rating=\"3\""));
        QVERIFY(!a->contains("xmlns:xmp="));
        QCOMPARE(Xmp::rating(*a), std::optional<int>(3));

        // Not declared, and "xmp" already taken by something else.
        const QByteArray taken(
            "<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#' xmlns:xmp='http://example.com/'>"
            "<rdf:Description rdf:about=''/></rdf:RDF>");
        const auto b = Xmp::withRating(taken, 1);
        QVERIFY(b);
        QCOMPARE(Xmp::rating(*b), std::optional<int>(1));
        QVERIFY(b->contains("xmlns:xmp1=\"http://ns.adobe.com/xap/1.0/\""));

        // An empty element form, and an RDF block with no description.
        const auto c = Xmp::withRating("<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                                       "<rdf:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/'><xmp:Rating/>"
                                       "</rdf:Description></rdf:RDF>",
                                       2);
        QVERIFY(c);
        QCOMPARE(Xmp::rating(*c), std::optional<int>(2));
        const auto d = Xmp::withRating("<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'></rdf:RDF>", 4);
        QVERIFY(d);
        QCOMPARE(Xmp::rating(*d), std::optional<int>(4));

        // Element form, set and removed.
        const QByteArray element("<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>\r\n"
                                 " <rdf:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/'>\r\n"
                                 "  <xmp:Rating>1</xmp:Rating>\r\n"
                                 " </rdf:Description>\r\n</rdf:RDF>");
        const auto e = Xmp::withRating(element, 5);
        QVERIFY(e);
        QVERIFY(e->contains("<xmp:Rating>5</xmp:Rating>"));
        const auto f = Xmp::withRating(element, 0);
        QVERIFY(f);
        QVERIFY(!f->contains("Rating"));
        QVERIFY(Xmp::isEmpty(*f));
    }

    void refusesWhatItCannotUnderstand()
    {
        QCOMPARE(Xmp::withRating("<x:xmpmeta><broken", 3), std::nullopt);
        QCOMPARE(Xmp::withRating("<a>no rdf here</a>", 3), std::nullopt);
        QCOMPARE(Xmp::withRating(QByteArray("\xFF\xFE<\0a\0", 6), 3), std::nullopt); // UTF-16
        // Removing from nothing gives nothing; a new packet has padding to grow into.
        QCOMPARE(Xmp::withRating(QByteArray(), 0), std::optional<QByteArray>(QByteArray()));
        const auto fresh = Xmp::withRating(QByteArray(), 3);
        QVERIFY(fresh && fresh->startsWith("<?xpacket begin=") && fresh->endsWith("<?xpacket end=\"w\"?>"));
        QCOMPARE(Xmp::rating(*fresh), std::optional<int>(3));
    }

    void editsSafelyAroundTrickyText()
    {
        // A ">" inside another value, and a decoy that looks like the rating inside one.
        const QByteArray tricky("<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                                "<rdf:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/' xmp:Label='a > b' "
                                "xmp:Rating='2'/></rdf:RDF>");
        const auto edited = Xmp::withRating(tricky, 4);
        QVERIFY(edited);
        QVERIFY(edited->contains("xmp:Label='a > b'"));
        QCOMPARE(Xmp::rating(*edited), std::optional<int>(4));
        const QByteArray decoy("<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                               "<rdf:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/' "
                               "xmp:Label=' xmp:Rating=\"9\"' xmp:Rating='2'/></rdf:RDF>");
        // Where the edit would land is not certain: nothing is written rather than the wrong thing.
        const auto guarded = Xmp::withRating(decoy, 4);
        QVERIFY(!guarded || (Xmp::rating(*guarded) == 4 && guarded->contains("xmp:Label=' xmp:Rating=\"9\"'")));
        // A sidecar that starts with a byte order mark keeps it.
        const QByteArray marked = QByteArray("\xEF\xBB\xBF") + Xmp::sidecar(3);
        QCOMPARE(Xmp::rating(marked), std::optional<int>(3));
        const auto remarked = Xmp::withRating(marked, 1);
        QVERIFY(remarked && remarked->startsWith("\xEF\xBB\xBF<?xml"));
        QCOMPARE(Xmp::rating(*remarked), std::optional<int>(1));
    }

    void keepsWindowsRatingInStep()
    {
        const QByteArray packet("<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
                                "<rdf:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/' "
                                "xmlns:MicrosoftPhoto='http://ns.microsoft.com/photo/1.0/' xmp:Rating='4' "
                                "MicrosoftPhoto:Rating='75'/></rdf:RDF>");
        const auto two = Xmp::withRating(packet, 2);
        QVERIFY(two && two->contains("MicrosoftPhoto:Rating='25'"));
        const auto rejected = Xmp::withRating(packet, -1);
        QVERIFY(rejected && !rejected->contains("MicrosoftPhoto:Rating"));
        QCOMPARE(Xmp::rating(*rejected), std::optional<int>(-1));
    }

    void describesRatings()
    {
        QCOMPARE(Xmp::describe(3), QStringLiteral("★★★☆☆"));
        QCOMPARE(Xmp::describe(0), QString());
        QCOMPARE(Xmp::describe(-1), QStringLiteral("rejected"));
    }

    // ---------------------------------------------------------------- JPEG

    void embedsAPacketWithoutTouchingThePicture()
    {
        const QByteArray jpeg = jpegOf(quadrants());
        QVERIFY(Xmp::Jpeg::isJpeg(jpeg));
        QVERIFY(Xmp::Jpeg::imageDataStart(jpeg) > 0);
        QVERIFY(Xmp::Jpeg::packet(jpeg).isEmpty());
        const auto packet = Xmp::withRating({}, 4);
        const QByteArray with = Xmp::Jpeg::withPacket(jpeg, *packet);
        QVERIFY(!with.isEmpty());
        QCOMPARE(Xmp::Jpeg::packet(with), *packet);
        QVERIFY(Xmp::Jpeg::samePicture(jpeg, with));
        QCOMPARE(decoded(with), decoded(jpeg));
        // Replacing it with a packet of the same length keeps the file's length.
        const auto five = Xmp::withRating(*packet, 5);
        const QByteArray again = Xmp::Jpeg::withPacket(with, *five);
        QCOMPARE(again.size(), with.size());
        QCOMPARE(Xmp::rating(Xmp::Jpeg::packet(again)), std::optional<int>(5));
        // Too large for one segment.
        QVERIFY(Xmp::Jpeg::withPacket(jpeg, QByteArray(70000, ' ')).isEmpty());
        QVERIFY(Xmp::Jpeg::withPacket(QByteArray("not a jpeg"), *packet).isEmpty());
        // A file read only in part still gives its packet.
        QCOMPARE(Xmp::Jpeg::packet(with.left(Xmp::Jpeg::imageDataStart(with))), *packet);
        QCOMPARE(Xmp::Jpeg::imageDataStart(with.left(40)), qsizetype(-1));
    }

    void orientationMatchesWhatQtShows_data()
    {
        QTest::addColumn<int>("orientation");
        for (int o = 1; o <= 8; ++o)
            QTest::addRow("%d", o) << o;
    }

    void orientationMatchesWhatQtShows()
    {
        QFETCH(int, orientation);
        const QByteArray plain = jpegOf(quadrants());
        const QString upright = layout(decoded(plain));
        QCOMPARE(upright, QStringLiteral("RGBY 64x32"));
        // Added where there is no EXIF at all.
        const QByteArray tagged = Xmp::Jpeg::withOrientation(plain, orientation);
        QVERIFY(!tagged.isEmpty());
        QCOMPARE(Xmp::Jpeg::orientation(tagged), orientation);
        QVERIFY(Xmp::Jpeg::samePicture(plain, tagged));
        // A quarter turn of the file shows as a quarter turn of what was shown, both ways.
        for (int turns : {1, -1, 2}) {
            const QByteArray turnedFile = Xmp::Jpeg::withOrientation(plain, Xmp::turned(orientation, turns));
            const QImage expected = decoded(tagged).transformed(QTransform().rotate(90 * turns));
            QCOMPARE(layout(decoded(turnedFile)), layout(expected));
        }
        QCOMPARE(Xmp::turned(Xmp::turned(orientation, 1), -1), orientation);
        QCOMPARE(Xmp::turned(orientation, 4), orientation);
        // Qt reads the tag as we wrote it.
        QBuffer buffer;
        buffer.setData(tagged);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "jpg");
        QCOMPARE(reader.transformation() == QImageIOHandler::TransformationNone, orientation == 1);
    }

    void changesOrAddsTheTagInExistingExif_data()
    {
        QTest::addColumn<bool>("bigEndian");
        QTest::addRow("Motorola") << true;
        QTest::addRow("Intel") << false;
    }

    void changesOrAddsTheTagInExistingExif()
    {
        QFETCH(bool, bigEndian);
        const QByteArray plain = jpegOf(quadrants());
        // With the tag: changed in place, the file keeps its length.
        const QByteArray withTag = withExif(plain, bigEndian, {{0x0112, 1}, {0x4746, 3}});
        QCOMPARE(Xmp::Jpeg::orientation(withTag), 1);
        const QByteArray six = Xmp::Jpeg::withOrientation(withTag, 6);
        QCOMPARE(six.size(), withTag.size());
        QCOMPARE(Xmp::Jpeg::orientation(six), 6);
        QCOMPARE(Xmp::Jpeg::exifRating(six), std::optional<int>(3));
        QCOMPARE(layout(decoded(six)), QStringLiteral("BRYG 32x64"));
        // Without it: a new first directory holds it and the rest.
        const QByteArray noTag = withExif(plain, bigEndian, {{0x4746, 2}});
        QCOMPARE(Xmp::Jpeg::orientation(noTag), 0);
        const QByteArray eight = Xmp::Jpeg::withOrientation(noTag, 8);
        QVERIFY(!eight.isEmpty());
        QCOMPARE(Xmp::Jpeg::orientation(eight), 8);
        QCOMPARE(Xmp::Jpeg::exifRating(eight), std::optional<int>(2));
        QVERIFY(Xmp::Jpeg::samePicture(plain, eight));
        QCOMPARE(layout(decoded(eight)), QStringLiteral("GYRB 32x64"));
        // Windows' rating tags are kept in step, never added.
        const QByteArray rated = Xmp::Jpeg::withExifRating(withTag, 5);
        QCOMPARE(Xmp::Jpeg::exifRating(rated), std::optional<int>(5));
        QCOMPARE(Xmp::Jpeg::withExifRating(plain, 5), plain);
        QVERIFY(Xmp::Jpeg::withOrientation(plain, 9).isEmpty());
    }

    void leavesPhonePicturesWithAMultiPictureIndexIntact()
    {
        // The pictures after this one (depth maps, previews) are found by their distance from
        // an MPF index. Nothing after the index may change length; before it is fine.
        const QByteArray plain = jpegOf(quadrants());
        const QByteArray mpf = QByteArray("\xFF\xE2\x00\x0A" "MPF\0" "MM\0\x2A", 12);
        // Index after the EXIF block, as cameras write it: new segments go before it.
        const QByteArray usual = withExif(QByteArray(plain).insert(2, mpf), true, {{0x4746, 1}});
        QVERIFY(Xmp::Jpeg::imageDataStart(usual) > 0); // a well-formed file
        QVERIFY(!Xmp::Jpeg::withPacket(usual, *Xmp::withRating({}, 3)).isEmpty());
        QCOMPARE(Xmp::Jpeg::orientation(Xmp::Jpeg::withOrientation(usual, 6)), 6);
        // Index before the EXIF block: growing the EXIF block, or adding XMP after it, is refused.
        const QByteArray early = QByteArray(withExif(plain, true, {{0x4746, 1}})).insert(2, mpf);
        QVERIFY(Xmp::Jpeg::imageDataStart(early) > 0);
        QVERIFY(Xmp::Jpeg::withPacket(early, *Xmp::withRating({}, 3)).isEmpty());
        QVERIFY(Xmp::Jpeg::withOrientation(early, 6).isEmpty());
        // A change of the same length is still fine.
        const QByteArray tagged = QByteArray(withExif(plain, true, {{0x0112, 1}})).insert(2, mpf);
        QCOMPARE(Xmp::Jpeg::orientation(Xmp::Jpeg::withOrientation(tagged, 8)), 8);

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("phone.jpg"));
        writeFile(path, early);
        QVERIFY(!Ratings::write(path, 3).isEmpty());
        QCOMPARE(contents(path), early);
    }

    void damagedExifIsLeftAlone()
    {
        QByteArray jpeg = withExif(jpegOf(quadrants()), true, {{0x0112, 1}});
        jpeg[2 + 4 + 6 + 4 + 3] = char(0xF0); // the first directory now points past the block
        QCOMPARE(Xmp::Jpeg::orientation(jpeg), 0);
        QVERIFY(Xmp::Jpeg::withOrientation(jpeg, 6).isEmpty());
    }

    // ---------------------------------------------------------------- files

    void writesIntoAJpegAndKeepsItsDate()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("photo.jpg"));
        writeFile(path, jpegOf(quadrants()));
        const QDateTime date = QDateTime::currentDateTime().addDays(-30);
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(date, QFileDevice::FileModificationTime));
        }
        const QByteArray before = contents(path);
        const QImage pixels = QImage(path);
        QCOMPARE(Ratings::read(path), 0);

        QCOMPARE(Ratings::write(path, 3), QString());
        QCOMPARE(Ratings::read(path), 3);
        QCOMPARE(QFileInfo(path).lastModified().toSecsSinceEpoch(), date.toSecsSinceEpoch());
        QVERIFY(Xmp::Jpeg::samePicture(before, contents(path)));
        QCOMPARE(QImage(path), pixels);
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".xmp")));
        const qint64 size = QFileInfo(path).size();

        // The second change is written in place: same length, same date.
        QCOMPARE(Ratings::write(path, Ratings::kRejected), QString());
        QCOMPARE(QFileInfo(path).size(), size);
        QCOMPARE(Ratings::read(path), -1);
        QVERIFY(Ratings::isOwnWrite(path, QFileInfo(path).lastModified(), QFileInfo(path).size()));
        QCOMPARE(Ratings::write(path, 0), QString());
        QCOMPARE(Ratings::read(path), 0);
        QCOMPARE(QImage(path), pixels);
        QCOMPARE(QFileInfo(path).lastModified().toSecsSinceEpoch(), date.toSecsSinceEpoch());
    }

    void keepsWhatTheFileSystemKnowsWhenTheFileGrows()
    {
#ifndef Q_OS_MACOS
        QSKIP("creation dates and extended attributes are kept on macOS");
#else
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("tagged.jpg"));
        writeFile(path, jpegOf(quadrants())); // no XMP yet: the first rating makes it longer
        const QByteArray name = QFile::encodeName(path);
        QCOMPARE(setxattr(name.constData(), "com.example.tag", "red", 3, 0, 0), 0);
        const QDateTime born = QFileInfo(path).birthTime();
        QVERIFY(born.isValid());
        const qint64 size = QFileInfo(path).size();
        QTest::qWait(20);
        QCOMPARE(Ratings::write(path, 4), QString());
        QVERIFY(QFileInfo(path).size() > size);
        QCOMPARE(QFileInfo(path).birthTime(), born);
        char value[8] = {};
        QCOMPARE(getxattr(name.constData(), "com.example.tag", value, sizeof value, 0, 0), ssize_t(3));
        QCOMPARE(QByteArray(value, 3), QByteArray("red"));
#endif
    }

    void refusesReadOnlyAndBrokenFiles()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("locked.jpg"));
        writeFile(path, jpegOf(quadrants()));
        const QByteArray before = contents(path);
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser);
        if (QFileInfo(path).isWritable())
            QSKIP("running with rights that write anyway");
        QVERIFY(!Ratings::write(path, 4).isEmpty());
        QCOMPARE(contents(path), before);
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

        const QString fake = dir.filePath(QStringLiteral("fake.jpg"));
        writeFile(fake, QByteArray("PNG? no, nothing"));
        QVERIFY(!Ratings::write(fake, 4).isEmpty());
        QCOMPARE(contents(fake), QByteArray("PNG? no, nothing"));
        QVERIFY(!Ratings::write(dir.filePath(QStringLiteral("missing.jpg")), 2).isEmpty());
    }

    void writesThroughALink()
    {
#ifdef Q_OS_WIN
        QSKIP("links need extra rights on Windows");
#endif
        QTemporaryDir dir;
        const QString real = dir.filePath(QStringLiteral("real.jpg"));
        const QString link = dir.filePath(QStringLiteral("link.jpg"));
        writeFile(real, jpegOf(quadrants()));
        QVERIFY(QFile::link(real, link));
        QCOMPARE(Ratings::write(link, 5), QString());
        QVERIFY(QFileInfo(link).isSymLink());
        QCOMPARE(Ratings::read(real), 5);
    }

    void changesFromTwoThreadsAreBothKept()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("busy.jpg"));
        writeFile(path, jpegOf(quadrants()));
        std::thread turner([&path] {
            for (int i = 0; i < 20; ++i)
                FileOps::rotate(path, 1); // five whole turns
        });
        for (int stars = 1; stars <= 5; ++stars) {
            for (int i = 0; i < 4; ++i)
                QCOMPARE(Ratings::write(path, stars), QString());
        }
        turner.join();
        const QByteArray after = contents(path);
        QCOMPARE(Xmp::Jpeg::orientation(after), 1);
        QCOMPARE(Xmp::rating(Xmp::Jpeg::packet(after)), std::optional<int>(5));
    }

    void usesSidecarsForOtherFiles()
    {
        QTemporaryDir dir;
        const QString png = dir.filePath(QStringLiteral("shot.png"));
        quadrants().save(png);
        const QByteArray before = contents(png);
        QCOMPARE(Ratings::sidecarPath(png), dir.filePath(QStringLiteral("shot.xmp")));
        QCOMPARE(Ratings::write(png, 4), QString());
        QCOMPARE(contents(png), before); // the picture file is not touched
        QCOMPARE(Ratings::read(png), 4);
        QCOMPARE(Xmp::rating(contents(dir.filePath(QStringLiteral("shot.xmp")))), std::optional<int>(4));
        // Removing the only thing it held removes the sidecar.
        QCOMPARE(Ratings::write(png, 0), QString());
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("shot.xmp"))));
        QCOMPARE(Ratings::read(png), 0);
    }

    void keepsWhatOtherProgramsWroteInASidecar()
    {
        QTemporaryDir dir;
        const QString raw = dir.filePath(QStringLiteral("IMG_1.png"));
        quadrants().save(raw);
        const QString sidecar = dir.filePath(QStringLiteral("IMG_1.png.xmp")); // darktable's name
        writeFile(sidecar, lightroomPacket());
        QCOMPARE(Ratings::read(raw), 2);
        QCOMPARE(Ratings::write(raw, 0), QString());
        QVERIFY(QFileInfo::exists(sidecar)); // it holds more than the rating
        QVERIFY(contents(sidecar).contains("<rdf:li>holiday &amp; sea</rdf:li>"));
        QCOMPARE(Ratings::read(raw), 0);
        // A sidecar that cannot be understood is left alone.
        writeFile(sidecar, "<x:xmpmeta><broken");
        QVERIFY(!Ratings::write(raw, 3).isEmpty());
        QCOMPARE(contents(sidecar), QByteArray("<x:xmpmeta><broken"));
    }

    void namesSidecarsSoThatPicturesDoNotShareOne()
    {
        QTemporaryDir dir;
        const QString png = dir.filePath(QStringLiteral("pair.png"));
        const QString tif = dir.filePath(QStringLiteral("pair.tif"));
        const QString jpg = dir.filePath(QStringLiteral("pair.jpg"));
        quadrants().save(png);
        writeFile(jpg, jpegOf(quadrants()));
        // A JPEG keeps its rating inside, so it does not claim pair.xmp.
        QCOMPARE(Ratings::sidecarPath(png), dir.filePath(QStringLiteral("pair.xmp")));
        quadrants().save(tif);
        QCOMPARE(Ratings::sidecarPath(png), dir.filePath(QStringLiteral("pair.png.xmp")));
        QCOMPARE(Ratings::write(png, 5), QString());
        QCOMPARE(Ratings::read(png), 5);
        QCOMPARE(Ratings::read(tif), 0);
        QCOMPARE(Ratings::read(jpg), 0);
        // Odd characters in names are names, not patterns.
        const QString odd = dir.filePath(QStringLiteral("a[1]*?.png"));
        quadrants().save(odd);
        QCOMPARE(Ratings::sidecarPath(odd), dir.filePath(QStringLiteral("a[1]*?.xmp")));
    }

    void sidecarsFollowTheirFile()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("other")));
        const QString png = dir.filePath(QStringLiteral("trip.png"));
        quadrants().save(png);
        QCOMPARE(Ratings::write(png, 3), QString());

        QString renamed;
        QCOMPARE(FileOps::rename(png, QStringLiteral("beach.png"), &renamed), QString());
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("trip.xmp"))));
        QCOMPARE(Ratings::read(renamed), 3);

        QString copy;
        QCOMPARE(FileOps::copyTo(renamed, dir.filePath(QStringLiteral("other")), &copy), QString());
        QCOMPARE(Ratings::read(copy), 3);
        QCOMPARE(Ratings::read(renamed), 3);

        // A copy next to the original gets a new name, and its sidecar follows it.
        QString twin;
        QCOMPARE(FileOps::copyTo(renamed, dir.path(), &twin), QString());
        QCOMPARE(QFileInfo(twin).fileName(), QStringLiteral("beach (1).png"));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("beach (1).xmp"))));

        QCOMPARE(FileOps::permanentlyDelete(twin), QString());
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("beach (1).xmp"))));

        // A JPEG does not take along the sidecar of the RAW file it was shot with.
        const QString jpg = dir.filePath(QStringLiteral("beach.jpg"));
        writeFile(jpg, jpegOf(quadrants()));
        QCOMPARE(Ratings::companions(jpg), QStringList());
        QCOMPARE(FileOps::rename(jpg, QStringLiteral("sea.jpg")), QString());
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("beach.xmp"))));

        QString moved;
        QCOMPARE(FileOps::moveTo(renamed, dir.filePath(QStringLiteral("other")), &moved), QString());
        // "beach.png" is taken there, so the file and its sidecar get the same new name.
        QCOMPARE(QFileInfo(moved).fileName(), QStringLiteral("beach (1).png"));
        QCOMPARE(Ratings::read(moved), 3);
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("beach.xmp"))));
    }

    void restoringFromTheTrashKeepsSidecarsWithTheirFile()
    {
        // The trash itself is the system's; this checks only how its answer is used.
        QTemporaryDir dir, bin;
        const QString photo = dir.filePath(QStringLiteral("p.png")), side = dir.filePath(QStringLiteral("p.xmp"));
        const QString photoBin = bin.filePath(QStringLiteral("p.png")), sideBin = bin.filePath(QStringLiteral("p.xmp"));
        quadrants().save(photoBin);
        writeFile(sideBin, Xmp::sidecar(4));
        // Something new took the file's name: neither it nor its sidecar comes back.
        quadrants().save(photo);
        QVERIFY(!FileOps::restore({{photo, photoBin}, {side, sideBin}}).isEmpty());
        QVERIFY(!QFileInfo::exists(side));
        QVERIFY(QFileInfo::exists(sideBin));
        QFile::remove(photo);
        QCOMPARE(FileOps::restore({{photo, photoBin}, {side, sideBin}}), QString());
        QCOMPARE(Ratings::read(photo), 4);
    }

    void filtersByRating()
    {
        QTemporaryDir dir;
        QStringList files;
        for (int stars : {-1, 0, 2, 4}) {
            const QString path = dir.filePath(QStringLiteral("r%1.jpg").arg(stars + 1));
            writeFile(path, jpegOf(quadrants()));
            QCOMPARE(Ratings::write(path, stars), QString());
            files << path;
        }
        auto matching = [&files](ImageFilter::Rating rule) {
            ImageFilter filter;
            filter.rating = rule;
            QStringList names;
            for (const QString &path : filterFiles(files, filter))
                names << QFileInfo(path).completeBaseName();
            return names.join(QLatin1Char(' '));
        };
        QCOMPARE(matching(ImageFilter::Rating::Any), QStringLiteral("r0 r1 r3 r5"));
        QCOMPARE(matching(ImageFilter::Rating::Rejected), QStringLiteral("r0"));
        QCOMPARE(matching(ImageFilter::Rating::NotRejected), QStringLiteral("r1 r3 r5"));
        QCOMPARE(matching(ImageFilter::Rating::Unrated), QStringLiteral("r1"));
        QCOMPARE(matching(ImageFilter::Rating::AtLeast3), QStringLiteral("r5"));
        QCOMPARE(matching(ImageFilter::Rating::AtLeast1), QStringLiteral("r3 r5"));
        ImageFilter filter;
        filter.rating = ImageFilter::Rating::AtLeast2;
        QCOMPARE(ImageFilter::fromText(filter.toText()).rating, ImageFilter::Rating::AtLeast2);
        QVERIFY(!filter.isEmpty());
        QVERIFY(!filter.describe().isEmpty());
        QCOMPARE(ImageFilter::fromText(QStringLiteral("{\"rating\":99}")).rating, ImageFilter::Rating::Any);
    }

    void rotatesAJpegFileWithoutReencoding()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("turn.jpg"));
        writeFile(path, jpegOf(quadrants()));
        const QByteArray before = contents(path);
        QCOMPARE(ExtraFormats::pictureSize(path), QSize(64, 32));
        QCOMPARE(FileOps::rotate(path, 1), QString());
        QVERIFY(Xmp::Jpeg::samePicture(before, contents(path)));
        QCOMPARE(layout(upright(path)), QStringLiteral("BRYG 32x64"));
        QCOMPARE(ExtraFormats::pictureSize(path), QSize(32, 64)); // not the size remembered before
        // The tag now exists, so the next turn is written in place.
        const qint64 size = QFileInfo(path).size();
        QCOMPARE(FileOps::rotate(path, 1), QString());
        QCOMPARE(QFileInfo(path).size(), size);
        QCOMPARE(ExtraFormats::pictureSize(path), QSize(64, 32));
        QCOMPARE(layout(upright(path)), QStringLiteral("YBGR 64x32"));
        QCOMPARE(FileOps::rotate(path, -2), QString());
        QCOMPARE(layout(upright(path)), QStringLiteral("RGBY 64x32"));
        // An XMP orientation is kept in step with EXIF.
        QCOMPARE(Ratings::write(path, 2), QString());
        QByteArray tagged = contents(path);
        const QByteArray packet = Xmp::Jpeg::packet(tagged);
        const QByteArray withTiff = QByteArray(packet).replace(
            "xmp:Rating=\"2\"", "xmp:Rating=\"2\" xmlns:tiff=\"http://ns.adobe.com/tiff/1.0/\" tiff:Orientation=\"1\"");
        writeFile(path, Xmp::Jpeg::withPacket(tagged, withTiff));
        QCOMPARE(FileOps::rotate(path, 1), QString());
        QVERIFY(Xmp::Jpeg::packet(contents(path)).contains("tiff:Orientation=\"6\""));
        QCOMPARE(Ratings::read(path), 2);

        const QString png = dir.filePath(QStringLiteral("flat.png"));
        quadrants().save(png);
        QVERIFY(!FileOps::rotate(png, 1).isEmpty());
    }

    // ---------------------------------------------------------------- the window

    void ratingKeysRateTheShownPictureInPlace()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.jpg", "b.jpg"})
            writeFile(dir.filePath(name), jpegOf(quadrants()));
        const QString a = dir.filePath(QStringLiteral("a.jpg"));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({a});
        QTRY_VERIFY(view(window)->hasImage());
        window.setZoomPercent(250); // a reload would fit the picture again

        trigger(window, "rate3");
        QVERIFY(infoLine(window).contains(QStringLiteral("★★★☆☆"))); // at once, before the write
        QTRY_COMPARE(stored(a), 3);
        trigger(window, "rate5");
        QTRY_COMPARE(stored(a), 5);
        QTest::qWait(400); // the file watcher has seen the writes by now
        QCOMPARE(qRound(view(window)->zoom() * 100), 250);
        QCOMPARE(stored(dir.filePath(QStringLiteral("b.jpg"))), 0);

        // Rating one file again and again is one step to undo.
        QAction *undo = window.findChild<QAction *>("undoFile");
        QTRY_VERIFY(undo->isEnabled());
        QVERIFY(undo->text().contains(QStringLiteral("Rating")));
        undo->trigger();
        QTRY_COMPARE(stored(a), 0);
        QTRY_VERIFY(!infoLine(window).contains(QStringLiteral("★")));
        QVERIFY(!undo->isEnabled());

        trigger(window, "reject");
        QTRY_COMPARE(stored(a), -1);
        QTRY_VERIFY(infoLine(window).contains(QStringLiteral("rejected")));
        trigger(window, "next");
        QTRY_COMPARE(window.windowTitle().section(QLatin1Char(' '), 0, 0), QStringLiteral("b.jpg"));
        QTRY_VERIFY(!infoLine(window).contains(QStringLiteral("rejected")));
        trigger(window, "previous");
        QTRY_VERIFY(infoLine(window).contains(QStringLiteral("rejected"))); // read back from the file
    }

    void aSelectionLeftBehindIsNotRated()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.jpg", "b.jpg", "c.jpg"})
            writeFile(dir.filePath(name), jpegOf(quadrants()));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.filePath(QStringLiteral("a.jpg"))});
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "fileList");
        QListWidget *list = nullptr;
        for (auto *candidate : window.findChildren<QListWidget *>()) {
            if (candidate->accessibleName() == QLatin1String("File list"))
                list = candidate;
        }
        QVERIFY(list);
        QTRY_COMPARE(list->count(), 3);
        list->item(0)->setSelected(true);
        list->item(1)->setSelected(true);
        trigger(window, "last"); // c is shown; a and b stay selected
        QTRY_COMPARE(window.windowTitle().section(QLatin1Char(' '), 0, 0), QStringLiteral("c.jpg"));
        QTRY_COMPARE(view(window)->path(), dir.filePath(QStringLiteral("c.jpg"))); // the fade is over
        QCOMPARE(list->selectedItems().size(), 2);
        trigger(window, "rate4");
        QTRY_COMPARE(stored(dir.filePath(QStringLiteral("c.jpg"))), 4);
        QCOMPARE(stored(dir.filePath(QStringLiteral("a.jpg"))), 0);
        QCOMPARE(stored(dir.filePath(QStringLiteral("b.jpg"))), 0);
        // With the shown file among the selected ones, all of them are rated.
        trigger(window, "first");
        QTRY_COMPARE(window.windowTitle().section(QLatin1Char(' '), 0, 0), QStringLiteral("a.jpg"));
        QTRY_COMPARE(view(window)->path(), dir.filePath(QStringLiteral("a.jpg")));
        QTRY_COMPARE(list->selectedItems().size(), 2);
        trigger(window, "rate2");
        QTRY_COMPARE(stored(dir.filePath(QStringLiteral("b.jpg"))), 2);
        QCOMPARE(stored(dir.filePath(QStringLiteral("a.jpg"))), 2);
        QCOMPARE(stored(dir.filePath(QStringLiteral("c.jpg"))), 4);
    }

    void rotateFileTurnsTheShownJpegAndUndoTurnsItBack()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("turn.jpg"));
        writeFile(path, jpegOf(quadrants()));
        const QByteArray before = contents(path);
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({path});
        QTRY_VERIFY(view(window)->hasImage());
        QCOMPARE(view(window)->imageSize(), QSize(64, 32));
        trigger(window, "fileList");
        QListWidget *list = nullptr;
        for (auto *candidate : window.findChildren<QListWidget *>()) {
            if (candidate->accessibleName() == QLatin1String("File list"))
                list = candidate;
        }
        QVERIFY(list);
        QTRY_COMPARE(list->count(), 1);
        QTRY_VERIFY(list->item(0)->data(Qt::UserRole + 1).toBool());
        auto topCenterOpaque = [&] {
            const QImage icon = list->item(0)->icon().pixmap(96).toImage();
            return !icon.isNull() && qAlpha(icon.pixel(icon.width() / 2, 2)) > 0;
        };
        QVERIFY(!topCenterOpaque());
        trigger(window, "rotateFileRight");
        QTRY_COMPARE(view(window)->imageSize(), QSize(32, 64));
        QCOMPARE(Xmp::Jpeg::orientation(contents(path)), 6);
        QVERIFY(Xmp::Jpeg::samePicture(before, contents(path)));
        QTRY_VERIFY(topCenterOpaque());
        QAction *undo = window.findChild<QAction *>("undoFile");
        QTRY_VERIFY(undo->isEnabled());
        undo->trigger();
        QTRY_COMPARE(view(window)->imageSize(), QSize(64, 32));
        QCOMPARE(Xmp::Jpeg::orientation(contents(path)), 1);
        QTRY_VERIFY(!topCenterOpaque());

        // Not a JPEG: nothing happens to the file.
        const QString png = dir.filePath(QStringLiteral("flat.png"));
        quadrants().save(png);
        const QByteArray flat = contents(png);
        window.open({png});
        QTRY_COMPARE(window.windowTitle().section(QLatin1Char(' '), 0, 0), QStringLiteral("flat.png"));
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "rotateFileRight");
        QTest::qWait(200);
        QCOMPARE(contents(png), flat);
    }

    void copyImageCopiesTheSelectionAsShown()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("q.png"));
        quadrants().save(path);
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({path});
        QTRY_VERIFY(view(window)->hasImage());
        QApplication::clipboard()->clear();
        view(window)->setSelection(QRectF(0, 0, 32, 16)); // the red block
        trigger(window, "copyImage");
        QTRY_VERIFY(!QApplication::clipboard()->image().isNull());
        QImage copied = QApplication::clipboard()->image();
        QCOMPARE(copied.size(), QSize(32, 16));
        QCOMPARE(copied.pixelColor(16, 8), QColor(Qt::red));
        // Turned in the view: the selection comes out turned too.
        QApplication::clipboard()->clear();
        trigger(window, "rotateRight");
        view(window)->setSelection(QRectF(0, 0, 64, 16)); // red and green
        trigger(window, "copyImage");
        QTRY_VERIFY(!QApplication::clipboard()->image().isNull());
        copied = QApplication::clipboard()->image();
        QCOMPARE(copied.size(), QSize(16, 64));
        QCOMPARE(copied.pixelColor(8, 16), QColor(Qt::red));
        QCOMPARE(copied.pixelColor(8, 48), QColor(Qt::green));
        // Without a selection, the whole picture.
        QApplication::clipboard()->clear();
        view(window)->clearSelection();
        trigger(window, "copyImage");
        QTRY_VERIFY(!QApplication::clipboard()->image().isNull());
        QCOMPARE(QApplication::clipboard()->image().size(), QSize(32, 64));
    }

    void ratingAPictureWithASidecarKeepsTheView()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png"})
            quadrants().save(dir.filePath(name));
        const QString a = dir.filePath(QStringLiteral("a.png"));
        const QString sidecar = dir.filePath(QStringLiteral("a.xmp"));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({a});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_VERIFY(status(window).contains(QStringLiteral("of 2")));
        window.setZoomPercent(250);
        trigger(window, "rate3");
        QTRY_VERIFY(QFileInfo::exists(sidecar));
        QCOMPARE(Xmp::rating(contents(sidecar)), std::optional<int>(3));
        QTest::qWait(600); // the folder changed: its rescan has run by now
        QCOMPARE(qRound(view(window)->zoom() * 100), 250);
        QVERIFY(infoLine(window).contains(QStringLiteral("★★★☆☆")));
        QAction *undo = window.findChild<QAction *>("undoFile");
        QTRY_VERIFY(undo->isEnabled());
        undo->trigger();
        QTRY_VERIFY(!QFileInfo::exists(sidecar)); // it held only the rating
        QTRY_VERIFY(!infoLine(window).contains(QStringLiteral("★")));
    }

    void rejectedFilesHiddenByTheFilterAreStillFound()
    {
        QTemporaryDir dir;
        for (const char *name : {"keep.jpg", "no1.jpg", "no2.jpg"})
            writeFile(dir.filePath(name), jpegOf(quadrants()));
        QCOMPARE(Ratings::write(dir.filePath(QStringLiteral("no1.jpg")), Ratings::kRejected), QString());
        QCOMPARE(Ratings::write(dir.filePath(QStringLiteral("no2.jpg")), Ratings::kRejected), QString());
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.filePath(QStringLiteral("keep.jpg"))});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_VERIFY(status(window).contains(QStringLiteral("of 3")));
        // Hide the rejects, as one does while sorting.
        answer<QDialog>([](QDialog *dialog) {
            for (auto *box : dialog->findChildren<QComboBox *>()) {
                if (box->accessibleName() == QLatin1String("Rating"))
                    box->setCurrentIndex(int(ImageFilter::Rating::NotRejected));
            }
            dialog->accept();
        });
        trigger(window, "advancedFilter");
        QTRY_VERIFY(status(window).contains(QStringLiteral("1 of 1")));
        QString asked;
        answer<QMessageBox>([&asked](QMessageBox *box) {
            asked = box->text();
            box->button(QMessageBox::No)->click(); // nothing goes to the real trash
        });
        trigger(window, "trashRejected");
        QTRY_VERIFY(!asked.isEmpty());
        QVERIFY2(asked.contains(QStringLiteral("2 rejected")), qPrintable(asked));
        QVERIFY2(asked.contains(QStringLiteral("not shown")), qPrintable(asked));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("no1.jpg"))));
    }
};

QTEST_MAIN(RatingsTest)
#include "tst_ratings.moc"
