#include "shelf.hpp"
#include <QPainter>
#include <QPdfWriter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class Reader : public QObject {
  Q_OBJECT
  QTemporaryDir dir;
  QUrl first, second;
  void sample(QUrl url, int pages) {
    QPdfWriter writer(url.toLocalFile());
    writer.setResolution(72);
    QPainter painter(&writer);
    for (int i = 0; i < pages; ++i) {
      if (i)
        QVERIFY(writer.newPage());
      painter.setFont(QFont("Helvetica", 22));
      painter.drawText(40, 100, "Baigong " + QString::number(i + 1));
      painter.fillRect(200, 160, 90, 80, QColor("#256c65"));
    }
  }
private slots:
  void initTestCase() {
    QVERIFY(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QCoreApplication::setOrganizationName("BaiGongTest");
    first = QUrl::fromLocalFile(dir.filePath("中文 测试.pdf"));
    second = QUrl::fromLocalFile(dir.filePath("second.pdf"));
    sample(first, 4);
    sample(second, 2);
    if (qEnvironmentVariableIsSet("ZHI_FIXTURE"))
      QFile::copy(first.toLocalFile(), qEnvironmentVariable("ZHI_FIXTURE"));
  }
  void clippedRender() {
    QPdfDocument doc;
    QCOMPARE(doc.load(first.toLocalFile()), QPdfDocument::Error::None);
    auto full = doc.render(0, QSize(1190, 1684));
    Tile key{1, 0, full.size(), QRect(320, 250, 400, 400)};
    auto tile = renderTile(doc, key);
    QCOMPARE(tile.size(), key.clip.size());
    QCOMPARE(tile.pixel(170, 150), full.pixel(490, 400));
    QCOMPARE(tile.pixel(60, 80), full.pixel(380, 330));
    QVERIFY(tile.pixel(170, 150) != tile.pixel(60, 80));
  }
  void longDocument() {
    const auto url = QUrl::fromLocalFile(dir.filePath("千页.pdf"));
    sample(url, 1000);
    QFile source(url.toLocalFile());
    QVERIFY(source.open(QIODevice::ReadOnly));
    const auto before = source.readAll();
    {
      Shelf s;
      s.open(url);
      QTRY_COMPARE_WITH_TIMEOUT(s.count(), 1000, 15000);
      s.jump(999);
      QCOMPARE(s.page(), 999);
      QSignalSpy ready(&s, &Shelf::tileReady);
      auto valid = std::make_shared<std::atomic_bool>(true);
      for (int i = 0; i < 64; ++i)
        s.request({s.book()->id, 999 - i, {1100, 1500}, {0, 0, 768, 768}},
                  valid);
      QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 64, 15000);
      QVERIFY(s.cacheBytes() > 120 * 1024 * 1024);
      QVERIFY(s.cacheBytes() <= 128 * 1024 * 1024);
      s.close(0);
      QCOMPARE(s.cacheBytes(), 0);
    }
    QVERIFY(source.seek(0));
    QCOMPARE(source.readAll(), before);
  }
  void rotations() {
    for (int degrees : {0, 90, 180, 270}) {
      Page p{0, {480, 640}, degrees};
      QCOMPARE(p.transform().mapRect(QRectF({}, p.size)),
               QRectF({}, p.displayed()));
      auto point = QPointF(22, 341);
      QCOMPARE(p.transform().inverted().map(p.transform().map(point)), point);
    }
  }
  void reading() {
    Shelf s;
    QSignalSpy failures(&s, &Shelf::failed);
    s.open(first);
    QTRY_COMPARE(s.count(), 4);
    s.open(first);
    QCOMPARE(s.names().size(), 1);
    s.findText("Baigong");
    QTRY_COMPARE(s.hits(), 4);
    s.nextMatch(-1);
    QCOMPARE(s.page(), 3);
    s.selectAll();
    QTRY_VERIFY(s.selected().contains("Baigong"));
    s.zoom(8);
    QCOMPARE(s.scale(), 4.);
    s.zoom(.01);
    QCOMPARE(s.scale(), .25);
    s.jump(-1);
    QCOMPARE(s.page(), 0);
    s.jump(2);
    s.zoom(1.65);
    s.open(second);
    QTRY_COMPARE(s.count(), 2);
    s.activate(0);
    QCOMPARE(s.page(), 2);
    QCOMPARE(s.scale(), 1.65);
    s.open(QUrl("https://example.org/test.pdf"));
    QCOMPARE(failures.size(), 1);
    QCOMPARE(s.count(), 4);
    auto bad = QUrl::fromLocalFile(dir.filePath("bad.pdf"));
    QFile f(bad.toLocalFile());
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("bad");
    f.close();
    s.open(bad);
    QTRY_COMPARE(failures.size(), 2);
    QCOMPARE(s.count(), 4);
  }
  void edits() {
    Shelf shelf;
    QSignalSpy failures(&shelf, &Shelf::failed);
    QSignalSpy exports(&shelf, &Shelf::exported);
    shelf.open(first);
    QTRY_COMPARE(shelf.count(), 4);
    shelf.selectAll();
    QTRY_VERIFY(!shelf.selected().isEmpty());
    shelf.edit("highlight");
    QVERIFY(shelf.dirty());
    shelf.edit("right");
    shelf.edit("later");
    QCOMPARE(shelf.page(), 1);
    shelf.edit("delete");
    QCOMPARE(shelf.count(), 3);
    shelf.edit("undo");
    QCOMPARE(shelf.count(), 4);
    shelf.edit("redo");
    QCOMPARE(shelf.count(), 3);
    shelf.edit("undo");
    auto path = [&](QString name) {
      return QUrl::fromLocalFile(dir.filePath(name));
    };
    shelf.output(first, "pdf");
    QCOMPARE(failures.size(), 1);
    shelf.output(path("reordered.pdf"), "pdf");
    QTRY_VERIFY(!shelf.saving());
    if (failures.size() > 1)
      qDebug() << failures.last();
    QCOMPARE(exports.size(), 1);
    QVERIFY(!shelf.dirty());
    QPdfDocument edited;
    QCOMPARE(edited.load(dir.filePath("reordered.pdf")),
             QPdfDocument::Error::None);
    QCOMPARE(edited.pageCount(), 4);
    QVERIFY(edited.getAllText(0).text().contains("2"));
    QVERIFY(edited.getAllText(1).text().contains("1"));
    auto size = edited.pagePointSize(1);
    QVERIFY(size.width() > size.height());
    auto render = edited.render(1, size.toSize());
    int yellow = 0;
    for (int y = 0; y < render.height(); ++y)
      for (int x = 0; x < render.width(); ++x) {
        auto c = render.pixelColor(x, y);
        if (c.red() > 230 && c.green() > 165 && c.blue() < 200)
          ++yellow;
      }
    QVERIFY(yellow > 100);
    shelf.output(path("page.png"), "png");
    QTRY_VERIFY(!shelf.saving());
    auto png = QImage(dir.filePath("page.png"));
    QCOMPARE(png.size(), (size * 2).toSize());
    shelf.output(path("part.pdf"), "extract", "1,3-4");
    QTRY_VERIFY(!shelf.saving());
    QPdfDocument part;
    QCOMPARE(part.load(dir.filePath("part.pdf")), QPdfDocument::Error::None);
    QCOMPARE(part.pageCount(), 3);
    shelf.output(path("bad-range.pdf"), "extract", "1,1");
    QTRY_VERIFY(!shelf.saving());
    QVERIFY(!QFile::exists(dir.filePath("bad-range.pdf")));
    shelf.open(second);
    QTRY_COMPARE(shelf.count(), 2);
    shelf.output(path("combined.pdf"), "merge");
    QTRY_VERIFY(!shelf.saving());
    QPdfDocument merged;
    QCOMPARE(merged.load(dir.filePath("combined.pdf")),
             QPdfDocument::Error::None);
    QCOMPARE(merged.pageCount(), 6);
    shelf.selectAll();
    QTRY_VERIFY(!shelf.selected().isEmpty());
    shelf.replaceText("Note", 12, Qt::black, true);
    shelf.output(path("overlay.pdf"), "pdf");
    QTRY_VERIFY(!shelf.saving());
    QPdfDocument overlay;
    QCOMPARE(overlay.load(dir.filePath("overlay.pdf")),
             QPdfDocument::Error::None);
    // Text extractors can interleave the old and new runs at identical
    // coordinates. Verify the visible glyphs and the covered area instead.
    auto rect = shelf.book()->pages.at(0).patches.first().rect.toAlignedRect();
    auto painted =
        overlay.render(0, overlay.pagePointSize(0).toSize()).copy(rect);
    int ink = 0;
    for (int y = 0; y < painted.height(); ++y)
      for (int x = 0; x < painted.width(); ++x) {
        const auto c = painted.pixelColor(x, y);
        if (c.value() < 160 && c.alpha() > 240) {
          QVERIFY(x < rect.width() * 2 / 3);
          ++ink;
        }
      }
    QVERIFY(ink > 30);
    shelf.addImage(path("page.png"));
    QCOMPARE(shelf.book()->pages[0].patches.size(), 2);
    shelf.output(path("insert.pdf"), "pdf");
    QTRY_VERIFY(!shelf.saving());
    QPdfDocument inserted;
    QCOMPARE(inserted.load(dir.filePath("insert.pdf")),
             QPdfDocument::Error::None);
    QCOMPARE(inserted.pageCount(), 2);
  }
  void restoreAndStress() {
    {
      Shelf initial;
      initial.open(first, 2, 1.65);
      initial.open(second);
      QTRY_VERIFY(!initial.loading());
      initial.activate(0);
    }
    Shelf s;
    QCOMPARE(s.restoreCount(), 2);
    s.restore();
    QTRY_VERIFY(!s.loading());
    QCOMPARE(s.current(), 0);
    QCOMPARE(s.page(), 2);
    QCOMPARE(s.names().size(), 2);
    for (int i = 0; i < 50; ++i) {
      s.activate(0);
      s.findText("Baigong");
      auto valid = std::make_shared<std::atomic_bool>(true);
      s.request({s.book()->id, 0, {2000, 3000}, {0, 0, 768, 768}}, valid);
      s.zoom(4);
      s.activate(1);
      s.close(0);
      s.open(i % 2 ? second : first);
      QTRY_VERIFY_WITH_TIMEOUT(!s.loading(), 5000);
      QCOMPARE(s.names().size(), 2);
      QVERIFY(s.cacheBytes() <= 128 * 1024 * 1024);
    }
    s.close(1);
    s.close(0);
    QCOMPARE(s.names().size(), 0);
    QCOMPARE(s.restoreCount(), 0);
  }
};
QTEST_MAIN(Reader)
#include "reader.moc"
