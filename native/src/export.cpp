#include "office.hpp"
#include "shelf.hpp"
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>
#include <fang/files.hpp>
#include <functional>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>
#include <stdexcept>

void Patch::draw(QPainter &p) const {
  p.save();
  if (!image.isNull())
    p.drawImage(rect, image);
  else if (text.isEmpty())
    p.fillRect(rect, color);
  else {
    p.fillRect(rect, Qt::white);
    QFont font;
    font.setPixelSize(fontSize);
    font.setBold(bold);
    p.setFont(font);
    p.setPen(color);
    p.drawText(rect, Qt::AlignTop | Qt::AlignLeft | Qt::TextWrapAnywhere, text);
  }
  p.restore();
}

namespace {
using Object = QPDFObjectHandle;
using Check = std::function<void()>;
void check(bool ok, const char *reason) {
  if (!ok)
    throw std::runtime_error(reason);
}
QList<Page> subset(const QList<Page> &pages, QString range) {
  if (range.trimmed().isEmpty())
    return pages;
  QList<Page> out;
  QSet<int> used;
  static const QRegularExpression pattern(R"(^\s*(\d+)\s*(?:-\s*(\d+))?\s*$)");
  for (auto part : range.replace("，", ",").split(',')) {
    auto match = pattern.match(part);
    int from = match.captured(1).toInt();
    int to = match.captured(2).isEmpty() ? from : match.captured(2).toInt();
    check(match.hasMatch() && from >= 1 && to >= from && to <= pages.size(),
          "请使用当前文档范围内的页码，如 1,3-5");
    for (int p = from; p <= to; ++p) {
      check(!used.contains(p), "请勿重复选择同一页");
      used.insert(p);
      out.append(pages.at(p - 1));
    }
  }
  return out;
}
void addPatches(QPDF &pdf, QPDFPageObjectHelper &target, const Page &page) {
  if (page.patches.isEmpty())
    return;
  QByteArray data;
  QBuffer buffer(&data);
  buffer.open(QIODevice::WriteOnly);
  {
    QPdfWriter writer(&buffer);
    writer.setResolution(72);
    writer.setPageSize(
        QPageSize(page.size, QPageSize::Point, {}, QPageSize::ExactMatch));
    writer.setPageMargins({}, QPageLayout::Point);
    QPainter p(&writer);
    check(p.isActive(), "批注生成失败");
    p.scale(writer.width() / page.size.width(),
            writer.height() / page.size.height());
    for (const auto &patch : page.patches)
      patch.draw(p);
    check(p.end(), "批注输出失败");
  }
  QPDF layer;
  layer.processMemoryFile("edits", data.constData(), size_t(data.size()));
  layer.setImmediateCopyFrom(true);
  auto overlay = QPDFPageDocumentHelper(layer).getAllPages().at(0);
  auto form = pdf.copyForeignObject(overlay.getFormXObjectForPage());
  target.flattenRotation();
  auto resources = target.getAttribute("/Resources", true);
  if (!resources.isDictionary()) {
    resources = Object::newDictionary();
    target.getObjectHandle().replaceKey("/Resources", resources);
  }
  int suffix = 1;
  auto name = resources.getUniqueResourceName("/BG", suffix);
  auto draw = target.placeFormXObject(
      form, name, target.getCropBox().getArrayAsRectangle(), true, true, true);
  check(!draw.empty(), "批注尺寸无效");
  auto objects = resources.getKey("/XObject");
  objects =
      objects.isDictionary() ? objects.shallowCopy() : Object::newDictionary();
  objects.replaceKey(name, form);
  resources.replaceKey("/XObject", objects);
  target.addPageContents(pdf.newStream("q\n"), true);
  target.addPageContents(pdf.newStream("\nQ\n" + draw), false);
}
void addBookmarks(QPDF &pdf, const QList<QPair<QString, Object>> &links) {
  if (links.isEmpty())
    return;
  auto outline = pdf.makeIndirectObject(Object::newDictionary());
  outline.replaceKey("/Type", Object::newName("/Outlines"));
  outline.replaceKey("/Count", Object::newInteger(links.size()));
  auto previous = Object::newNull();
  for (const auto &[title, target] : links) {
    auto item = pdf.makeIndirectObject(Object::newDictionary());
    item.replaceKey("/Parent", outline);
    item.replaceKey("/Title", Object::newUnicodeString(title.toStdString()));
    item.replaceKey("/Dest", Object::newArray(std::vector<Object>{
                                 target, Object::newName("/Fit")}));
    if (previous.isNull())
      outline.replaceKey("/First", item);
    else {
      item.replaceKey("/Prev", previous);
      previous.replaceKey("/Next", item);
    }
    previous = item;
  }
  outline.replaceKey("/Last", previous);
  pdf.getRoot().replaceKey("/Outlines", outline);
}
QByteArray compose(const QList<Book> &books, QString range,
                   const Check &cancel) {
  QPDF result;
  result.emptyPDF();
  QPDFPageDocumentHelper output(result);
  QList<QPair<QString, Object>> links;
  for (auto &book : books) {
    cancel();
    auto data = fang::read(book.preview, {"pdf"}, 512LL * 1024 * 1024);
    QPDF source;
    source.processMemoryFile("source", data.constData(), size_t(data.size()));
    source.setImmediateCopyFrom(true);
    auto pages = QPDFPageDocumentHelper(source).getAllPages();
    QHash<int, Object> mapping;
    for (const auto &page : subset(book.pages, range)) {
      cancel();
      auto original = pages.at(size_t(page.source));
      addPatches(source, original, page);
      if (page.rotation)
        original.rotatePage(page.rotation, true);
      output.addPage(original, false);
      mapping.insert(page.source,
                     result.copyForeignObject(original.getObjectHandle()));
    }
    for (auto v : book.outline) {
      auto entry = v.toMap();
      int index = entry["page"].toInt();
      if (mapping.contains(index))
        links.append({entry["title"].toString(), mapping.value(index)});
    }
  }
  addBookmarks(result, links);
  cancel();
  QPDFWriter writer(result);
  writer.setOutputMemory();
  writer.write();
  auto bytes = writer.getBufferSharedPointer();
  check(bytes->getSize() <= 512UL * 1024 * 1024, "输出文件超过 512 MiB");
  return QByteArray(reinterpret_cast<const char *>(bytes->getBuffer()),
                    qsizetype(bytes->getSize()));
}
QByteArray pageImage(const Book &book, QPdfDocument &pdf) {
  auto &page = book.pages[book.page];
  QSize pixels = (page.size * 2).toSize();
  check(qint64(pixels.width()) * pixels.height() <= 40000000,
        "导出图片超过 4000 万像素");
  QPdfDocumentRenderOptions opts;
  opts.setRenderFlags(QPdfDocumentRenderOptions::RenderFlag::Annotations);
  auto image = pdf.render(page.source, pixels, opts);
  check(!image.isNull(), "页面渲染失败");
  {
    QPainter p(&image);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    p.fillRect(image.rect(), Qt::white);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.scale(2, 2);
    for (const auto &patch : page.patches)
      patch.draw(p);
  }
  if (page.rotation)
    image = image.transformed(QTransform().rotate(page.rotation));
  QBuffer out;
  out.open(QIODevice::WriteOnly);
  check(image.save(&out, "PNG"), "PNG 导出失败");
  return out.data();
}
} // namespace

