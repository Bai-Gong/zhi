#include "office.hpp"
#include "package.hpp"
#include "shelf.hpp"
#include <QTemporaryDir>
#include <QTest>
#include <fang/files.hpp>
using namespace office;
class Office : public QObject {
  Q_OBJECT
  QTemporaryDir dir;
  QUrl local(QString path) { return QUrl::fromLocalFile(dir.filePath(path)); }
  void put(QString path, QMap<QString, QByteArray> files) {
    files.insert("[Content_Types].xml", "<Types/>");
    fang::save(local(path), {}, store(files));
  }
  QString preview(QString file, int count, QVariantMap args = {}) {
    QString path = dir.filePath(file + ".pdf");
    convert(local(file), path, args, [] {});
    QPdfDocument pdf;
    if (pdf.load(path) != QPdfDocument::Error::None || pdf.pageCount() != count)
      return {};
    QString result;
    for (int i = 0; i < count; ++i)
      result += pdf.getAllText(i).text();
    return result.remove("\r\n");
  }
private slots:
  void initTestCase() {
    QVERIFY(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QCoreApplication::setOrganizationName("BaiGongTest");
  }
  void commaSeparated() {
    auto table = csv("a,b,c\r\n\"a,b\",\"a\"\"b\",\"c\nd\"\r\n", false);
    QCOMPARE(table.size(), 2);
    QCOMPARE(table[1], QStringList({"a,b", "a\"b", "c\nd"}));
    QCOMPARE(csv(QByteArray::fromHex("d6d0cec4"), true)[0][0], QString("中文"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, csv("a,\"b", false));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                             csv(QByteArray(10001, '\n'), false));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                             csv(QByteArray(256, ','), false));
    fang::save(local("数据.csv"), {}, "标题,Value\n甲,42\n");
    QVERIFY(preview("数据.csv", 1).contains("42"));
    Shelf shelf;
    shelf.open(local("数据.csv"));
    QTRY_COMPARE(shelf.count(), 1);
    shelf.findText("42");
    QTRY_COMPARE(shelf.hits(), 1);
  }
  void workbook() {
    put("test.xlsx",
        {{"xl/workbook.xml",
          "<workbook xmlns:r=\"r\"><sheets><sheet name=\"Visible\" "
          "r:id=\"1\"/><sheet name=\"Hidden\" state=\"hidden\" "
          "r:id=\"2\"/></sheets></workbook>"},
         {"xl/_rels/workbook.xml.rels",
          "<Relationships><Relationship Id=\"1\" "
          "Target=\"worksheets/a.xml\"/><Relationship Id=\"2\" "
          "Target=\"worksheets/b.xml\"/></Relationships>"},
         {"xl/sharedStrings.xml", "<sst><si><t>Sales</t></si></sst>"},
         {"xl/worksheets/a.xml",
          "<worksheet><sheetData><row r=\"1\"><c r=\"A1\" "
          "t=\"s\"><v>0</v></c><c "
          "r=\"B1\"><f>6*7</f><v>42</v></c></row></sheetData></worksheet>"},
         {"xl/worksheets/b.xml", "<worksheet><sheetData><row><c "
                                 "t=\"inlineStr\"><is><t>Secret</t></is></c></"
                                 "row></sheetData></worksheet>"}});
    auto text = preview("test.xlsx", 1);
    QVERIFY(text.contains("Sales") && text.contains("42") &&
            !text.contains("Secret"));
    QVERIFY(preview("test.xlsx", 1, {{"sheets", "Hidden"}}).contains("Secret"));
  }
  void slides() {
    put("test.pptx",
        {{"ppt/presentation.xml",
          "<p:presentation xmlns:p=\"p\" "
          "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/"
          "relationships\"><p:sldIdLst><p:sldId id=\"256\" "
          "r:id=\"r2\"/><p:sldId id=\"257\" "
          "r:id=\"r1\"/></p:sldIdLst></p:presentation>"},
         {"ppt/_rels/presentation.xml.rels",
          "<Relationships><Relationship Id=\"r1\" "
          "Target=\"slides/a.xml\"/><Relationship Id=\"r2\" "
          "Target=\"slides/b.xml\"/></Relationships>"},
         {"ppt/slides/a.xml", "<sld "
                              "show=\"0\"><spTree><sp><txBody><p><r><t>Skip</"
                              "t></r></p></txBody></sp></spTree></sld>"},
         {"ppt/slides/b.xml", "<sld><spTree><sp><txBody><p><r><t>First</t></"
                              "r></p></txBody></sp></spTree></sld>"}});
    QVERIFY(preview("test.pptx", 1).contains("First"));
    auto text = preview("test.pptx", 2, {{"hidden", true}});
    QVERIFY(text.contains("First") &&
            text.indexOf("Skip") > text.indexOf("First"));
  }
  void wordRoundtrip() {
    put("test.docx",
        {{"word/document.xml",
          "<w:document "
          "xmlns:w=\"w\"><w:body><w:p><w:r><w:t>First</w:t></w:r></"
          "w:p><w:p><w:pPr><w:pageBreakBefore/></w:pPr><w:r><w:t>Second</w:t></"
          "w:r></w:p></w:body></w:document>"}});
    auto text = preview("test.docx", 2);
    QVERIFY(text.contains("First") && text.contains("Second"));
    Shelf s;
    s.open(local("test.docx"));
    QTRY_VERIFY(!s.loading());
    QCOMPARE(s.count(), 2);
    auto tmp = s.book()->preview.toLocalFile();
    QVERIFY(QFile::exists(tmp));
    s.output(local("copy.pdf"), "pdf");
    QTRY_VERIFY(!s.saving());
    QPdfDocument doc;
    QCOMPARE(doc.load(dir.filePath("copy.pdf")), QPdfDocument::Error::None);
    QCOMPARE(doc.pageCount(), 2);
    s.output(local("copy.docx"), "docx");
    QTRY_VERIFY(!s.saving());
    QVERIFY(preview("copy.docx", 2).contains("Second"));
    s.close(0);
    QTRY_VERIFY(!QFile::exists(tmp));
    s.open(local("test.docx"));
    s.cancelLoad();
    QTRY_VERIFY(!s.loading());
    QCOMPARE(s.count(), 0);
  }
  void invalid() {
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, Package(QByteArray("bad")));
    QByteArray data = store({{"[Content_Types].xml", "<Types/>"},
                             {"word/document.xml", "<!DOCTYPE x><x/>"},
                             {"word/_rels/document.xml.rels",
                              "<Relationships><Relationship Id=\"rId1\" "
                              "Target=\"https://example.org/external\" "
                              "TargetMode=\"External\"/></Relationships>"}});
    Package pkg(data);
    QVERIFY(pkg.relations("word/document.xml").isEmpty());
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, pkg.xml("word/document.xml"));
    data[data.indexOf("<Types/>")] = '!';
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                             Package(data).read("[Content_Types].xml"));
    data.chop(1);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, Package{data});
  }
};
QTEST_MAIN(Office)
#include "office.moc"
