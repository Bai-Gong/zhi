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
