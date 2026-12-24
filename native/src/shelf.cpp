#include "shelf.hpp"
#include "office.hpp"
#include <QGuiApplication>
#include <QPdfBookmarkModel>
#include <QPdfSelection>
#include <QTransform>
#include <fang/files.hpp>

QTransform Page::transform() const {
  QTransform t;
  if (rotation == 90)
    t.translate(size.height(), 0);
  if (rotation == 180)
    t.translate(size.width(), size.height());
  if (rotation == 270)
    t.translate(0, size.width());
  return t.rotate(rotation);
}
QImage renderTile(QPdfDocument &doc, const Tile &tile) {
  QPdfDocumentRenderOptions opts;
  opts.setRenderFlags(QPdfDocumentRenderOptions::RenderFlag::Annotations);
  opts.setScaledSize(tile.size);
  opts.setScaledClipRect(tile.clip);
  return doc.render(tile.page, tile.clip.size(), opts);
}
namespace {
void bookmarks(QPdfBookmarkModel &model, QVariantList &out,
               QModelIndex parent = {}, int level = 0) {
  using Role = QPdfBookmarkModel::Role;
  if (level >= 32)
    return;
  for (int i = 0; i < model.rowCount(parent) && out.size() < 10000; ++i) {
    auto item = model.index(i, 0, parent);
    out.append(QVariantMap{{"title", item.data(int(Role::Title))},
                           {"page", item.data(int(Role::Page))},
                           {"level", level}});
    bookmarks(model, out, item, level + 1);
  }
}
} // namespace
Shelf::Shelf(QObject *parent) : QObject(parent), worker(new QObject) {
  lastSession = settings.value("session").toList();
  worker->moveToThread(&io);
  connect(&io, &QThread::finished, worker, &QObject::deleteLater);
  io.start();
  delay.setSingleShot(true);
  delay.setInterval(600);
  connect(&delay, &QTimer::timeout, this, &Shelf::persist);
}
Shelf::~Shelf() {
  if (delay.isActive())
    persist();
  ++searchVersion;
  ++selectVersion;
  ++outputVersion;
  ++loadVersion;
  io.requestInterruption();
  io.quit();
  io.wait();
}
QStringList Shelf::names() const {
  QStringList out;
  for (auto &b : books)
    out << (b.revision != b.saved ? "• " : "") + b.name();
  return out;
}
QVariantList Shelf::recent() const {
  QVariantList out;
  for (auto v : settings.value("recent").toList()) {
    auto url = v.toUrl();
    out.append(QVariantMap{
        {"title", url.fileName()}, {"url", url}, {"path", url.toLocalFile()}});
  }
  return out;
}
void Shelf::clearRecent() {
  settings.remove("recent");
  emit recentChanged();
}
void Shelf::persist() {
  QVariantList data;
  for (auto &b : books)
    data.append(QVariantMap{{"url", b.url},
                            {"page", b.page},
                            {"scale", b.scale},
                            {"options", b.options}});
  settings.setValue("session", data);
  settings.setValue("active", book() ? book()->url : QUrl());
  lastSession = data;
  emit recentChanged();
}
void Shelf::restore() {
  if (!books.isEmpty() || pending)
    return;
  restoreActive = settings.value("active").toUrl();
  const auto saved = lastSession;
  for (auto entry : saved) {
    auto m = entry.toMap();
    load(m["url"].toUrl(), m["page"].toInt(), m["scale"].toDouble(), false,
         m["options"].toMap());
  }
}
void Shelf::open(const QUrl &url, int page, double scale) {
  restoreActive = QUrl();
  load(url, page, scale, true, preferences);
}
void Shelf::load(const QUrl &input, int page, double scale, bool foreground,
                 QVariantMap options) {
  QString path;
  try {
    path = fang::localPath(
        input, {"pdf", "png", "jpg", "jpeg", "docx", "xlsx", "pptx", "csv"});
  } catch (const std::exception &e) {
    emit failed(QString::fromUtf8(e.what()));
    return;
  }
  const QFileInfo info(path);
  if (!info.isFile()) {
    emit failed("无法读取 " + input.fileName());
    return;
  }
  auto url = QUrl::fromLocalFile(info.canonicalFilePath());
  for (int i = 0; i < books.size(); ++i)
    if (books[i].url == url) {
      activate(i);
      return;
    }
  if (opening.contains(url))
    return;
  if (books.size() + pending >= 32) {
    emit failed("请先关闭部分标签，最多可同时打开 32 个文件");
    return;
  }
  opening.insert(url);
  ++pending;
  emit loadingChanged();
  auto id = ++nextId;
  auto version = loadVersion.load();
  bool convert = info.suffix().compare("pdf", Qt::CaseInsensitive) != 0;
  if (convert && !previews.isValid()) {
    opening.remove(url);
    --pending;
    emit loadingChanged();
    emit failed("无法创建临时目录");
    return;
  }
  auto preview =
      convert
          ? QUrl::fromLocalFile(previews.filePath(QString::number(id) + ".pdf"))
          : url;
  QMetaObject::invokeMethod(worker, [=, this] {
    if (io.isInterruptionRequested())
      return;
    auto pdf = std::make_unique<QPdfDocument>(worker);
    Book b{id, url, preview, options};
    QString error;
    auto status = QPdfDocument::Error::Unknown;
    auto cancel = [&] {
      if (version != loadVersion)
        throw std::runtime_error("取消");
    };
    try {
      cancel();
      if (convert)
        office::convert(url, preview.toLocalFile(), options, cancel);
      cancel();
      status = pdf->load(preview.toLocalFile());
    } catch (const std::exception &e) {
      error = QString::fromUtf8(e.what());
    }
    b.fileSize = info.size();
    b.modified = info.lastModified().toMSecsSinceEpoch();
    if (!error.isEmpty()) { /* Preserve the conversion error. */
    } else if (status == QPdfDocument::Error::IncorrectPassword)
      error = "文档需要密码";
    else if (status != QPdfDocument::Error::None || pdf->pageCount() < 1)
      error = "PDF 损坏或格式不受支持";
    else if (pdf->pageCount() > 50000)
      error = "页数超过 50,000 页";
    else {
      for (int i = 0; i < pdf->pageCount(); ++i) {
        if (version != loadVersion) {
          error = "取消";
          break;
        }
        auto sz = pdf->pagePointSize(i);
        if (!sz.isValid() || sz.isEmpty() ||
            !(sz.width() <= 14400 && sz.height() <= 14400)) {
          error = "页面尺寸无效或超过 14,400 点";
          break;
        }
        b.pages.append(Page{i, sz});
      }
      if (error.isEmpty()) {
        b.page = qBound(0, page, int(b.pages.size()) - 1);
        b.scale = std::isfinite(scale) ? qBound(.25, scale, 4.) : 1.;
        QPdfBookmarkModel model;
        model.setDocument(pdf.get());
        bookmarks(model, b.outline);
        documents.insert(id, pdf.release());
      }
    }
    QMetaObject::invokeMethod(this, [=, this] {
      opening.remove(url);
      --pending;
      if (!error.isEmpty() || version != loadVersion) {
        QMetaObject::invokeMethod(worker, [this, id, convert, preview] {
          delete documents.take(id);
          if (convert)
            QFile::remove(preview.toLocalFile());
        });
        if (version == loadVersion)
          emit failed(url.fileName() + " · " + error);
      } else {
        books.append(b);
        auto files = settings.value("recent").toList();
        files.removeAll(url);
        files.prepend(url);
        settings.setValue("recent", files.mid(0, 20));
        emit tabsChanged();
        if (foreground || active < 0 || restoreActive == url)
          activate(int(books.size()) - 1);
        persist();
      }
      emit loadingChanged();
    });
  });
}
void Shelf::resetView() {
  ++searchVersion;
  ++selectVersion;
  matches.clear();
  matchIndex = -1;
  selectionText.clear();
  selectedRange = {-1, {}};
  emit currentChanged();
  emit positionChanged();
  emit found();
  emit selectionChanged();
  if (book())
    emit navigate(page(), 0);
}
void Shelf::activate(int index) {
  if (index < 0 || index >= books.size() || active == index)
    return;
  active = index;
  resetView();
  persist();
}
void Shelf::close(int index) {
  if (index < 0 || index >= books.size())
    return;
  const auto id = books[index].id;
  auto file = books[index].preview;
  bool temporary = file != books[index].url;
  QMetaObject::invokeMethod(worker, [this, id, file, temporary] {
    delete documents.take(id);
    if (temporary)
      QFile::remove(file.toLocalFile());
  });
  books.removeAt(index);
  if (index < active || active >= books.size())
    --active;
  for (auto &key : cache.keys())
    if (key.book == id)
      cache.remove(key);
  emit tabsChanged();
  resetView();
  persist();
}
void Shelf::jump(int p) {
  if (!book())
    return;
  scrolled(qBound(0, p, count() - 1));
  emit navigate(page(), 0);
}
void Shelf::scrolled(int p) {
  if (!book() || p == page() || p < 0 || p >= count())
    return;
  books[active].page = p;
  delay.start();
  emit positionChanged();
}
void Shelf::zoom(double s) {
  if (!book() || !std::isfinite(s))
    return;
  auto value = qBound(.25, s, 4.);
  if (qFuzzyCompare(scale(), value))
    return;
  books[active].scale = value;
  delay.start();
  emit positionChanged();
}
QImage Shelf::request(const Tile &tile,
                      const std::shared_ptr<std::atomic_bool> &valid) {
  if (auto *img = cache.object(tile))
    return *img;
  if (inFlight.contains(tile) && *inFlight.value(tile))
    return {};
  inFlight.insert(tile, valid);
  QMetaObject::invokeMethod(worker, [=, this] {
    QImage result;
    if (*valid && !io.isInterruptionRequested()) {
      if (auto *doc = documents.value(tile.book))
        result = renderTile(*doc, tile);
    }
    QMetaObject::invokeMethod(this, [=, this] {
      if (inFlight.value(tile) != valid)
        return;
      inFlight.remove(tile);
      if (!*valid || !book() || tile.book != book()->id)
        return;
      if (result.isNull())
        emit failed("页面渲染失败");
      cache.insert(tile, new QImage(result),
                   qMax(1, qsizetype(result.sizeInBytes())));
      emit tileReady(tile);
    });
  });
  return {};
}
void Shelf::findText(QString needle) {
  auto version = ++searchVersion;
  matches.clear();
  matchIndex = -1;
  emit found();
  if (!book() || needle.isEmpty())
    return;
  auto id = book()->id;
  auto order = book()->pages;
  // Schedule one page at a time so a search never blocks a visible tile.
  auto scan = std::make_shared<std::function<void(int)>>();
  *scan = [=, this, weak = std::weak_ptr(scan)](int i) {
    auto next = weak.lock();
    if (!next || version != searchVersion || i >= order.size())
      return;
    QMetaObject::invokeMethod(worker, [=, this] {
      if (version != searchVersion)
        return;
      auto *doc = documents.value(id);
      if (!doc)
        return;
      const int page = order[i].source;
      const auto raw = doc->getAllText(page).text();
      // PDFium can separate adjacent table glyphs with synthetic line breaks.
      // Keep a map back to its character offsets for the highlighted selection.
      QString text;
      QVector<int> offsets;
      text.reserve(raw.size());
      for (int pos = 0; pos < raw.size(); ++pos) {
        if (raw[pos] == '\n' || raw[pos] == '\r')
          continue;
        offsets.append(pos);
        text.append(raw[pos]);
      }
      QList<Match> batch;
      for (qsizetype at = 0;
           (at = text.indexOf(needle, at, Qt::CaseInsensitive)) >= 0;
           at += needle.size()) {
        if (version != searchVersion || batch.size() >= 1000)
          break;
        auto sel = doc->getSelectionAtIndex(page, offsets[at],
                                            offsets[at + needle.size() - 1] -
                                                offsets[at] + 1);
        Match match{i, {}};
        for (auto &poly : sel.bounds())
          match.bounds.append(poly.boundingRect());
        if (!match.bounds.isEmpty())
          batch.append(match);
      }
      QMetaObject::invokeMethod(this, [=, this] {
        if (version != searchVersion)
          return;
        matches += batch;
        if (matchIndex < 0 && hits())
          nextMatch(1);
        else if (!batch.isEmpty())
          emit found();
        if (hits() < 10000)
          (*next)(i + 1);
      });
    });
  };
  (*scan)(0);
}
void Shelf::nextMatch(int step) {
  if (!hits())
    return;
  matchIndex = (matchIndex + (step >= 0 ? 1 : -1) + hits()) % hits();
  auto m = matches[matchIndex];
  scrolled(m.page);
  emit navigate(
      m.page,
      book()->pages[m.page].transform().mapRect(m.bounds.first()).top());
  emit found();
}
void Shelf::copy() {
  if (!selectionText.isEmpty())
    QGuiApplication::clipboard()->setText(selectionText);
}
void Shelf::selectAll() { select(page(), {}, {}, true); }
void Shelf::select(int p, QPointF start, QPointF end, bool all) {
  if (!book() || p < 0 || p >= count())
    return;
  auto version = ++selectVersion;
  auto id = book()->id;
  int source = book()->pages[p].source;
  QMetaObject::invokeMethod(worker, [=, this] {
    if (version != selectVersion)
      return;
    auto *doc = documents.value(id);
    if (!doc)
      return;
    auto sel =
        all ? doc->getAllText(source) : doc->getSelection(source, start, end);
    Match range{p, {}};
    for (auto &poly : sel.bounds())
      range.bounds.append(poly.boundingRect());
    auto text = sel.text();
    QMetaObject::invokeMethod(this, [=, this] {
      if (version != selectVersion)
        return;
      selectionText = text;
      selectedRange = range;
      emit selectionChanged();
    });
  });
}