QVariantList Shelf::outline() const {
  if (!book())
    return {};
  QHash<int, int> positions;
  for (int i = 0; i < count(); ++i)
    positions.insert(book()->pages[i].source, i);
  QVariantList out;
  for (auto v : book()->outline) {
    auto item = v.toMap();
    int p = item["page"].toInt();
    if (!positions.contains(p))
      continue;
    item["page"] = positions[p];
    out.append(item);
  }
  return out;
}
bool Shelf::unsaved(int index) const {
  return index >= 0 && index < books.size() &&
         books[index].revision != books[index].saved;
}
bool Shelf::dirty() const {
  for (int i = 0; i < books.size(); ++i)
    if (unsaved(i))
      return true;
  return false;
}
void Shelf::change(QList<Page> pages, int index) {
  if (!book() || pages.isEmpty())
    return;
  auto &b = books[active];
  b.past.append({b.pages, b.page, b.revision});
  while (b.past.size() > qMin(64, 100000 / qMax(1, int(b.pages.size()))))
    b.past.removeFirst();
  b.future.clear();
  b.pages = std::move(pages);
  b.page = index;
  b.revision = ++revision;
  emit tabsChanged();
  resetView();
  persist();
}
void Shelf::edit(QString action) {
  if (!book())
    return;
  auto &b = books[active];
  if (action == "undo" || action == "redo") {
    auto &from = action == "undo" ? b.past : b.future;
    auto &to = action == "undo" ? b.future : b.past;
    if (from.isEmpty())
      return;
    to.append({b.pages, b.page, b.revision});
    auto state = from.takeLast();
    b.pages = state.pages;
    b.page = state.page;
    b.revision = state.revision;
    emit tabsChanged();
    resetView();
    persist();
    return;
  }
  auto pages = b.pages;
  int i = b.page;
  if (action == "left" || action == "right")
    pages[i].rotation =
        (pages[i].rotation + (action == "right" ? 90 : 270)) % 360;
  else if (action == "earlier" && i > 0) {
    pages.swapItemsAt(i, i - 1);
    --i;
  } else if (action == "later" && i + 1 < pages.size()) {
    pages.swapItemsAt(i, i + 1);
    ++i;
  } else if (action == "delete" && pages.size() > 1) {
    pages.removeAt(i);
    i = qMin(i, int(pages.size()) - 1);
  } else if (action == "highlight" && !selectedRange.bounds.empty()) {
    i = selectedRange.page;
    for (auto r : selectedRange.bounds)
      pages[i].patches.append(Patch{r, QColor(255, 209, 39, 112)});
  } else if (action == "removePatch" && !pages[i].patches.empty())
    pages[i].patches.removeLast();
  else
    return;
  change(pages, i);
}
void Shelf::replaceText(QString text, int size, QColor color, bool bold) {
  if (!book() || text.trimmed().isEmpty() || text.size() > 4096 ||
      selectedRange.bounds.isEmpty()) {
    emit failed("请先选中文字，再输入 1 到 4096 个字符");
    return;
  }
  QRectF rect;
  for (auto r : selectedRange.bounds)
    rect = rect.united(r);
  auto pages = book()->pages;
  int i = selectedRange.page;
  pages[i].patches.append({rect, color, text, {}, qBound(6, size, 144), bold});
  change(pages, i);
}
void Shelf::addImage(QUrl url) {
  if (!book())
    return;
  try {
    auto data = fang::read(url, {"png", "jpg", "jpeg"}, 32 * 1024 * 1024);
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    auto size = reader.size();
    check(size.isValid() && qint64(size.width()) * size.height() <= 16000000,
          "图片过大或格式错误");
    auto image = reader.read();
    check(!image.isNull(), "图片解码失败");
    auto pages = book()->pages;
    auto &p = pages[page()];
    QRectF target;
    if (selectedRange.page == page())
      for (auto r : selectedRange.bounds)
        target = target.united(r);
    if (target.isEmpty()) {
      auto scaled =
          QSizeF(image.size()).scaled(p.size * .45, Qt::KeepAspectRatio);
      target = QRectF(QPointF((p.size.width() - scaled.width()) / 2,
                              (p.size.height() - scaled.height()) / 2),
                      scaled);
    }
    p.patches.append({target, {}, {}, image});
    change(pages, page());
  } catch (const std::exception &e) {
    emit failed(QString::fromUtf8(e.what()));
  }
}
void Shelf::output(QUrl path, QString mode, QString range) {
  if (!book() || writing)
    return;
  if (mode != "docx" && mode != "png" && mode != "pdf" && mode != "merge" &&
      mode != "extract") {
    emit failed("不支持的输出类型");
    return;
  }
  const auto ext = mode == "docx"  ? QString("docx")
                   : mode == "png" ? QString("png")
                                   : QString("pdf");
  auto source = mode == "merge" ? books : QList<Book>{*book()};
  try {
    auto target = QFileInfo(fang::localPath(path, {ext}));
    for (auto &b : books)
      check(target != QFileInfo(b.url.toLocalFile()),
            "请另存为副本，不能覆盖打开的文档");
  } catch (const std::exception &e) {
    emit failed(QString::fromUtf8(e.what()));
    return;
  }
  if (mode == "extract" && range.trimmed().isEmpty())
    range = QString::number(page() + 1);
  if (mode != "extract")
    range.clear();
  const auto job = ++outputVersion;
  writing = true;
  emit savingChanged();
  QMetaObject::invokeMethod(worker, [=, this] {
    QString error;
    try {
      auto cancel = [&] { check(job == outputVersion, "已取消导出"); };
      for (auto &b : source) {
        QFileInfo info(b.url.toLocalFile());
        check(info.size() == b.fileSize &&
                  info.lastModified().toMSecsSinceEpoch() == b.modified,
              "文件已在外部修改，请重新打开");
      }
      cancel();
      QByteArray data;
      if (mode == "docx") {
        QList<int> indices;
        for (const auto &page : source.first().pages)
          indices.append(page.source);
        data =
            office::word(*documents.value(source.first().id), indices, cancel);
      } else if (mode == "png")
        data = pageImage(source.first(), *documents.value(source.first().id));
      else
        data = compose(source, range, cancel);
      cancel();
      fang::save(path, {ext}, data);
    } catch (const std::exception &e) {
      error = QString::fromUtf8(e.what());
    }
    QMetaObject::invokeMethod(this, [=, this] {
      writing = false;
      emit savingChanged();
      if (!error.isEmpty()) {
        emit failed(error);
        return;
      }
      if (mode == "pdf") {
        for (auto &b : books)
          if (b.id == source.first().id)
            b.saved = source.first().revision;
        emit tabsChanged();
        emit currentChanged();
      }
      emit exported(path);
    });
  });
}
