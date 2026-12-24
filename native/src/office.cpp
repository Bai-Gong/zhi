#include "office.hpp"
#include "package.hpp"
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QPdfWriter>
#include <QStringConverter>
#include <QTextLayout>
#include <QXmlStreamWriter>
#include <fang/files.hpp>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <iconv.h>
#endif
namespace office {
namespace {
using Node = QDomElement;
using Table = QList<QStringList>;
void ensure(bool ok, const char *message = "文档内容损坏或超过预览上限") {
  if (!ok)
    throw std::runtime_error(message);
}
QList<Node> children(Node n, QString name = {}) {
  QList<Node> out;
  for (auto child = n.firstChildElement(); !child.isNull();
       child = child.nextSiblingElement())
    if (name.isEmpty() || child.localName() == name)
      out.append(child);
  return out;
}
Node child(Node n, QString name) {
  for (auto item = n.firstChildElement(); !item.isNull();
       item = item.nextSiblingElement())
    if (item.localName() == name)
      return item;
  return {};
}
Node first(Node n, QString name) {
  if (n.localName() == name)
    return n;
  for (auto item = n.firstChildElement(); !item.isNull();
       item = item.nextSiblingElement()) {
    auto found = first(item, name);
    if (!found.isNull())
      return found;
  }
  return {};
}
QString attr(Node n, QString key, QString fallback = {}) {
  auto attrs = n.attributes();
  for (int i = 0; i < attrs.size(); ++i) {
    auto a = attrs.item(i);
    if (a.localName() == key || a.nodeName() == key)
      return a.nodeValue();
  }
  return fallback;
}
QString relationship(Node n) {
  return n.attributeNS(
      "http://schemas.openxmlformats.org/officeDocument/2006/relationships",
      "id", attr(n, "id"));
}
QString extract(Node n) {
  QString value;
  std::function<void(Node)> visit = [&](Node node) {
    auto name = node.localName();
    if (name == "t")
      value += node.text();
    else if (name == "tab")
      value += "\t";
    else if (name == "br")
      value += "\n";
    else if (name != "del" && name != "instrText")
      for (auto ch : children(node))
        visit(ch);
  };
  visit(n);
  return value;
}
QString gbText(const QByteArray &bytes) {
#ifdef Q_OS_WIN
  int count =
      MultiByteToWideChar(54936, MB_ERR_INVALID_CHARS, bytes.constData(),
                          int(bytes.size()), nullptr, 0);
  ensure(count > 0, "无法识别 GB18030 编码");
  QString text(count, QChar(0));
  ensure(MultiByteToWideChar(
             54936, MB_ERR_INVALID_CHARS, bytes.constData(), int(bytes.size()),
             reinterpret_cast<wchar_t *>(text.data()), count) == count);
  return text;
#else
  auto codec = iconv_open("UTF-8", "GB18030");
  ensure(codec != iconv_t(-1), "当前平台缺少 GB18030 解码器");
  QByteArray out(bytes.size() * 4 + 8, 0);
  char *src = const_cast<char *>(bytes.constData()), *dst = out.data();
  size_t length = size_t(bytes.size()), room = size_t(out.size());
  auto rc = iconv(codec, &src, &length, &dst, &room);
  iconv_close(codec);
  ensure(rc != size_t(-1) && !length, "无法识别 GB18030 编码");
  return QString::fromUtf8(out.constData(), qsizetype(dst - out.data()));
#endif
}
QImage image(QByteArray bytes) {
  QBuffer buf(&bytes);
  buf.open(QIODevice::ReadOnly);
  QImageReader reader(&buf);
  reader.setDecideFormatFromContent(true);
  reader.setAutoTransform(true);
  auto format = reader.format();
  if (format != "png" && format != "jpeg" && format != "gif" && format != "bmp")
    return {};
  auto sz = reader.size();
  if (!sz.isValid() || qint64(sz.width()) * sz.height() > 24000000)
    return {};
  return reader.read();
}
class Pages {
  QPdfWriter writer;
  int count = 0;
  Check cancelled;

public:
  QPainter paint;
  QSizeF size;
  double y = 0;
  explicit Pages(QString target, Check cancel)
      : writer(target), cancelled(cancel) {
    writer.setResolution(72);
    writer.setCreator("百工·纸");
  }
  void next(QSizeF page) {
    cancelled();
    ensure(++count <= 2000 && page.width() >= 36 && page.height() >= 36 &&
           page.width() <= 14400 && page.height() <= 14400);
    writer.setPageSize(
        QPageSize(page, QPageSize::Point, {}, QPageSize::ExactMatch));
    writer.setPageMargins({}, QPageLayout::Point);
    if (count == 1)
      ensure(paint.begin(&writer));
    else
      ensure(writer.newPage());
    size = page;
    y = 0;
    paint.setRenderHint(QPainter::SmoothPixmapTransform);
  }
  void finish() { ensure(count && paint.end(), "没有可预览的内容"); }
  void font(int pixels, bool bold = false) {
    QFont f;
    f.setPixelSize(qBound(3, pixels, 144));
    f.setBold(bold);
    paint.setFont(f);
  }
  void table(const Table &rows, const QString &title, bool newSheet) {
    if (rows.isEmpty())
      return;
    int cols = 1;
    for (const auto &row : rows)
      cols = qMax(cols, int(row.size()));
    ensure(cols <= 256 && rows.size() <= 10000);
    auto begin = [&] {
      next(newSheet ? QSizeF(842, 595) : size);
      y = 32;
      if (!title.isEmpty()) {
        font(14, true);
        paint.setPen(QColor("#204841"));
        paint.drawText(34, 32, title);
        y += 16;
      }
    };
    if (newSheet)
      begin();
    const double w = (size.width() - 64) / cols;
    const int fs = qBound(3, int(w / 4), 10);
    const double h = fs * 2.1;
    for (int r = 0; r < rows.size(); ++r) {
      if (y + h > size.height() - 30)
        begin();
      font(fs, r == 0);
      auto metrics = paint.fontMetrics();
      for (int c = 0; c < cols; ++c) {
        QRectF cell(32 + c * w, y, w, h);
        if (!r || r % 2 == 0)
          paint.fillRect(cell, r ? QColor("#f3f6f7") : QColor("#d8eae5"));
        paint.setPen(QColor("#c2cfcf"));
        paint.drawRect(cell);
        paint.setPen(QColor("#183232"));
        paint.drawText(cell.adjusted(2, 0, -1, 0),
                       Qt::AlignVCenter | Qt::TextSingleLine,
                       metrics.elidedText(rows[r].value(c), Qt::ElideRight,
                                          qMax(0, int(w) - 3)));
      }
      y += h;
    }
    y += 8;
  }
};
void spreadsheet(Pages &pages, const Package &pkg, QVariantMap options,
                 const Check &cancel) {
  QStringList shared;
  if (pkg.contains("xl/sharedStrings.xml"))
    for (auto item : children(pkg.xml("xl/sharedStrings.xml"), "si"))
      shared << extract(item);
  const QString part = "xl/workbook.xml";
  auto refs = pkg.relations(part);
  auto selected =
      options.value("sheets").toString().split(',', Qt::SkipEmptyParts);
  for (auto &name : selected)
    name = name.trimmed();
  int total = 0;
  for (auto sheet : children(child(pkg.xml(part), "sheets"), "sheet")) {
    cancel();
    auto name = attr(sheet, "name");
    if (selected.isEmpty() ? attr(sheet, "state", "visible") != "visible"
                           : !selected.contains(name))
      continue;
    auto source = refs.value(relationship(sheet));
    ensure(!source.isEmpty());
    auto table = child(pkg.xml(source), "sheetData");
    Table rows;
    for (auto row : children(table, "row")) {
      int r = attr(row, "r", QString::number(rows.size() + 1)).toInt();
      ensure(r >= 1 && r <= 10000);
      if (rows.size() < r)
        rows.resize(r);
      for (auto cell : children(row, "c")) {
        int col = 0;
        for (QChar letter : attr(cell, "r")) {
          if (letter < 'A' || letter > 'Z')
            break;
          col = col * 26 + letter.unicode() - 'A' + 1;
          ensure(col <= 256);
        }
        if (!col)
          col = int(rows[r - 1].size()) + 1;
        ensure(col <= 256 && ++total <= 100000);
        auto type = attr(cell, "t");
        auto value = child(cell, "v").text();
        if (type == "s")
          value = shared.value(value.toInt());
        if (type == "inlineStr")
          value = extract(child(cell, "is"));
        if (type == "b")
          value = value == "1" ? "TRUE" : "FALSE";
        ensure(value.size() <= 32768);
        if (rows[r - 1].size() < col)
          rows[r - 1].resize(col);
        rows[r - 1][col - 1] = value;
      }
    }
    pages.table(rows, name, true);
  }
}
void slides(Pages &pages, const Package &pkg, QVariantMap options) {
  const QString part = "ppt/presentation.xml";
  auto presentation = pkg.xml(part);
  auto size = child(presentation, "sldSz");
  QSizeF paper(attr(size, "cx", "12192000").toDouble() / 12700,
               attr(size, "cy", "6858000").toDouble() / 12700);
  auto refs = pkg.relations(part);
  auto list = children(child(presentation, "sldIdLst"), "sldId");
  ensure(list.size() <= 300);
  for (auto item : list) {
    auto slidePath = refs.value(relationship(item));
    ensure(!slidePath.isEmpty());
    auto slide = pkg.xml(slidePath);
    if (!options.value("hidden").toBool() &&
        QStringList{"0", "false"}.contains(attr(slide, "show")))
      continue;
    pages.next(paper);
    auto media = pkg.relations(slidePath);
    auto &p = pages.paint;
    int fallback = 0;
    for (auto shape : children(first(slide, "spTree"))) {
      auto type = shape.localName();
      if (type != "pic" && type != "sp")
        continue;
      auto tx = first(shape, "xfrm");
      auto off = child(tx, "off"), ext = child(tx, "ext");
      QRectF box(attr(off, "x").toDouble() / 12700,
                 attr(off, "y").toDouble() / 12700,
                 attr(ext, "cx").toDouble() / 12700,
                 attr(ext, "cy").toDouble() / 12700);
      if (box.isEmpty())
        box = QRectF(36, 32 + 94 * fallback++, paper.width() - 72, 90);
      if (type == "pic") {
        auto target = media.value(attr(first(shape, "blip"), "embed"));
        if (!target.isEmpty())
          p.drawImage(box, image(pkg.read(target)));
        continue;
      }
      auto fill = child(child(shape, "spPr"), "solidFill");
      QColor bg("#" + attr(child(fill, "srgbClr"), "val"));
      if (bg.isValid())
        p.fillRect(box, bg);
      auto body = child(shape, "txBody");
      QStringList lines;
      for (auto para : children(body, "p"))
        lines << extract(para);
      auto style = first(body, "rPr");
      pages.font(attr(style, "sz", "1800").toInt() / 100,
                 attr(style, "b") == "1");
      QColor fg("#" + attr(first(style, "srgbClr"), "val", "222222"));
      p.setPen(fg.isValid() ? fg : QColor(Qt::black));
      p.drawText(box, Qt::AlignVCenter | Qt::TextWordWrap, lines.join('\n'));
    }
  }
}
void document(Pages &pages, const Package &pkg, const Check &cancel) {
  const QString part = "word/document.xml";
  auto body = child(pkg.xml(part), "body");
  auto media = pkg.relations(part);
  auto sect = child(body, "sectPr"), dims = child(sect, "pgSz"),
       m = child(sect, "pgMar");
  auto twip = [](Node n, QString field, double fallback) {
    return attr(n, field, QString::number(fallback * 20)).toDouble() / 20;
  };
  QSizeF paper(twip(dims, "w", 595), twip(dims, "h", 842));
  double x = twip(m, "left", 54), top = twip(m, "top", 54),
         bottom = paper.height() - twip(m, "bottom", 54);
  double width = paper.width() - x - twip(m, "right", 54);
  ensure(x >= 0 && top >= 0 && bottom <= paper.height() && width >= 32 &&
         width <= paper.width() && bottom - top >= 32);
  auto next = [&] {
    pages.next(paper);
    pages.y = top;
  };
  next();
  auto &p = pages.paint;
  for (auto el : children(body)) {
    cancel();
    if (el.localName() == "tbl") {
      Table rows;
      for (auto row : children(el, "tr")) {
        QStringList cells;
        for (auto c : children(row, "tc"))
          cells << extract(c);
        rows.append(cells);
      }
      pages.table(rows, {}, false);
      continue;
    }
    if (el.localName() != "p")
      continue;
    auto props = child(el, "pPr");
    if (!child(props, "pageBreakBefore").isNull() && pages.y > top)
      next();
    auto heading = attr(child(props, "pStyle"), "val").startsWith("Heading");
    auto style = first(el, "rPr");
    auto fs = qBound(
        6, attr(child(style, "sz"), "val", heading ? "36" : "24").toInt() / 2,
        96);
    pages.font(fs, heading || !child(style, "b").isNull());
    p.setPen(Qt::black);
    auto alignment = attr(child(props, "jc"), "val");
    auto text = extract(el);
    for (const auto &line : text.split('\n')) {
      QTextLayout layout(line, p.font(), p.device());
      QTextOption opts;
      opts.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
      layout.setTextOption(opts);
      layout.beginLayout();
      while (true) {
        auto row = layout.createLine();
        if (!row.isValid())
          break;
        row.setLineWidth(width);
        if (pages.y + row.height() > bottom)
          next();
        auto dx = width - row.naturalTextWidth();
        row.draw(&p, {x + (alignment == "center"  ? dx / 2
                           : alignment == "right" ? dx
                                                  : 0),
                      pages.y});
        pages.y += row.height() * 1.18;
      }
      layout.endLayout();
    }
    auto target = media.value(attr(first(el, "blip"), "embed"));
    if (!target.isEmpty()) {
      auto img = image(pkg.read(target));
      if (!img.isNull()) {
        auto extent = first(el, "extent");
        QSizeF size(attr(extent, "cx").toDouble() / 12700,
                    attr(extent, "cy").toDouble() / 12700);
        if (size.isEmpty())
          size = img.size();
        if (size.width() > width || size.height() > bottom - top)
          size.scale(width, bottom - top, Qt::KeepAspectRatio);
        if (pages.y + size.height() > bottom)
          next();
        p.drawImage(QRectF(QPointF(x, pages.y), size), img);
        pages.y += size.height();
      }
    }
    pages.y += fs * .35;
    if (attr(first(el, "br"), "type") == "page")
      next();
  }
}
} // namespace
Table csv(QByteArray data, bool gb18030) {
  ensure(!data.isEmpty() && !data.contains('\0'));
  QString text;
  if (gb18030)
    text = gbText(data);
  else {
    QStringDecoder decoder(QStringDecoder::Utf8,
                           QStringDecoder::Flag::Stateless);
    text = decoder.decode(data);
    ensure(!decoder.hasError(), "CSV 不是有效 UTF-8，请在转换设置选择 GB18030");
  }
  Table rows;
  QStringList row;
  QString cell;
  int total = 0;
  bool quoted = false, closed = false;
  auto field = [&]() {
    ensure(row.size() < 256 && ++total <= 100000);
    row << cell;
    cell.clear();
    closed = false;
  };
  for (qsizetype i = 0; i < text.size(); ++i) {
    QChar c = text[i];
    if (quoted) {
      if (c == '"') {
        if (i + 1 < text.size() && text[i + 1] == '"') {
          cell += '"';
          ++i;
        } else {
          quoted = false;
          closed = true;
        }
      } else
        cell += c;
    } else if (c == '"' && cell.isEmpty() && !closed)
      quoted = true;
    else if (c == ',')
      field();
    else if (c == '\n' || c == '\r') {
      field();
      rows.append(row);
      row.clear();
      ensure(rows.size() <= 10000);
      if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
        ++i;
    } else {
      ensure(!closed && c != '"', "CSV 引号格式不正确");
      cell += c;
    }
    ensure(cell.size() <= 32768);
  }
  ensure(!quoted, "CSV 引号未闭合");
  if (!row.isEmpty() || !cell.isEmpty() || closed) {
    field();
    rows.append(row);
  }
  ensure(rows.size() <= 10000);
  return rows;
}
void convert(QUrl from, QString target, QVariantMap options,
             const Check &cancel) {
  auto type = QFileInfo(from.toLocalFile()).suffix().toLower();
  auto bytes =
      fang::read(from, {"xlsx", "csv", "pptx", "docx", "png", "jpg", "jpeg"},
                 (type == "xlsx" || type == "csv" ? 32 : 64) * 1024 * 1024);
  Pages pages(target, cancel);
  if (type == "png" || type == "jpg" || type == "jpeg") {
    auto img = image(bytes);
    ensure(!img.isNull(), "图片无效或像素过多");
    auto size = QSizeF(img.size()).scaled({595, 842}, Qt::KeepAspectRatio);
    pages.next({595, 842});
    pages.paint.drawImage(
        QRectF({(595 - size.width()) / 2, (842 - size.height()) / 2}, size),
        img);
  } else if (type == "csv")
    pages.table(csv(bytes, options["gb18030"].toBool()), from.fileName(), true);
  else {
    Package pkg(std::move(bytes));
    if (type == "docx")
      document(pages, pkg, cancel);
    if (type == "pptx")
      slides(pages, pkg, options);
    if (type == "xlsx")
      spreadsheet(pages, pkg, options, cancel);
  }
  pages.finish();
}
QByteArray word(QPdfDocument &pdf, const QList<int> &order,
                const Check &cancel) {
  QByteArray body;
  QXmlStreamWriter w(&body);
  w.writeStartDocument();
  w.writeStartElement("w:document");
  w.writeNamespace(
      "http://schemas.openxmlformats.org/wordprocessingml/2006/main", "w");
  w.writeStartElement("w:body");
  bool firstPage = true;
  for (int page : order) {
    cancel();
    auto text = pdf.getAllText(page).text();
    if (!firstPage) {
      w.writeStartElement("w:p");
      w.writeStartElement("w:r");
      w.writeEmptyElement("w:br");
      w.writeAttribute("w:type", "page");
      w.writeEndElement();
      w.writeEndElement();
    }
    firstPage = false;
    for (auto line : text.split('\n')) {
      w.writeStartElement("w:p");
      w.writeStartElement("w:r");
      w.writeStartElement("w:t");
      w.writeAttribute("xml:space", "preserve");
      w.writeCharacters(line.remove('\r'));
      w.writeEndElement();
      w.writeEndElement();
      w.writeEndElement();
    }
    ensure(body.size() < 32 * 1024 * 1024);
  }
  w.writeEndDocument();
  ensure(!w.hasError());
  return store(
      {{"[Content_Types].xml",
        R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/></Types>)"},
       {"_rels/.rels",
        R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>)"},
       {"word/document.xml", body}});
}
} // namespace office
